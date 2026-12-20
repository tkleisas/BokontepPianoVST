#pragma once

#include "PianoParameters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace bokontep {

// Dense Acoustic Soundboard & Enclosure model:
//  1) 32-mode dense spruce soundboard resonator bank (78 Hz .. 3.6 kHz, broad woody Q)
//     modeling the overlapping structural modes of a Grand vs. Upright soundboard
//  2) 8-channel orthogonal Hadamard Feedback Delay Network (FDN) with prime acoustic
//     delay lengths modeling the wooden rim, cabinet, and lid/panel reflections
class SoundboardEnclosure {
public:
    static constexpr size_t kNumModes = 32;
    static constexpr size_t kFdnChannels = 8;

    void prepare(double sampleRate) {
        sampleRate_ = sampleRate;
        const size_t maxFdnDelay = static_cast<size_t>(sampleRate * 0.065) + 16;
        for (auto& dl : fdnBuf_) {
            size_t sz = 1;
            while (sz < maxFdnDelay) {
                sz <<= 1;
            }
            dl.assign(sz, 0.0f);
        }
        fdnMask_ = fdnBuf_[0].size() - 1;
        reset();
        updateProfile(PianoModel::Grand, 0.85f);
    }

    void reset() {
        for (auto& m : modes_) {
            m.z1 = 0.0f;
            m.z2 = 0.0f;
        }
        for (size_t c = 0; c < kFdnChannels; ++c) {
            std::fill(fdnBuf_[c].begin(), fdnBuf_[c].end(), 0.0f);
            fdnWrite_[c] = 0;
            fdnLp_[c] = 0.0f;
        }
        lidLpL_ = 0.0f;
        lidLpR_ = 0.0f;
    }

    void updateProfile(PianoModel model, float lidPosition) {
        const float lid = std::clamp(lidPosition, 0.0f, 1.0f);
        if (lastModel_ == model && std::abs(lastLid_ - lid) < 1e-4f) {
            return;
        }
        lastModel_ = model;
        lastLid_ = lid;

        const bool isUpright = (model == PianoModel::Upright);
        constexpr double kTwoPi = 6.28318530717958647692;

        // Generate 32 dense, organically spaced spruce soundboard modes
        // Grand starts deep (~78 Hz); Upright starts tighter (~112 Hz)
        const double fStart = isUpright ? 112.0 : 78.0;
        const double fEnd   = isUpright ? 3400.0 : 3650.0;
        const double ratio  = std::pow(fEnd / fStart, 1.0 / static_cast<double>(kNumModes - 1));

        for (size_t i = 0; i < kNumModes; ++i) {
            // Slight irregular wood-grain spacing so modes never form metallic comb patterns
            const double jitter = 1.0 + 0.032 * std::sin(static_cast<double>(i) * 2.17 + (isUpright ? 1.3 : 0.4));
            const double f = std::clamp(fStart * std::pow(ratio, static_cast<double>(i)) * jitter,
                                        30.0, sampleRate_ * 0.42);
            const double norm = static_cast<double>(i) / static_cast<double>(kNumModes - 1);

            // Broad woody Q (3.0 .. 5.5) for warm, dense soundboard radiation
            const double q = isUpright ? (3.2 + 2.2 * std::sin(norm * 3.14159))
                                       : (2.8 + 2.4 * std::sin(norm * 3.14159));

            // Warm low-mid spruce body contour (full 100-600 Hz, gently tapering toward 3.5 kHz)
            double gain = 0.20 * std::pow(1.0 - 0.72 * norm, 1.35);
            if (isUpright && f > 220.0 && f < 850.0) {
                gain *= 1.25; // Characteristic upright wooden box midrange
            } else if (!isUpright && f > 80.0 && f < 340.0) {
                gain *= 1.22; // Deep concert grand spruce warmth
            }

            const double w0 = kTwoPi * f / sampleRate_;
            const double alpha = std::sin(w0) / (2.0 * q);
            const double a0 = 1.0 + alpha;

            auto& m = modes_[i];
            m.b0 = static_cast<float>((alpha / a0) * gain);
            m.b2 = -m.b0;
            m.a1 = static_cast<float>((-2.0 * std::cos(w0)) / a0);
            m.a2 = static_cast<float>((1.0 - alpha) / a0);

            // Smooth stereo spread across the spruce board
            const float pan = 0.5f + 0.30f * std::sin(static_cast<float>(i) * 1.45f);
            m.panL = pan;
            m.panR = 1.0f - pan;
        }

        // 8-channel prime acoustic delay lengths (ms)
        static constexpr std::array<float, kFdnChannels> kGrandMs = {
            9.7f, 13.1f, 17.9f, 22.7f, 28.3f, 34.9f, 41.9f, 49.1f
        };
        static constexpr std::array<float, kFdnChannels> kUprightMs = {
            5.3f, 7.9f, 10.7f, 13.9f, 17.3f, 21.1f, 25.7f, 30.7f
        };
        const auto& ms = isUpright ? kUprightMs : kGrandMs;

        for (size_t c = 0; c < kFdnChannels; ++c) {
            fdnDelay_[c] = std::max<size_t>(4, static_cast<size_t>(sampleRate_ * ms[c] * 0.001));
        }

        // Dense warm cabinet feedback (always strictly passive < 0.78)
        fdnFeedback_ = isUpright ? (0.64f - 0.06f * lid) : (0.74f - 0.05f * lid);
        fdnDampCoeff_ = isUpright ? (0.15f + 0.24f * lid) : (0.18f + 0.32f * lid);

        // Lid / Panel direct radiation lowpass
        const float lidCutoffHz = isUpright
                                      ? (1600.0f + 6800.0f * lid * lid)
                                      : (2000.0f + 9200.0f * lid * lid);
        const float rc = 1.0f / (6.2831853f * lidCutoffHz);
        const float dt = static_cast<float>(1.0 / sampleRate_);
        lidLpAlpha_ = std::clamp(dt / (rc + dt), 0.05f, 0.90f);
    }

    void processSample(float inL, float inR, const GlobalParams& params, float& outL, float& outR) {
        updateProfile(params.model, params.lidPosition);

        const float bodyMix = std::clamp(params.bodyResonance, 0.0f, 1.0f);

        lidLpL_ += lidLpAlpha_ * (inL - lidLpL_);
        lidLpR_ += lidLpAlpha_ * (inR - lidLpR_);

        if (bodyMix <= 0.001f) {
            outL = lidLpL_;
            outR = lidLpR_;
            return;
        }

        // 1. 32-mode dense spruce soundboard plate
        const float monoIn = 0.5f * (inL + inR);
        float modalL = 0.0f;
        float modalR = 0.0f;

        for (auto& m : modes_) {
            const float y = m.b0 * monoIn + m.z1;
            m.z1 = m.z2 - m.a1 * y;
            m.z2 = m.b2 * monoIn - m.a2 * y;
            modalL += y * m.panL;
            modalR += y * m.panR;
        }

        // 2. 8-channel orthogonal Hadamard FDN (fast 3-stage butterfly, scale 1/sqrt(8) = 0.353553)
        std::array<float, kFdnChannels> d{};
        for (size_t c = 0; c < kFdnChannels; ++c) {
            const size_t readIdx = (fdnWrite_[c] - fdnDelay_[c]) & fdnMask_;
            const float raw = fdnBuf_[c][readIdx];
            fdnLp_[c] += fdnDampCoeff_ * (raw - fdnLp_[c]);
            d[c] = fdnLp_[c] * fdnFeedback_;
        }

        // Stage 1
        float a0 = d[0] + d[1], a1 = d[0] - d[1];
        float a2 = d[2] + d[3], a3 = d[2] - d[3];
        float a4 = d[4] + d[5], a5 = d[4] - d[5];
        float a6 = d[6] + d[7], a7 = d[6] - d[7];
        // Stage 2
        float b0 = a0 + a2, b1 = a1 + a3, b2 = a0 - a2, b3 = a1 - a3;
        float b4 = a4 + a6, b5 = a5 + a7, b6 = a4 - a6, b7 = a5 - a7;
        // Stage 3 (normalize by 1/sqrt(8))
        constexpr float kInvSqrt8 = 0.35355339f;
        const std::array<float, kFdnChannels> h = {
            (b0 + b4) * kInvSqrt8, (b1 + b5) * kInvSqrt8,
            (b2 + b6) * kInvSqrt8, (b3 + b7) * kInvSqrt8,
            (b0 - b4) * kInvSqrt8, (b1 - b5) * kInvSqrt8,
            (b2 - b6) * kInvSqrt8, (b3 - b7) * kInvSqrt8
        };

        const float encInL = inL * 0.40f + modalL * 0.60f;
        const float encInR = inR * 0.40f + modalR * 0.60f;

        const std::array<float, kFdnChannels> inject = {
            encInL, encInR, encInL * 0.8f, encInR * 0.8f,
            (encInL - encInR) * 0.6f, (encInR - encInL) * 0.6f,
            (encInL + encInR) * 0.5f, (encInL + encInR) * 0.5f
        };

        for (size_t c = 0; c < kFdnChannels; ++c) {
            float v = h[c] + inject[c] * 0.45f;
            if (std::abs(v) < 1.0e-18f) {
                v = 0.0f;
            }
            fdnBuf_[c][fdnWrite_[c]] = v;
            fdnWrite_[c] = (fdnWrite_[c] + 1) & fdnMask_;
        }

        const float fdnL = 0.28f * (d[0] + d[2] + d[4] + d[6]);
        const float fdnR = 0.28f * (d[1] + d[3] + d[5] + d[7]);

        const float dryGain  = 1.0f - 0.32f * bodyMix;
        const float wetModal = 0.68f * bodyMix;
        const float wetFdn   = 0.52f * bodyMix;

        outL = lidLpL_ * dryGain + modalL * wetModal + fdnL * wetFdn;
        outR = lidLpR_ * dryGain + modalR * wetModal + fdnR * wetFdn;
    }

private:
    struct ModeBiquad {
        float b0 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;
        float panL = 0.5f, panR = 0.5f;
    };

    double sampleRate_ = 48000.0;
    std::array<ModeBiquad, kNumModes> modes_{};

    std::array<std::vector<float>, kFdnChannels> fdnBuf_{};
    size_t fdnMask_ = 0;
    std::array<size_t, kFdnChannels> fdnDelay_{};
    std::array<size_t, kFdnChannels> fdnWrite_{};
    std::array<float, kFdnChannels> fdnLp_{};

    float fdnFeedback_ = 0.68f;
    float fdnDampCoeff_ = 0.4f;
    float lidLpAlpha_ = 0.8f;
    float lidLpL_ = 0.0f;
    float lidLpR_ = 0.0f;

    PianoModel lastModel_ = PianoModel::Upright; // force initial update
    float lastLid_ = -1.0f;
};

} // namespace bokontep
