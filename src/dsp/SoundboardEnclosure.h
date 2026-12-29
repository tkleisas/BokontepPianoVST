#pragma once

#include "PianoConstants.h"
#include "PianoParameters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace bokontep {

// Optimized Dense Acoustic Soundboard & Enclosure model (SoA SIMD + Block Processing):
//  1) 32-mode parallel spruce/metallic/glass soundboard bank stored in 32-byte aligned SoA arrays
//     for automatic SSE/AVX vectorization across 4-8 modes simultaneously
//  2) 8-channel orthogonal Hadamard Feedback Delay Network (FDN) modeling the wooden rim & cabinet
class SoundboardEnclosure {
public:
    static constexpr size_t kNumModes = 32;
    static constexpr size_t kFdnChannels = 8;

    void prepare(double sampleRate) {
        sampleRate_ = sampleRate;
        const size_t maxFdnDelay = static_cast<size_t>(sampleRate * 0.125) + 16;
        for (auto& dl : fdnBuf_) {
            size_t sz = 1;
            while (sz < maxFdnDelay) {
                sz <<= 1;
            }
            dl.assign(sz, 0.0f);
        }
        fdnMask_ = fdnBuf_[0].size() - 1;
        reset();
        updateProfile(PianoModel::Grand, 0.85f, 1.0f, BoardMaterial::SpruceWood);
    }

    void reset() {
        z1_.fill(0.0f);
        z2_.fill(0.0f);
        for (size_t c = 0; c < kFdnChannels; ++c) {
            std::fill(fdnBuf_[c].begin(), fdnBuf_[c].end(), 0.0f);
            fdnWrite_[c] = 0;
            fdnLp_[c] = 0.0f;
        }
        lidLpL_ = 0.0f;
        lidLpR_ = 0.0f;
    }

    void updateProfile(PianoModel model,
                       float lidPosition,
                       float pianoScale = 1.0f,
                       BoardMaterial material = BoardMaterial::SpruceWood) {
        const float lid = std::clamp(lidPosition, 0.0f, 1.0f);
        const float scale = std::clamp(pianoScale, 0.25f, 4.0f);
        if (lastModel_ == model &&
            std::abs(lastLid_ - lid) < 1e-4f &&
            std::abs(lastScale_ - scale) < 1e-4f &&
            lastMaterial_ == material) {
            return;
        }
        lastModel_ = model;
        lastLid_ = lid;
        lastScale_ = scale;
        lastMaterial_ = material;

        const bool isUpright = (model == PianoModel::Upright);

        const double freqScale = 1.0 / std::sqrt(static_cast<double>(scale));
        const double fStart = (isUpright ? 112.0 : 78.0) * freqScale;
        const double fEnd   = (material == BoardMaterial::GlassCrystal ? 6200.0
                               : (material == BoardMaterial::MetallicPlate ? 5200.0
                                  : (isUpright ? 3400.0 : 3650.0))) * std::clamp(freqScale, 0.65, 1.45);
        const double ratio  = std::pow(fEnd / std::max(28.0, fStart), 1.0 / static_cast<double>(kNumModes - 1));

        for (size_t i = 0; i < kNumModes; ++i) {
            const double jitter = 1.0 + 0.032 * std::sin(static_cast<double>(i) * 2.17 + (isUpright ? 1.3 : 0.4));
            const double f = std::clamp(fStart * std::pow(ratio, static_cast<double>(i)) * jitter,
                                        28.0, sampleRate_ * 0.42);
            const double norm = static_cast<double>(i) / static_cast<double>(kNumModes - 1);

            double q = isUpright ? (3.2 + 2.2 * std::sin(norm * 3.14159))
                                 : (2.8 + 2.4 * std::sin(norm * 3.14159));
            double gain = 0.20 * std::pow(1.0 - 0.72 * norm, 1.35);

            if (material == BoardMaterial::MetallicPlate) {
                q *= 2.4;
                gain = 0.18 * std::pow(1.0 - 0.42 * norm, 0.9);
            } else if (material == BoardMaterial::GlassCrystal) {
                q *= 3.2;
                gain = 0.16 * (0.55 + 0.75 * std::sin(norm * 3.14159));
            } else {
                if (isUpright && f > 220.0 && f < 850.0) {
                    gain *= 1.25;
                } else if (!isUpright && f > 80.0 && f < 340.0) {
                    gain *= 1.22;
                }
            }

            const double w0 = kTwoPiD * f / sampleRate_;
            const double alpha = std::sin(w0) / (2.0 * q);
            const double a0 = 1.0 + alpha;

            b0_[i] = static_cast<float>((alpha / a0) * gain);
            a1_[i] = static_cast<float>((-2.0 * std::cos(w0)) / a0);
            a2_[i] = static_cast<float>((1.0 - alpha) / a0);

            const float pan = 0.5f + 0.30f * std::sin(static_cast<float>(i) * 1.45f);
            panL_[i] = pan;
            panR_[i] = 1.0f - pan;
        }

        static constexpr std::array<float, kFdnChannels> kGrandMs = {
            9.7f, 13.1f, 17.9f, 22.7f, 28.3f, 34.9f, 41.9f, 49.1f
        };
        static constexpr std::array<float, kFdnChannels> kUprightMs = {
            5.3f, 7.9f, 10.7f, 13.9f, 17.3f, 21.1f, 25.7f, 30.7f
        };
        const auto& ms = isUpright ? kUprightMs : kGrandMs;
        const float delayScale = std::sqrt(scale);

        for (size_t c = 0; c < kFdnChannels; ++c) {
            const size_t d = static_cast<size_t>(sampleRate_ * ms[c] * delayScale * 0.001);
            fdnDelay_[c] = std::clamp<size_t>(d, 4, fdnMask_ - 2);
        }

        const float fbBoost = (material == BoardMaterial::SpruceWood) ? 0.0f : 0.07f;
        fdnFeedback_ = std::clamp((isUpright ? (0.64f - 0.06f * lid) : (0.74f - 0.05f * lid)) + fbBoost, 0.35f, 0.84f);
        fdnDampCoeff_ = (material == BoardMaterial::GlassCrystal)
                            ? (0.45f + 0.40f * lid)
                            : (isUpright ? (0.15f + 0.24f * lid) : (0.18f + 0.32f * lid));

        const float lidCutoffHz = (material == BoardMaterial::GlassCrystal)
                                      ? (3200.0f + 12000.0f * lid * lid)
                                      : (isUpright ? (1600.0f + 6800.0f * lid * lid)
                                                   : (2000.0f + 9200.0f * lid * lid));
        const float rc = 1.0f / (kTwoPi * lidCutoffHz);
        const float dt = static_cast<float>(1.0 / sampleRate_);
        lidLpAlpha_ = std::clamp(dt / (rc + dt), 0.05f, 0.92f);
    }

    // In-place block processing: transforms inOutL/inOutR through the 32-mode plate + 8-ch FDN.
    void processBlock(float* inOutL, float* inOutR, const GlobalParams& params, int numSamples) {
        updateProfile(params.model, params.lidPosition, params.pianoScale, params.boardMaterial);

        const float bodyMix = std::clamp(params.bodyResonance, 0.0f, 1.0f);
        const float lpAlpha = lidLpAlpha_;
        float lpL = lidLpL_;
        float lpR = lidLpR_;

        if (bodyMix <= 0.001f) {
            for (int n = 0; n < numSamples; ++n) {
                lpL += lpAlpha * (inOutL[n] - lpL);
                lpR += lpAlpha * (inOutR[n] - lpR);
                inOutL[n] = lpL;
                inOutR[n] = lpR;
            }
            lidLpL_ = lpL;
            lidLpR_ = lpR;
            return;
        }

        const float dryGain  = 1.0f - 0.32f * bodyMix;
        const float wetModal = 0.68f * bodyMix;
        const float wetFdn   = 0.52f * bodyMix;
        const float fb = fdnFeedback_;
        const float damp = fdnDampCoeff_;
        const size_t mask = fdnMask_;

        const float* __restrict b0 = b0_.data();
        const float* __restrict a1 = a1_.data();
        const float* __restrict a2 = a2_.data();
        const float* __restrict panL = panL_.data();
        const float* __restrict panR = panR_.data();
        float* __restrict z1 = z1_.data();
        float* __restrict z2 = z2_.data();

        for (int n = 0; n < numSamples; ++n) {
            const float inL = inOutL[n];
            const float inR = inOutR[n];

            lpL += lpAlpha * (inL - lpL);
            lpR += lpAlpha * (inR - lpR);

            // 1. 32-mode dense plate (SoA branchless loop -> auto-vectorizes 4-8 modes in SIMD!)
            const float monoIn = 0.5f * (inL + inR);
            float modalL = 0.0f;
            float modalR = 0.0f;
            for (size_t i = 0; i < kNumModes; ++i) {
                const float b0In = b0[i] * monoIn;
                const float y = b0In + z1[i];
                z1[i] = z2[i] - a1[i] * y;
                z2[i] = -b0In - a2[i] * y;
                modalL += y * panL[i];
                modalR += y * panR[i];
            }

            // 2. 8-channel orthogonal Hadamard FDN
            float d[kFdnChannels];
            for (size_t c = 0; c < kFdnChannels; ++c) {
                const size_t readIdx = (fdnWrite_[c] - fdnDelay_[c]) & mask;
                const float raw = fdnBuf_[c][readIdx];
                fdnLp_[c] += damp * (raw - fdnLp_[c]);
                d[c] = fdnLp_[c] * fb;
            }

            const float ha0 = d[0] + d[1], ha1 = d[0] - d[1];
            const float ha2 = d[2] + d[3], ha3 = d[2] - d[3];
            const float ha4 = d[4] + d[5], ha5 = d[4] - d[5];
            const float ha6 = d[6] + d[7], ha7 = d[6] - d[7];

            const float hb0 = ha0 + ha2, hb1 = ha1 + ha3, hb2 = ha0 - ha2, hb3 = ha1 - ha3;
            const float hb4 = ha4 + ha6, hb5 = ha5 + ha7, hb6 = ha4 - ha6, hb7 = ha5 - ha7;

            constexpr float kInvSqrt8 = 0.35355339f;
            const float h[kFdnChannels] = {
                (hb0 + hb4) * kInvSqrt8, (hb1 + hb5) * kInvSqrt8,
                (hb2 + hb6) * kInvSqrt8, (hb3 + hb7) * kInvSqrt8,
                (hb0 - hb4) * kInvSqrt8, (hb1 - hb5) * kInvSqrt8,
                (hb2 - hb6) * kInvSqrt8, (hb3 - hb7) * kInvSqrt8
            };

            const float encInL = inL * 0.40f + modalL * 0.60f;
            const float encInR = inR * 0.40f + modalR * 0.60f;
            const float inject[kFdnChannels] = {
                encInL, encInR, encInL * 0.8f, encInR * 0.8f,
                (encInL - encInR) * 0.6f, (encInR - encInL) * 0.6f,
                (encInL + encInR) * 0.5f, (encInL + encInR) * 0.5f
            };

            for (size_t c = 0; c < kFdnChannels; ++c) {
                const float v = h[c] + inject[c] * 0.45f;
                fdnBuf_[c][fdnWrite_[c]] = (std::abs(v) < 1.0e-18f) ? 0.0f : v;
                fdnWrite_[c] = (fdnWrite_[c] + 1) & mask;
            }

            const float fdnL = 0.28f * (d[0] + d[2] + d[4] + d[6]);
            const float fdnR = 0.28f * (d[1] + d[3] + d[5] + d[7]);

            inOutL[n] = lpL * dryGain + modalL * wetModal + fdnL * wetFdn;
            inOutR[n] = lpR * dryGain + modalR * wetModal + fdnR * wetFdn;
        }

        lidLpL_ = lpL;
        lidLpR_ = lpR;
    }

private:
    double sampleRate_ = 48000.0;

    // 32-byte aligned SoA arrays for SIMD auto-vectorization
    alignas(32) std::array<float, kNumModes> b0_{};
    alignas(32) std::array<float, kNumModes> a1_{};
    alignas(32) std::array<float, kNumModes> a2_{};
    alignas(32) std::array<float, kNumModes> z1_{};
    alignas(32) std::array<float, kNumModes> z2_{};
    alignas(32) std::array<float, kNumModes> panL_{};
    alignas(32) std::array<float, kNumModes> panR_{};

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

    PianoModel lastModel_ = PianoModel::Upright;
    float lastLid_ = -1.0f;
    float lastScale_ = -1.0f;
    BoardMaterial lastMaterial_ = BoardMaterial::GlassCrystal;
};

} // namespace bokontep
