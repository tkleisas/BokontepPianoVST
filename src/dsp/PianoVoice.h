#pragma once

#include "PedalState.h"
#include "PianoParameters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace bokontep {

// Pianoteq-style Modal Piano Voice:
// - Up to 32 partials per note, each with a paired Prompt (vertical) + Singing (horizontal/unison)
//   complex phasor resonator for true two-stage piano decay and lush unison beating.
// - Exact stiff-string inharmonicity: f_k = k * f0 * sqrt(1 + B * k^2)
// - Velocity-dependent Stulov hammer contact spectrum + smooth contact ramp (no click)
// - Per-partial frequency-dependent decay & realistic wool damper release
// - Full per-key Prepared Piano support (Felt/Mute, Bolt/Screw mode shifting + rattle, Tack)
class PianoVoice {
public:
    static constexpr int kMaxPartials = 32;

    void prepare(double sampleRate) {
        sampleRate_ = sampleRate;
        reset();
    }

    void reset() {
        active_ = false;
        midiNote_ = -1;
        numPartials_ = 0;
        ageSamples_ = 0;
        smoothedDamper_ = 0.0f;
        energy_ = 0.0f;
        thumpEnv_ = 0.0f;
        thumpLp_ = 0.0f;
        thumpHpX_ = 0.0f;
        thumpHpY_ = 0.0f;
        rattleHpX_ = 0.0f;
        rattleHpY_ = 0.0f;
        for (auto& m : modes_) {
            m.reA = m.imA = 0.0f;
            m.reB = m.imB = 0.0f;
        }
    }

    void noteOn(int midiNote,
                float velocity,
                const GlobalParams& params,
                const PedalState& pedals,
                const KeyPrepSlot& prep,
                uint64_t triggerStamp) {
        const bool isRestrike = (active_ && midiNote_ == midiNote);
        midiNote_ = midiNote;
        triggerStamp_ = triggerStamp;
        ageSamples_ = 0;
        active_ = true;
        prep_ = prep;

        physics_ = computeKeyPhysics(midiNote, params);
        const bool isUpright = (params.model == PianoModel::Upright);
        const float keyPos = std::clamp((static_cast<float>(midiNote) - 21.0f) / 87.0f, 0.0f, 1.0f);
        const float vel = std::clamp(velocity, 0.01f, 1.0f);
        const float unaCorda = pedals.getUnaCorda();

        // Effective velocity & felt softness with Una Corda
        float effVel = vel;
        float effHardness = std::clamp(params.hammerHardness, 0.0f, 1.0f);
        if (isUpright) {
            effVel *= (1.0f - 0.30f * unaCorda);
            effHardness *= (1.0f - 0.15f * unaCorda);
        } else {
            effVel *= (1.0f - 0.14f * unaCorda);
            effHardness *= (1.0f - 0.38f * unaCorda);
        }

        // Physical piano inharmonicity coefficient B(keyPos):
        // Measured grand piano B ranges from ~0.00008 (low tenor) to ~0.0005 (mid) to ~0.012 (C8).
        const float baseB = (0.00009f * std::pow(1.0f - keyPos, 2.0f) +
                             0.00018f * std::pow(10.0f, 1.85f * keyPos));
        const float userInharm = 0.25f + 1.5f * std::clamp(params.inharmonicity, 0.0f, 1.0f);
        const float B = baseB * userInharm * (isUpright ? 1.42f : 1.0f);

        // Hammer contact duration tau (seconds):
        // Soft notes: ~3.2 ms (warm, mellow); Forte notes: ~0.55 ms (brilliant, rich harmonics!)
        float tauMs = (3.4f - 2.35f * std::pow(effVel, 0.72f)) * (1.35f - 0.72f * effHardness);
        tauMs *= (1.25f - 0.50f * keyPos); // Treble hammers are lighter -> faster contact
        if (prep.type == PrepType::Tack) {
            tauMs *= (1.0f - 0.72f * std::clamp(prep.intensity, 0.0f, 1.0f));
        }
        tauMs = std::clamp(tauMs, 0.18f, 4.5f);
        const float tauSec = tauMs * 0.001f;

        // Smooth attack ramp length (half-cosine over hammer contact duration)
        attackSamples_ = std::max(8, static_cast<int>(sampleRate_ * tauSec * 0.65));

        // Spectral cutoff of hammer pulse (~1.1 / tau) scaled by user Brightness
        const float brightScale = 0.45f + 1.15f * std::clamp(params.brightness, 0.0f, 1.0f);
        const float hammerCutoffHz = std::clamp((1.15f / tauSec) * brightScale, 320.0f, 11500.0f);

        // Determine active partials below Nyquist (0.43 * sampleRate)
        const float nyquistLimit = static_cast<float>(sampleRate_ * 0.43);
        const float f0 = physics_.fundamentalHz;
        const float beta = std::clamp(params.strikePosition, 0.05f, 0.45f);

        // Unison beating spread (Hz ratio)
        const float detuneRatio = physics_.unisonDetuneCents / 1200.0f;
        const bool isMultiString = (physics_.numStrings >= 2);
        const float baseT60 = physics_.baseDecaySeconds;

        // Deterministic PRNG seeded by note for organic micro-phase & per-partial variation
        uint32_t seed = static_cast<uint32_t>(midiNote * 747796405u + 2891336453u);
        auto nextRand01 = [&seed]() -> float {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<float>(seed & 0xFFFFu) / 65536.0f;
        };

        // Release T60 (felt damper): ~0.46s in bass -> ~0.18s in treble
        const float baseReleaseT60 = 0.46f * std::pow(0.38f, keyPos);
        damperSmoothAlpha_ = std::clamp(1.0f / static_cast<float>(sampleRate_ * 0.020), 0.0004f, 0.05f);

        int count = 0;
        constexpr float kTwoPi = 6.28318530718f;
        const float invSr = static_cast<float>(1.0 / sampleRate_);

        // Overall dynamic level curve
        const float velGain = 0.065f + 0.52f * std::pow(effVel, 1.45f);

        for (int k = 1; k <= kMaxPartials; ++k) {
            const float kf = static_cast<float>(k);
            // Exact stiff-string modal frequency: f_k = k * f0 * sqrt(1 + B * k^2)
            float fk = kf * f0 * std::sqrt(1.0f + B * kf * kf);

            // Prepared Piano: Bolt/Screw splits nodal structure -> bell/gamelan inharmonic shifts!
            if (prep.type == PrepType::Bolt) {
                const float inten = std::clamp(prep.intensity, 0.0f, 1.0f);
                const float pos = std::clamp(prep.position, 0.08f, 0.48f);
                const float nodeFactor = std::sin(3.14159265f * kf * pos);
                // Partials with antinodes at the bolt get pushed strongly inharmonic
                fk *= (1.0f + inten * 0.28f * nodeFactor * (k % 2 == 0 ? 1.0f : -0.75f));
            }

            if (fk >= nyquistLimit || fk < 20.0f) {
                break;
            }

            auto& m = modes_[static_cast<size_t>(count)];

            // 1. Strike-point comb amplitude: |sin(pi * k * beta)| softened for finite hammer width
            const float strikeComb = std::abs(std::sin(3.14159265f * kf * beta));
            const float strikeAmp = 0.14f + 0.86f * strikeComb;

            // 2. Smooth hammer-contact spectral rolloff: 1 / (1 + (f/fc)^2.2)
            const float ratio = fk / hammerCutoffHz;
            float specAmp = 1.0f / (1.0f + std::pow(ratio, 2.2f));

            // 3. Natural 1/k string displacement-to-bridge-force envelope + realistic bass harmonic lift
            //    (On a real acoustic piano, bass fundamentals 27-90 Hz radiate weaker than H2-H5!)
            const float bassRad = std::clamp(fk / (fk + 75.0f), 0.28f, 1.0f);
            float partialAmp = (1.0f / std::pow(kf, 0.72f)) * strikeAmp * specAmp * bassRad;

            // Slight organic modal variation (models spruce soundboard impedance ripples at each partial)
            partialAmp *= (0.78f + 0.44f * nextRand01());

            // Prepared Piano amplitude shaping
            if (prep.type == PrepType::FeltMute) {
                const float inten = std::clamp(prep.intensity, 0.0f, 1.0f);
                partialAmp *= std::exp(-0.42f * inten * (kf - 1.0f));
            } else if (prep.type == PrepType::Tack) {
                const float inten = std::clamp(prep.intensity, 0.0f, 1.0f);
                if (k >= 3) {
                    partialAmp *= (1.0f + 1.35f * inten);
                }
            } else if (prep.type == PrepType::Bolt) {
                const float inten = std::clamp(prep.intensity, 0.0f, 1.0f);
                // Emphasize bell-like upper partials on bolt strike
                if (k >= 2 && k <= 10) {
                    partialAmp *= (1.0f + 0.55f * inten);
                }
            }

            // 4. Per-partial decay rates (T60 decreases smoothly with frequency!)
            //    Prompt mode A (vertical polarization): louder attack, faster decay
            //    Singing mode B (horizontal/unison): softer attack, ~2.1x longer singing tail
            const float freqDecayFactor = 1.0f / (1.0f + 0.18f * std::pow(fk / 440.0f, 1.45f));
            float t60Prompt = std::max(0.08f, baseT60 * 0.52f * freqDecayFactor);
            float t60Sing   = std::max(0.14f, baseT60 * 1.18f * freqDecayFactor);

            if (prep.type == PrepType::FeltMute) {
                const float inten = std::clamp(prep.intensity, 0.0f, 1.0f);
                const float muteScale = (1.0f - 0.82f * inten) / (1.0f + 0.35f * inten * kf);
                t60Prompt = std::max(0.03f, t60Prompt * muteScale);
                t60Sing   = std::max(0.04f, t60Sing * muteScale);
            } else if (prep.type == PrepType::Bolt) {
                const float inten = std::clamp(prep.intensity, 0.0f, 1.0f);
                t60Prompt *= (1.0f - 0.30f * inten);
                t60Sing   *= (1.0f - 0.25f * inten);
            }

            // Per-sample decay multipliers: r = 10^(-3 / (sr * T60)) = exp(-6.907755 / (sr * T60))
            m.rA = std::exp(-6.907755f / (static_cast<float>(sampleRate_) * t60Prompt));
            m.rB = std::exp(-6.907755f / (static_cast<float>(sampleRate_) * t60Sing));

            // Wool felt damper absorbs upper partials slightly faster than the fundamental
            const float dampT60 = std::max(0.045f, baseReleaseT60 / (1.0f + 0.12f * kf));
            m.rDamp = std::exp(-6.907755f / (static_cast<float>(sampleRate_) * dampT60));

            // 5. Mode A & Mode B frequencies (Mode B carries the unison/polarization beating!)
            const float wA = kTwoPi * fk * invSr;
            // Multi-string keys get rich unison detuning; monochord bass still gets subtle dual-polarization beat
            const float beatScale = isMultiString ? (0.65f + 0.70f * nextRand01()) : 0.28f;
            const float beatSign = (k % 2 == 0) ? 1.0f : -1.0f;
            const float fkB = fk * (1.0f + beatSign * detuneRatio * beatScale);
            const float wB = kTwoPi * std::min(fkB, nyquistLimit) * invSr;

            m.cosA = std::cos(wA);
            m.sinA = std::sin(wA);
            m.cosB = std::cos(wB);
            m.sinB = std::sin(wB);

            // 6. Initialize complex amplitudes (on re-strike, add to residual vibration!)
            const float ampTotal = partialAmp * velGain;
            // Grand Una Corda shifts energy from prompt vertical mode into softer singing mode!
            const float singRatio = (!isUpright && isMultiString)
                                        ? (0.48f + 0.32f * unaCorda)
                                        : (isMultiString ? 0.48f : 0.32f);
            const float ampA = ampTotal * (1.0f - 0.35f * singRatio);
            const float ampB = ampTotal * singRatio;

            // Gentle random initial phase on singing mode B avoids sterile robotic comb phase
            const float phaseB = nextRand01() * kTwoPi;
            if (!isRestrike) {
                m.reA = 0.0f;
                m.imA = ampA; // sin(0) = 0 -> smooth zero-crossing start!
                m.reB = std::cos(phaseB) * ampB * 0.25f;
                m.imB = std::sin(phaseB) * ampB;
            } else {
                m.imA += ampA;
                m.imB += ampB * 0.85f;
            }

            ++count;
        }

        numPartials_ = count;

        // Warm acoustic wooden keybed/hammer knock (adds physical onset tactile realism)
        const float unaSoft = 1.0f - 0.35f * unaCorda;
        thumpEnv_ = (0.032f + 0.11f * std::pow(effVel, 1.4f)) * unaSoft;
        thumpDecay_ = std::exp(-1.0f / static_cast<float>(sampleRate_ * (isUpright ? 0.009 : 0.013)));
        const float knockHz = (prep.type == PrepType::Tack)
                                  ? 2400.0f
                                  : (380.0f + 460.0f * effHardness + 260.0f * keyPos);
        thumpLpAlpha_ = std::clamp(kTwoPi * knockHz * invSr, 0.03f, 0.42f);
        rngState_ = static_cast<uint32_t>(midiNote * 2654435761u ^ static_cast<uint32_t>(triggerStamp * 1013904223u)) | 1u;

        // Stereo key-position panning (bass left -> treble right)
        const float pan = (keyPos * 2.0f - 1.0f) * 0.72f * std::clamp(params.stereoWidth, 0.0f, 1.0f);
        const float angle = (pan + 1.0f) * 0.25f * 3.1415926535f;
        panL_ = std::cos(angle);
        panR_ = std::sin(angle);

        // Subtle register balance
        voiceGain_ = 1.15f - 0.18f * keyPos;
    }

    void processSample(const PedalState& pedals, float& outL, float& outR, float& bridgeSum) {
        if (!active_) {
            return;
        }

        const float targetDamper = pedals.getDamperAmount(midiNote_, physics_.hasDamper);
        smoothedDamper_ += damperSmoothAlpha_ * (targetDamper - smoothedDamper_);
        const float d = smoothedDamper_;
        const bool isDamping = (d > 0.001f);

        float sum = 0.0f;
        for (int i = 0; i < numPartials_; ++i) {
            auto& m = modes_[static_cast<size_t>(i)];

            float gA = m.rA;
            float gB = m.rB;
            if (isDamping) {
                // Smoothly blend toward wool felt damper decay rate (supports half-pedaling!)
                const float d2 = d * d;
                gA = m.rA + (m.rDamp - m.rA) * d2;
                gB = m.rB + (m.rDamp - m.rB) * d2;
            }

            // Complex phasor rotation + exponential decay (zero trig calls!)
            const float nReA = (m.reA * m.cosA - m.imA * m.sinA) * gA;
            const float nImA = (m.reA * m.sinA + m.imA * m.cosA) * gA;
            m.reA = nReA;
            m.imA = nImA;

            const float nReB = (m.reB * m.cosB - m.imB * m.sinB) * gB;
            const float nImB = (m.reB * m.sinB + m.imB * m.cosB) * gB;
            m.reB = nReB;
            m.imB = nImB;

            sum += nReA + nReB;
        }

        // Smooth hammer-contact onset envelope (eliminates any digital click on attack)
        if (ageSamples_ < static_cast<uint64_t>(attackSamples_)) {
            const float t = static_cast<float>(ageSamples_) / static_cast<float>(attackSamples_);
            const float env = 0.5f - 0.5f * std::cos(3.14159265f * t);
            sum *= env;
        }

        // Prepared Piano: optional metallic rattle/buzz on strong vibrations
        if (prep_.type != PrepType::None && prep_.rattle > 0.01f) {
            const float r = std::clamp(prep_.rattle, 0.0f, 1.0f);
            const float thresh = 0.020f * (1.15f - 0.75f * r);
            const float absV = std::abs(sum);
            if (absV > thresh) {
                const float excess = absV - thresh;
                const float buzz = std::tanh(excess * (8.0f + 16.0f * r)) * (0.24f * r);
                const float hp = buzz - rattleHpX_ + 0.78f * rattleHpY_;
                rattleHpX_ = buzz;
                rattleHpY_ = hp;
                sum += hp;
            }
        }

        // Add warm woody hammer/keybed impact knock
        if (thumpEnv_ > 1.0e-5f) {
            rngState_ ^= rngState_ << 13;
            rngState_ ^= rngState_ >> 17;
            rngState_ ^= rngState_ << 5;
            const float white = (static_cast<float>(rngState_ & 0xFFFFu) / 32768.0f) - 1.0f;
            thumpLp_ += thumpLpAlpha_ * (white - thumpLp_);
            const float hp = thumpLp_ - thumpHpX_ + 0.94f * thumpHpY_;
            thumpHpX_ = thumpLp_;
            thumpHpY_ = hp;
            sum += hp * thumpEnv_;
            thumpEnv_ *= thumpDecay_;
        }

        const float sample = sum * voiceGain_;
        outL += sample * panL_;
        outR += sample * panR_;
        bridgeSum += sample;

        energy_ = energy_ * 0.998f + std::abs(sample) * 0.002f;
        ++ageSamples_;

        if (ageSamples_ > static_cast<uint64_t>(sampleRate_ * 0.08) && energy_ < 1.5e-5f) {
            active_ = false;
        }
    }

    bool isActive() const { return active_; }
    int getMidiNote() const { return midiNote_; }
    uint64_t getTriggerStamp() const { return triggerStamp_; }
    float getEnergy() const { return energy_; }

private:
    struct ModePair {
        float reA = 0.0f, imA = 0.0f;
        float cosA = 1.0f, sinA = 0.0f;
        float rA = 0.999f;

        float reB = 0.0f, imB = 0.0f;
        float cosB = 1.0f, sinB = 0.0f;
        float rB = 0.9995f;

        float rDamp = 0.99f;
    };

    double sampleRate_ = 48000.0;
    bool active_ = false;
    int midiNote_ = -1;
    int numPartials_ = 0;
    int attackSamples_ = 32;
    uint64_t triggerStamp_ = 0;
    uint64_t ageSamples_ = 0;

    KeyPhysics physics_{};
    KeyPrepSlot prep_{};
    std::array<ModePair, kMaxPartials> modes_{};

    float smoothedDamper_ = 0.0f;
    float damperSmoothAlpha_ = 0.001f;
    float panL_ = 0.707f;
    float panR_ = 0.707f;
    float voiceGain_ = 1.0f;
    float energy_ = 0.0f;

    float thumpEnv_ = 0.0f;
    float thumpDecay_ = 0.995f;
    float thumpLpAlpha_ = 0.15f;
    float thumpLp_ = 0.0f;
    float thumpHpX_ = 0.0f;
    float thumpHpY_ = 0.0f;
    float rattleHpX_ = 0.0f;
    float rattleHpY_ = 0.0f;
    uint32_t rngState_ = 1u;
};

} // namespace bokontep
