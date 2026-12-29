#pragma once

#include "PedalState.h"
#include "PianoConstants.h"
#include "PianoParameters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace bokontep {

// Optimized 88-string Tunable Sympathetic Resonance Harp (Block-based, L1-cache friendly):
// - Computes damper, prep muting, and stereo panning once per sub-block per string
// - Keeps per-string delay line & filter state in registers across the entire sub-block
// - Skips silent damped strings for the entire block in a single branch
class SympatheticHarp {
public:
    static constexpr int kFirstNote = kFirstMidiNote;
    static constexpr int kNumKeys = kNumPianoKeys;
    static constexpr int kVisBands = 24;
    static constexpr int kMaxSubBlock = 64;

    void prepare(double sampleRate) {
        sampleRate_ = sampleRate;
        const size_t maxBassSamples = static_cast<size_t>(sampleRate / 22.0) + 16;
        for (int i = 0; i < kNumKeys; ++i) {
            const int midiNote = kFirstNote + i;
            const float approxHz = 440.0f * std::pow(2.0f, (static_cast<float>(midiNote - 12) - 69.0f) / 12.0f);
            const size_t maxSamples = std::min(maxBassSamples,
                                               static_cast<size_t>(sampleRate / std::max(24.0f, approxHz * 0.85f)) + 8);
            strings_[static_cast<size_t>(i)].allocate(maxSamples);
        }
        reset();
        updateTuning(GlobalParams{});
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

    static int quantizeNoteToScale(int midiNote, SympatheticMode mode, int root) {
        if (mode == SympatheticMode::Natural || mode == SympatheticMode::Transpose) {
            return midiNote;
        }
        static constexpr int kFifths[2]   = {0, 7};
        static constexpr int kMajPent[5]  = {0, 2, 4, 7, 9};
        static constexpr int kMinPent[5]  = {0, 3, 5, 7, 10};
        static constexpr int kSitar[7]    = {0, 2, 4, 6, 7, 9, 11};

        const int* scale = kFifths;
        int len = 2;
        if (mode == SympatheticMode::MajorPentatonic)      { scale = kMajPent; len = 5; }
        else if (mode == SympatheticMode::MinorPentatonic) { scale = kMinPent; len = 5; }
        else if (mode == SympatheticMode::SitarTaraf)      { scale = kSitar;   len = 7; }

        const int r = ((root % 12) + 12) % 12;
        const int rel = ((midiNote - r) % 12 + 12) % 12;
        const int baseOct = midiNote - rel;

        int bestDist = 99;
        int bestSemi = scale[0];
        for (int i = 0; i < len; ++i) {
            int d = std::abs(rel - scale[i]);
            if (d > 6) d = 12 - d;
            if (d < bestDist) {
                bestDist = d;
                bestSemi = scale[i];
            }
        }
        return baseOct + bestSemi;
    }

    void updateTuning(const GlobalParams& params) {
        if (lastModel_ == params.model &&
            std::abs(lastStretch_ - params.stretchTuning) < 1e-4f &&
            std::abs(lastDecay_ - params.decay) < 1e-4f &&
            std::abs(lastScale_ - params.pianoScale) < 1e-4f &&
            lastSympMode_ == params.sympMode &&
            lastSympRoot_ == params.sympRoot &&
            lastSympTranspose_ == params.sympTranspose) {
            return;
        }
        lastModel_ = params.model;
        lastStretch_ = params.stretchTuning;
        lastDecay_ = params.decay;
        lastScale_ = params.pianoScale;
        lastSympMode_ = params.sympMode;
        lastSympRoot_ = params.sympRoot;
        lastSympTranspose_ = params.sympTranspose;

        const bool isUpright = (params.model == PianoModel::Upright);
        const float decayScale = (0.45f + 1.15f * std::clamp(params.decay, 0.0f, 1.0f)) *
                                 std::pow(std::clamp(params.pianoScale, 0.25f, 4.0f), 0.5f);
        const float modelDecay = isUpright ? 0.72f : 1.0f;

        for (int i = 0; i < kNumKeys; ++i) {
            const int midiNote = kFirstNote + i;
            const float keyPos = static_cast<float>(i) / 87.0f;

            int targetNote = quantizeNoteToScale(midiNote, params.sympMode, params.sympRoot);
            if (params.sympMode != SympatheticMode::Natural) {
                targetNote += std::clamp(params.sympTranspose, -24, 24);
            }
            targetNote = std::clamp(targetNote, kFirstMidiNote, 114);

            const float stretchCents = computeRailsbackCents(
                std::clamp(targetNote, kFirstMidiNote, kLastMidiNote), isUpright, params.stretchTuning);
            const float totalSemitones = (static_cast<float>(targetNote) - 69.0f) + (stretchCents / 100.0f);
            const float freq = std::clamp(440.0f * std::pow(2.0f, totalSemitones / 12.0f),
                                          26.0f, static_cast<float>(sampleRate_ * 0.40));

            const float lpCoeff = isUpright ? (0.30f + 0.30f * keyPos) : (0.36f + 0.36f * keyPos);
            const float lpDelay = (1.0f - lpCoeff) / std::max(0.05f, lpCoeff) * 0.5f;
            const float delaySamples = std::max(2.0f, static_cast<float>(sampleRate_) / freq - lpDelay);

            const float t60 = (8.5f * std::pow(0.10f, keyPos) + 0.60f) * decayScale * modelDecay;
            const float cycles = std::max(1.0f, freq * t60);
            const float loopGain = std::clamp(std::pow(10.0f, -3.0f / cycles), 0.90f, 0.9993f);

            auto& s = strings_[static_cast<size_t>(i)];
            s.setParameters(delaySamples, loopGain, lpCoeff, midiNote <= kLastDampedKey, keyPos);
        }
    }

    // Block-based processing (numSamples <= kMaxSubBlock): adds sympathetic resonance into outL/outR.
    void processBlock(const float* bridgeIn,
                      const PedalState& pedals,
                      const GlobalParams& params,
                      const std::array<KeyPrepSlot, kNumKeys>& prepSlots,
                      float* outL,
                      float* outR,
                      int numSamples) {
        const float sympAmount = std::clamp(params.sympathetic, 0.0f, 1.0f);
        if (sympAmount <= 0.001f || numSamples <= 0) {
            return;
        }

        const bool isUpright = (params.model == PianoModel::Upright);
        const float lpAlpha = isUpright ? 0.32f : 0.44f;
        const float modelCoupling = isUpright ? 0.012f : 0.017f;
        const float baseCoupling = modelCoupling * sympAmount;

        // 1. Pre-filter bridge excitation once for the whole block
        float exciteBuf[kMaxSubBlock];
        float hpX = inHpX1_, hpY = inHpY1_, lp = inLp_;
        for (int n = 0; n < numSamples; ++n) {
            const float x = bridgeIn[n];
            const float hp = x - hpX + 0.991f * hpY;
            hpX = x;
            hpY = hp;
            lp += lpAlpha * (hp - lp);
            exciteBuf[n] = lp * baseCoupling;
        }
        inHpX1_ = hpX;
        inHpY1_ = hpY;
        inLp_ = lp;

        float sumL[kMaxSubBlock] = {};
        float sumR[kMaxSubBlock] = {};

        const float width = std::clamp(params.stereoWidth, 0.0f, 1.0f);
        const float droneLift = std::clamp(params.sympDrone, 0.0f, 1.0f);

        // 2. Outer loop over 88 strings, inner loop over samples (keeps string delay line hot in L1!)
        for (int i = 0; i < kNumKeys; ++i) {
            auto& s = strings_[static_cast<size_t>(i)];
            const int midiNote = kFirstNote + i;
            float damper = pedals.getDamperAmount(midiNote, s.hasDamper) * (1.0f - droneLift);

            const auto& prep = prepSlots[static_cast<size_t>(i)];
            if (prep.type == PrepType::FeltMute) {
                damper = std::clamp(damper + 0.85f * prep.intensity, 0.0f, 1.0f);
            }

            if (damper > 0.98f && s.energy < 1.0e-6f) {
                continue;
            }

            const float exciteScale = 1.0f - 0.92f * damper;
            const float effGain = s.loopGain * ((damper > 0.001f) ? (1.0f - 0.16f * damper * damper) : 1.0f);
            const float pan = (s.keyPos * 2.0f - 1.0f) * 0.72f * width;
            const float gR = 0.5f * (1.0f + pan);
            const float gL = 1.0f - gR;

            float* __restrict buf = s.buf.data();
            const size_t mask = s.mask;
            size_t wIdx = s.writeIdx;
            const size_t intDelay = s.intDelay;
            const float frac = s.frac;
            const float lpC = s.lpCoeff;
            float lpSt = s.lpState;
            float eng = s.energy;

            for (int n = 0; n < numSamples; ++n) {
                const size_t idx0 = (wIdx - intDelay) & mask;
                const size_t idx1 = (idx0 - 1) & mask;
                const float delayed = buf[idx0] + frac * (buf[idx1] - buf[idx0]);

                lpSt += lpC * (delayed - lpSt);
                const float next = lpSt * effGain + exciteBuf[n] * exciteScale;

                buf[wIdx] = (std::abs(next) < 1.0e-18f) ? 0.0f : next;
                wIdx = (wIdx + 1) & mask;

                eng = eng * 0.997f + std::abs(delayed) * 0.003f;
                sumL[n] += delayed * gL;
                sumR[n] += delayed * gR;
            }

            s.writeIdx = wIdx;
            s.lpState = lpSt;
            s.energy = eng;
        }

        // 3. DC block & mix into outL/outR
        const float outScale = 0.48f * sympAmount;
        float dcXL = outDcXL_, dcYL = outDcYL_;
        float dcXR = outDcXR_, dcYR = outDcYR_;
        for (int n = 0; n < numSamples; ++n) {
            const float dcL = sumL[n] - dcXL + 0.996f * dcYL;
            dcXL = sumL[n];
            dcYL = dcL;

            const float dcR = sumR[n] - dcXR + 0.996f * dcYR;
            dcXR = sumR[n];
            dcYR = dcR;

            outL[n] += dcL * outScale;
            outR[n] += dcR * outScale;
        }
        outDcXL_ = dcXL;
        outDcYL_ = dcYL;
        outDcXR_ = dcXR;
        outDcYR_ = dcYR;
    }

    void fillVisualBands(std::array<float, kVisBands>& bands) const {
        bands.fill(0.0f);
        for (int i = 0; i < kNumKeys; ++i) {
            const int b = std::min(kVisBands - 1, (i * kVisBands) / kNumKeys);
            bands[static_cast<size_t>(b)] = std::max(bands[static_cast<size_t>(b)],
                                                     strings_[static_cast<size_t>(i)].energy);
        }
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
            const float maxAllowed = static_cast<float>(mask - 2);
            const float d = std::clamp(delaySamples, 2.0f, maxAllowed);
            intDelay = static_cast<size_t>(std::floor(d));
            frac = d - static_cast<float>(intDelay);
            loopGain = gain;
            lpCoeff = lp;
            hasDamper = damper;
            keyPos = pos;
        }
    };

    double sampleRate_ = 48000.0;
    std::array<SympString, kNumKeys> strings_{};

    PianoModel lastModel_ = PianoModel::Upright;
    float lastStretch_ = -1.0f;
    float lastDecay_ = -1.0f;
    float lastScale_ = -1.0f;
    SympatheticMode lastSympMode_ = SympatheticMode::SitarTaraf;
    int lastSympRoot_ = -1;
    int lastSympTranspose_ = 99;

    float inLp_ = 0.0f;
    float inHpX1_ = 0.0f;
    float inHpY1_ = 0.0f;
    float outDcXL_ = 0.0f;
    float outDcYL_ = 0.0f;
    float outDcXR_ = 0.0f;
    float outDcYR_ = 0.0f;
};

} // namespace bokontep
