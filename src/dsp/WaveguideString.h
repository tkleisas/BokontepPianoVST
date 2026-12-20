#pragma once

#include "PianoParameters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace bokontep {

// 1st-order Thiran allpass fractional delay interpolator (unit gain at all frequencies).
// Optimal accuracy when fractional delay d is in [0.5, 1.5].
class ThiranAllpass {
public:
    void reset() {
        x1_ = 0.0f;
        y1_ = 0.0f;
    }

    void setFraction(float frac) {
        const float d = std::clamp(frac, 0.25f, 1.75f);
        a_ = (1.0f - d) / (1.0f + d);
    }

    float process(float x) {
        const float y = a_ * x + x1_ - a_ * y1_;
        x1_ = x;
        y1_ = y;
        return y;
    }

private:
    float a_ = 0.0f;
    float x1_ = 0.0f;
    float y1_ = 0.0f;
};

// First-order allpass filter for piano wire stiffness dispersion.
// H(z) = (c + z^-1) / (1 + c*z^-1).
// With c < 0, high frequencies have SHORTER phase delay -> upper partials stretch SHARP
// just like real stiff steel piano wire!
class DispersionAllpass {
public:
    void reset() {
        x1_ = 0.0f;
        y1_ = 0.0f;
    }

    void setCoeff(float c) {
        c_ = std::clamp(c, -0.75f, 0.75f);
    }

    // Exact phase delay in samples at angular frequency omega (rad/sample).
    float phaseDelayAt(float omega) const {
        if (omega < 1.0e-5f) {
            return (1.0f - c_) / (1.0f + c_);
        }
        const float num = (1.0f - c_ * c_) * std::sin(omega);
        const float den = 2.0f * c_ + (1.0f + c_ * c_) * std::cos(omega);
        // Phase of H(e^jw) = -atan2(num, den) when unwrapped near 0..pi
        float phase = std::atan2(num, den);
        if (phase < 0.0f) {
            phase += 6.28318530718f;
        }
        return phase / omega;
    }

    float process(float x) {
        const float y = c_ * x + x1_ - c_ * y1_;
        x1_ = x;
        y1_ = y;
        return y;
    }

private:
    float c_ = 0.0f;
    float x1_ = 0.0f;
    float y1_ = 0.0f;
};

// Simple circular delay line for integer delays.
class DelayLine {
public:
    void allocate(size_t maxSamples) {
        size_t size = 1;
        while (size < maxSamples + 4) {
            size <<= 1;
        }
        buffer_.assign(size, 0.0f);
        mask_ = size - 1;
        writeIdx_ = 0;
    }

    void reset() {
        std::fill(buffer_.begin(), buffer_.end(), 0.0f);
        writeIdx_ = 0;
    }

    void push(float x) {
        buffer_[writeIdx_] = x;
        writeIdx_ = (writeIdx_ + 1) & mask_;
    }

    float read(size_t delaySamples) const {
        const size_t idx = (writeIdx_ - delaySamples) & mask_;
        return buffer_[idx];
    }

private:
    std::vector<float> buffer_;
    size_t mask_ = 0;
    size_t writeIdx_ = 0;
};

// Two-segment traveling-wave digital waveguide string with exact tuning up to C8,
// true positive steel-wire dispersion, natural acoustic loss, and per-key preparations.
class WaveguideString {
public:
    void prepare(double sampleRate) {
        sampleRate_ = sampleRate;
        const size_t maxDelay = static_cast<size_t>(sampleRate / 20.0) + 16;
        leftFwd_.allocate(maxDelay);
        leftBwd_.allocate(maxDelay);
        rightFwd_.allocate(maxDelay);
        rightBwd_.allocate(maxDelay);
        boltSubDelay_.allocate(maxDelay);
        reset();
    }

    void reset() {
        leftFwd_.reset();
        leftBwd_.reset();
        rightFwd_.reset();
        rightBwd_.reset();
        boltSubDelay_.reset();
        fracDelay_.reset();
        for (auto& ap : dispersion_) {
            ap.reset();
        }
        lossLpState_ = 0.0f;
        damperLpState_ = 0.0f;
        smoothedDamper_ = 0.0f;
        prepLpState_ = 0.0f;
        rattleHpX1_ = 0.0f;
        rattleHpY1_ = 0.0f;
        strikeDisp_ = 0.0f;
        energy_ = 0.0f;
    }

    void configure(float fundamentalHz,
                   float strikePos,
                   float baseDecaySec,
                   float brightness,
                   float dispersionCoeff,
                   const KeyPrepSlot& prep = {}) {
        prep_ = prep;

        const float freq = std::clamp(fundamentalHz, 24.0f, static_cast<float>(sampleRate_ * 0.42));
        const float totalPeriod = static_cast<float>(sampleRate_) / freq;
        const float omega0 = 6.28318530718f * freq / static_cast<float>(sampleRate_);

        float effBrightness = brightness;
        float effDecaySec = baseDecaySec;
        float effDispersion = dispersionCoeff;

        if (prep_.type == PrepType::FeltMute) {
            const float inten = std::clamp(prep_.intensity, 0.0f, 1.0f);
            effBrightness *= (1.0f - 0.72f * inten);
            effDecaySec *= (1.0f - 0.80f * inten);
        } else if (prep_.type == PrepType::Bolt) {
            const float inten = std::clamp(prep_.intensity, 0.0f, 1.0f);
            effDispersion = std::clamp(effDispersion + 0.20f * inten, 0.0f, 0.45f);
            effDecaySec *= (1.0f - 0.35f * inten);
        } else if (prep_.type == PrepType::Tack) {
            const float inten = std::clamp(prep_.intensity, 0.0f, 1.0f);
            effBrightness = std::clamp(effBrightness + 0.25f * inten, 0.0f, 1.0f);
        }

        // Physically calibrated per-cycle high-frequency loss:
        // Rich, singing upper harmonics in bass/mid; warm controlled treble.
        const float pitchNorm = std::clamp(std::log2(freq / 27.5f) / 7.3f, 0.0f, 1.0f);
        const float baseDamp = 0.008f + 0.055f * pitchNorm * pitchNorm * pitchNorm;
        const float userDamp = 0.13f * std::pow(1.0f - std::clamp(effBrightness, 0.0f, 1.0f), 1.6f);
        const float b = std::clamp(baseDamp + userDamp, 0.006f, 0.26f);
        const float lpCoeff = 1.0f - b;
        lossCoeff_ = lpCoeff;

        // Exact phase delay of one-pole lowpass H(z) = alpha / (1 - (1-alpha)*z^-1) at omega0
        const float p = 1.0f - lpCoeff;
        const float lpPhase = std::atan2(p * std::sin(omega0), 1.0f - p * std::cos(omega0));
        const float lpDelay = (omega0 > 1.0e-5f) ? (lpPhase / omega0) : (p / lpCoeff);

        // Negative coefficient c < 0 gives TRUE steel-wire stiffness (upper partials stretch SHARP).
        // Scale down gently in extreme top octave where totalPeriod is very short (<16 samples).
        const float shortLoopScale = std::clamp((totalPeriod - 8.0f) / 14.0f, 0.0f, 1.0f);
        const float c = -std::clamp(effDispersion * 0.65f * shortLoopScale, 0.0f, 0.32f);
        float dispDelay = 0.0f;
        for (auto& ap : dispersion_) {
            ap.setCoeff(c);
            dispDelay += ap.phaseDelayAt(omega0);
        }

        // Exact remaining delay to be split across integer delay lines + Thiran fractional delay
        const float effectiveLoop = std::max(4.5f, totalPeriod - dispDelay - lpDelay);

        // Choose total integer loop delay so frac is ALWAYS in [0.5, 1.5] (optimal Thiran range!)
        const size_t totalIntLoop = std::max<size_t>(4, static_cast<size_t>(std::floor(effectiveLoop - 0.5f)));
        const float frac = effectiveLoop - static_cast<float>(totalIntLoop);
        baseFrac_ = frac;
        fracDelay_.setFraction(frac);

        // Distribute totalIntLoop across left (nut<->strike, symmetric) and right (strike->bridge + bridge->strike)
        // Allowing rightFwdDelay_ and rightBwdDelay_ to differ by 1 sample hits EVERY integer period cleanly!
        const float beta = std::clamp(strikePos, 0.05f, 0.45f);
        const size_t maxLeft = (totalIntLoop >= 4) ? ((totalIntLoop - 2) / 2) : 1;
        leftDelay_ = std::clamp<size_t>(static_cast<size_t>(std::lround(static_cast<float>(totalIntLoop) * 0.5f * beta)),
                                        1, std::max<size_t>(1, maxLeft));
        const size_t rightTotal = totalIntLoop - 2 * leftDelay_;
        rightFwdDelay_ = std::max<size_t>(1, rightTotal / 2);
        rightBwdDelay_ = std::max<size_t>(1, rightTotal - rightFwdDelay_);

        // Bolt sub-segment resonator delay
        const float boltPos = std::clamp(prep_.position, 0.08f, 0.48f);
        boltSubLen_ = std::max<size_t>(2, static_cast<size_t>(std::lround(effectiveLoop * boltPos * 0.618f + 1.0f)));

        const float cyclesForT60 = std::max(1.0f, freq * std::max(0.12f, effDecaySec));
        baseLoopGain_ = std::clamp(std::pow(10.0f, -3.0f / cyclesForT60), 0.85f, 0.99985f);

        // Time-calibrated piano felt damper release (realistic ~0.48s in bass -> ~0.18s in treble)
        // Instead of a fixed per-cycle chop, compute the exact per-cycle gain for target release T60!
        const float releaseT60 = 0.48f * std::pow(0.38f, pitchNorm);
        const float releaseCycles = std::max(1.0f, freq * releaseT60);
        fullDamperGain_ = std::clamp(std::pow(10.0f, -3.0f / releaseCycles), 0.78f, 0.996f);
        // Smooth mechanical felt-settling time (~18 ms) so release feels organic, never gated
        damperSmoothAlpha_ = std::clamp(1.0f / static_cast<float>(sampleRate_ * 0.018), 0.0005f, 0.05f);
        // Subtle tension-modulation factor stronger on bass/mid strings
        tensionModAmount_ = (1.0f - 0.7f * pitchNorm) * 0.18f;
    }

    float getStrikeDisplacement() const { return strikeDisp_; }

    float process(float hammerDeltaV, float damperAmount) {
        // 1. Read incoming waves arriving at the strike junction
        const float inFromNut = leftFwd_.read(leftDelay_);
        const float inFromBridge = rightBwd_.read(rightBwdDelay_);

        // 2. Compute strike-point velocity and update strike-point displacement
        const float strikeVel = inFromNut + inFromBridge + hammerDeltaV;
        strikeDisp_ = strikeDisp_ * 0.9992f + strikeVel * static_cast<float>(1.0 / sampleRate_);

        // 3. Outgoing waves from strike junction
        const float outToBridge = inFromNut + hammerDeltaV;
        const float outToNut = inFromBridge + hammerDeltaV;

        // 4. Push into forward/backward delay lines
        rightFwd_.push(outToBridge);
        leftBwd_.push(outToNut);

        // 5. Nut reflection (rigid inversion)
        const float atNut = leftBwd_.read(leftDelay_);
        leftFwd_.push(-atNut);

        // 6. Bridge arrival & reflection
        float atBridge = rightFwd_.read(rightFwdDelay_);
        float rattleOut = 0.0f;

        // --- Per-Key Preparation Scattering & Nonlinearity (strictly passive in loop) ---
        if (prep_.type == PrepType::Bolt) {
            const float inten = std::clamp(prep_.intensity, 0.0f, 1.0f);
            const float subWave = boltSubDelay_.read(boltSubLen_);
            const float subDamp = (damperAmount > 0.001f) ? (1.0f - 0.25f * damperAmount) : 1.0f;
            const float k = 0.15f + 0.32f * inten;
            const float subNext = (atBridge * k - subWave * (0.66f + 0.14f * inten)) * subDamp;
            boltSubDelay_.push(std::abs(subNext) < 1.0e-18f ? 0.0f : std::clamp(subNext, -2.0f, 2.0f));
            atBridge = atBridge * (1.0f - 0.45f * k) + subWave * (0.40f * k);
        } else if (prep_.type == PrepType::FeltMute) {
            const float inten = std::clamp(prep_.intensity, 0.0f, 1.0f);
            const float muteLp = 1.0f - 0.65f * inten;
            prepLpState_ += muteLp * (atBridge - prepLpState_);
            atBridge = prepLpState_ * (1.0f - 0.22f * inten);
        }

        if (prep_.type != PrepType::None && prep_.rattle > 0.01f) {
            const float r = std::clamp(prep_.rattle, 0.0f, 1.0f);
            const float thresh = 0.018f * (1.15f - 0.75f * r);
            const float absV = std::abs(atBridge);
            if (absV > thresh) {
                const float excess = absV - thresh;
                const float buzz = std::tanh(excess * (8.0f + 16.0f * r)) * (0.24f * r);
                const float hp = buzz - rattleHpX1_ + 0.78f * rattleHpY1_;
                rattleHpX1_ = buzz;
                rattleHpY1_ = hp;
                rattleOut = hp;
            }
        }

        // One-pole lowpass loss filter
        lossLpState_ += lossCoeff_ * (atBridge - lossLpState_);
        float reflected = -lossLpState_ * baseLoopGain_;

        // Dispersion allpass chain (piano wire stiffness)
        for (auto& ap : dispersion_) {
            reflected = ap.process(reflected);
        }

        // Strictly passive tension-modulation: strong bass/mid attacks momentarily shorten
        // effective delay by a tiny fraction (pitch glides +3..6 cents sharp on forte attack,
        // zero energy added to the loop!).
        if (tensionModAmount_ > 0.001f && energy_ > 0.002f) {
            const float shift = std::min(energy_ * tensionModAmount_ * 0.35f, 0.08f);
            fracDelay_.setFraction(std::clamp(baseFrac_ - shift, 0.25f, 1.75f));
        }

        // Fractional delay tuning
        reflected = fracDelay_.process(reflected);

        // Smooth mechanical damper settling + time-calibrated release T60 (supports half-pedaling)
        smoothedDamper_ += damperSmoothAlpha_ * (std::clamp(damperAmount, 0.0f, 1.0f) - smoothedDamper_);
        if (smoothedDamper_ > 0.001f) {
            const float d = smoothedDamper_;
            // Interpolate smoothly from 1.0 (undamped) to fullDamperGain_ (fully damped)
            const float dampGain = 1.0f - (1.0f - fullDamperGain_) * d * d;
            // Gentle felt HF absorption on release (warm fade, not sudden click)
            const float dampLp = 1.0f - 0.18f * d;
            damperLpState_ += dampLp * (reflected - damperLpState_);
            reflected = damperLpState_ * dampGain;
        } else {
            damperLpState_ = reflected;
        }

        reflected = std::clamp(reflected, -4.0f, 4.0f);
        if (std::abs(reflected) < 1.0e-18f) {
            reflected = 0.0f;
        }

        rightBwd_.push(reflected);

        const float bridgeOut = atBridge + rattleOut;
        const float absOut = std::abs(bridgeOut);
        energy_ = energy_ * 0.999f + absOut * 0.001f;

        return bridgeOut;
    }

    float getEnergy() const { return energy_; }

private:
    double sampleRate_ = 48000.0;

    DelayLine leftFwd_;
    DelayLine leftBwd_;
    DelayLine rightFwd_;
    DelayLine rightBwd_;
    DelayLine boltSubDelay_;

    size_t leftDelay_ = 1;
    size_t rightFwdDelay_ = 1;
    size_t rightBwdDelay_ = 1;
    size_t boltSubLen_ = 2;

    ThiranAllpass fracDelay_;
    std::array<DispersionAllpass, 2> dispersion_;

    KeyPrepSlot prep_{};
    float lossCoeff_ = 0.95f;
    float lossLpState_ = 0.0f;
    float damperLpState_ = 0.0f;
    float prepLpState_ = 0.0f;
    float rattleHpX1_ = 0.0f;
    float rattleHpY1_ = 0.0f;
    float baseLoopGain_ = 0.995f;
    float baseFrac_ = 1.0f;
    float fullDamperGain_ = 0.97f;
    float smoothedDamper_ = 0.0f;
    float damperSmoothAlpha_ = 0.001f;
    float tensionModAmount_ = 0.1f;
    float strikeDisp_ = 0.0f;
    float energy_ = 0.0f;
};

} // namespace bokontep
