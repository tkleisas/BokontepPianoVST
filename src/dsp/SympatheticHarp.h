#pragma once

#include "PedalState.h"
#include "PianoParameters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace bokontep {

// 88-string lightweight sympathetic resonance harp (MIDI 21..108).
// Models:
//  - Sustain pedal full-harp resonance (including half-pedaling)
//  - Silently held keys & sostenuto-latched keys ringing in response to played notes
//  - Undamped top treble strings (MIDI 89..108) adding natural shimmer
class SympatheticHarp {
public:
    static constexpr int kFirstNote = 21;
    static constexpr int kNumKeys = 88;

    void prepare(double sampleRate) {
        sampleRate_ = sampleRate;
        for (int i = 0; i < kNumKeys; ++i) {
            const int midiNote = kFirstNote + i;
            // Allocate per-key buffer sized tightly to its own lowest possible pitch
            const float approxHz = 440.0f * std::pow(2.0f, (static_cast<float>(midiNote) - 69.0f) / 12.0f);
            const size_t maxSamples = static_cast<size_t>(sampleRate / std::max(22.0f, approxHz * 0.85f)) + 8;
            strings_[static_cast<size_t>(i)].allocate(maxSamples);
        }
        reset();
        updateTuning(PianoModel::Grand, 0.65f, 0.65f);
    }

    void reset() {
        for (auto& s : strings_) {
            s.reset();
        }
        inLp_ = 0.0f;
        inHpX1_ = 0.0f;
        inHpY1_ = 0.0f;
        outDcXL_ = 0.0f;
        outDcYL_ = 0.0f;
        outDcXR_ = 0.0f;
        outDcYR_ = 0.0f;
    }

    void updateTuning(PianoModel model, float stretchTuning, float decayParam) {
        const bool isUpright = (model == PianoModel::Upright);
        if (lastModel_ == model &&
            std::abs(lastStretch_ - stretchTuning) < 1e-4f &&
            std::abs(lastDecay_ - decayParam) < 1e-4f) {
            return;
        }
        lastModel_ = model;
        lastStretch_ = stretchTuning;
        lastDecay_ = decayParam;

        const float decayScale = 0.45f + 1.1f * std::clamp(decayParam, 0.0f, 1.0f);
        const float modelDecay = isUpright ? 0.72f : 1.0f;

        for (int i = 0; i < kNumKeys; ++i) {
            const int midiNote = kFirstNote + i;
            const float keyPos = static_cast<float>(i) / 87.0f;
            const float stretchCents = computeRailsbackCents(midiNote, isUpright, stretchTuning);
            const float totalSemitones = (static_cast<float>(midiNote) - 69.0f) + (stretchCents / 100.0f);
            const float freq = 440.0f * std::pow(2.0f, totalSemitones / 12.0f);

            const float lpCoeff = isUpright ? (0.28f + 0.30f * keyPos) : (0.34f + 0.36f * keyPos);
            const float lpDelay = (1.0f - lpCoeff) / std::max(0.05f, lpCoeff) * 0.5f;
            const float delaySamples = std::max(2.0f, static_cast<float>(sampleRate_) / freq - lpDelay);

            const float t60 = (8.5f * std::pow(0.10f, keyPos) + 0.55f) * decayScale * modelDecay;
            const float cycles = std::max(1.0f, freq * t60);
            const float loopGain = std::clamp(std::pow(10.0f, -3.0f / cycles), 0.90f, 0.9992f);

            auto& s = strings_[static_cast<size_t>(i)];
            s.setParameters(delaySamples, loopGain, lpCoeff, midiNote <= 88, keyPos);
        }
    }

    // Excites the sympathetic harp with the summed bridge signal and outputs stereo resonance.
    void processSample(float bridgeInput,
                       const PedalState& pedals,
                       const GlobalParams& params,
                       const std::array<KeyPrepSlot, kNumKeys>& prepSlots,
                       float& outL,
                       float& outR) {
        const float sympAmount = std::clamp(params.sympathetic, 0.0f, 1.0f);
        if (sympAmount <= 0.001f) {
            outL = 0.0f;
            outR = 0.0f;
            return;
        }

        // Band-limit bridge excitation (~65 Hz .. ~5.5 kHz) for natural woody coupling
        const float hp = bridgeInput - inHpX1_ + 0.991f * inHpY1_;
        inHpX1_ = bridgeInput;
        inHpY1_ = hp;

        const bool isUpright = (params.model == PianoModel::Upright);
        const float lpAlpha = isUpright ? 0.32f : 0.42f;
        inLp_ += lpAlpha * (hp - inLp_);

        // Strictly passive coupling gain so the harp can never run away
        const float modelCoupling = isUpright ? 0.011f : 0.016f;
        const float excitation = inLp_ * modelCoupling * sympAmount;

        float sumL = 0.0f;
        float sumR = 0.0f;
        const float width = std::clamp(params.stereoWidth, 0.0f, 1.0f);

        for (int i = 0; i < kNumKeys; ++i) {
            auto& s = strings_[static_cast<size_t>(i)];
            const int midiNote = kFirstNote + i;
            float damper = pedals.getDamperAmount(midiNote, s.hasDamper);

            // Felt-muted keys also damp their sympathetic string!
            const auto& prep = prepSlots[static_cast<size_t>(i)];
            if (prep.type == PrepType::FeltMute) {
                damper = std::clamp(damper + 0.85f * prep.intensity, 0.0f, 1.0f);
            }

            // Fast skip when fully damped and silent
            if (damper > 0.98f && s.energy < 1.0e-6f) {
                continue;
            }

            // Undamped strings receive full excitation; damped strings receive minimal coupling
            const float effExcite = excitation * (1.0f - 0.92f * damper);
            const float y = s.step(effExcite, damper);

            // Stereo spread across harp
            const float pan = (s.keyPos * 2.0f - 1.0f) * 0.72f * width;
            const float gR = 0.5f * (1.0f + pan);
            const float gL = 1.0f - gR;
            sumL += y * gL;
            sumR += y * gR;
        }

        // Gentle DC blocker on harp output
        const float dcL = sumL - outDcXL_ + 0.996f * outDcYL_;
        outDcXL_ = sumL;
        outDcYL_ = dcL;

        const float dcR = sumR - outDcXR_ + 0.996f * outDcYR_;
        outDcXR_ = sumR;
        outDcYR_ = dcR;

        // Normalize harp output level
        const float outScale = 0.45f * sympAmount;
        outL = dcL * outScale;
        outR = dcR * outScale;
    }

private:
    struct SympString {
        std::vector<float> buf;
        size_t mask = 0;
        size_t writeIdx = 0;
        size_t intDelay = 2;
        float frac = 0.0f;
        float loopGain = 0.99f;
        float lpCoeff = 0.4f;
        float lpState = 0.0f;
        float energy = 0.0f;
        float keyPos = 0.5f;
        bool hasDamper = true;

        void allocate(size_t maxSamples) {
            size_t sz = 1;
            while (sz < maxSamples + 4) {
                sz <<= 1;
            }
            buf.assign(sz, 0.0f);
            mask = sz - 1;
            reset();
        }

        void reset() {
            std::fill(buf.begin(), buf.end(), 0.0f);
            writeIdx = 0;
            lpState = 0.0f;
            energy = 0.0f;
        }

        void setParameters(float delaySamples, float gain, float lp, bool damper, float pos) {
            const float d = std::max(2.0f, delaySamples);
            intDelay = static_cast<size_t>(std::floor(d));
            frac = d - static_cast<float>(intDelay);
            loopGain = gain;
            lpCoeff = lp;
            hasDamper = damper;
            keyPos = pos;
        }

        inline float step(float input, float damper) {
            const size_t idx0 = (writeIdx - intDelay) & mask;
            const size_t idx1 = (idx0 - 1) & mask;
            const float delayed = buf[idx0] + frac * (buf[idx1] - buf[idx0]);

            // 1-pole loop lowpass
            lpState += lpCoeff * (delayed - lpState);

            // Continuous damper attenuation
            const float dampAtten = (damper > 0.001f) ? (1.0f - 0.16f * damper * damper) : 1.0f;
            float next = lpState * loopGain * dampAtten + input;

            if (std::abs(next) < 1.0e-18f) {
                next = 0.0f;
            }

            buf[writeIdx] = next;
            writeIdx = (writeIdx + 1) & mask;

            energy = energy * 0.998f + std::abs(delayed) * 0.002f;
            return delayed;
        }
    };

    double sampleRate_ = 48000.0;
    std::array<SympString, kNumKeys> strings_{};

    PianoModel lastModel_ = PianoModel::Upright; // force initial update
    float lastStretch_ = -1.0f;
    float lastDecay_ = -1.0f;

    float inLp_ = 0.0f;
    float inHpX1_ = 0.0f;
    float inHpY1_ = 0.0f;
    float outDcXL_ = 0.0f;
    float outDcYL_ = 0.0f;
    float outDcXR_ = 0.0f;
    float outDcYR_ = 0.0f;
};

} // namespace bokontep
