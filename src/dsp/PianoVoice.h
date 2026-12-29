#pragma once

#include "PedalState.h"
#include "PianoConstants.h"
#include "PianoParameters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace bokontep {

// Optimized Modal Piano Voice (SoA + Block Processing + SIMD-friendly phasors + Partial Pruning):
// - Up to 32 paired Prompt (vertical) + Singing (horizontal/unison) complex phasor modes
// - Structure-of-Arrays layout aligned to 32 bytes for automatic SSE/AVX vectorization
// - Pre-multiplied undamped rotation matrices (saves 128 multiplies/voice/sample)
// - Automatic trailing partial pruning as high harmonics decay into silence
// - Full 4-exciter (Hammer/Plucked/Bowed/E-Bow) & Prepared Piano support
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
        drivePartialCount_ = 0;
        ageSamples_ = 0;
        smoothedDamper_ = 0.0f;
        energy_ = 0.0f;
        bowEnv_ = 0.0f;
        bowLp_ = 0.0f;
        thumpEnv_ = 0.0f;
        thumpLp_ = 0.0f;
        thumpHpX_ = 0.0f;
        thumpHpY_ = 0.0f;
        rattleHpX_ = 0.0f;
        rattleHpY_ = 0.0f;
        reA_.fill(0.0f);
        imA_.fill(0.0f);
        reB_.fill(0.0f);
        imB_.fill(0.0f);
        driveWeight_.fill(0.0f);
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
        exciterMode_ = params.exciterMode;

        physics_ = computeKeyPhysics(midiNote, params);
        const bool isUpright = (params.model == PianoModel::Upright);
        const float keyPos = midiToKeyPos01(midiNote);
        const float vel = std::clamp(velocity, 0.01f, 1.0f);
        const float unaCorda = pedals.getUnaCorda();
        const float scale = std::clamp(params.pianoScale, 0.25f, 4.0f);

        float effVel = vel;
        float effHardness = std::clamp(params.hammerHardness, 0.0f, 1.0f);
        if (isUpright) {
            effVel *= (1.0f - 0.30f * unaCorda);
            effHardness *= (1.0f - 0.15f * unaCorda);
        } else {
            effVel *= (1.0f - 0.14f * unaCorda);
            effHardness *= (1.0f - 0.38f * unaCorda);
        }

        const float baseB = (0.00009f * std::pow(1.0f - keyPos, 2.0f) +
                             0.00018f * std::pow(10.0f, 1.85f * keyPos));
        const float userInharm = 0.25f + 1.5f * std::clamp(params.inharmonicity, 0.0f, 1.0f);
        const float scaleInharm = 1.0f / (scale * scale);
        float B = baseB * userInharm * (isUpright ? 1.42f : 1.0f) * scaleInharm;

        const float warp = std::clamp(params.inharmonicityWarp, -1.0f, 1.0f);
        if (warp > 0.01f) {
            B += 0.028f * warp * warp;
        } else if (warp < -0.01f) {
            B = -0.0045f * warp * warp;
        }

        float tauMs = (3.4f - 2.35f * std::pow(effVel, 0.72f)) * (1.35f - 0.72f * effHardness);
        tauMs *= (1.25f - 0.50f * keyPos);
        if (exciterMode_ == ExciterMode::Plucked) {
            tauMs = 0.22f + 0.35f * (1.0f - effHardness);
        } else if (exciterMode_ == ExciterMode::Bowed || exciterMode_ == ExciterMode::EBow) {
            tauMs = 1.8f;
        }
        if (prep.type == PrepType::Tack) {
            tauMs *= (1.0f - 0.72f * std::clamp(prep.intensity, 0.0f, 1.0f));
        }
        tauMs = std::clamp(tauMs, 0.16f, 4.5f);
        const float tauSec = tauMs * 0.001f;

        attackSamples_ = std::max(8, static_cast<int>(sampleRate_ * tauSec * 0.65));

        const float brightScale = 0.45f + 1.15f * std::clamp(params.brightness, 0.0f, 1.0f);
        const float hammerCutoffHz = std::clamp((1.15f / tauSec) * brightScale, 320.0f, 12500.0f);

        const float nyquistLimit = static_cast<float>(sampleRate_ * 0.43);
        const float f0 = physics_.fundamentalHz;
        const float beta = std::clamp(params.strikePosition, 0.05f, 0.45f);

        const float detuneRatio = physics_.unisonDetuneCents / 1200.0f;
        const bool isMultiString = (physics_.numStrings >= 2);
        const float baseT60 = physics_.baseDecaySeconds;

        uint32_t seed = static_cast<uint32_t>(midiNote * 747796405u + 2891336453u);
        auto nextRand01 = [&seed]() -> float {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<float>(seed & 0xFFFFu) / 65536.0f;
        };

        const float baseReleaseT60 = 0.46f * std::pow(0.38f, keyPos) * std::pow(scale, 0.35f);
        damperSmoothAlpha_ = std::clamp(1.0f / static_cast<float>(sampleRate_ * 0.020), 0.0004f, 0.05f);

        int count = 0;
        int maxDriven = 0;
        const float invSr = static_cast<float>(1.0 / sampleRate_);
        const float velGain = 0.065f + 0.52f * std::pow(effVel, 1.45f);

        bowVelocity_ = effVel;
        bowEnv_ = isRestrike ? bowEnv_ : 0.0f;
        bowAttackAlpha_ = (exciterMode_ == ExciterMode::EBow)
                              ? std::clamp(1.0f / static_cast<float>(sampleRate_ * 0.28), 0.00005f, 0.01f)
                              : std::clamp(1.0f / static_cast<float>(sampleRate_ * 0.095), 0.0001f, 0.02f);
        bowReleaseAlpha_ = std::clamp(1.0f / static_cast<float>(sampleRate_ * 0.035), 0.0002f, 0.03f);

        const float initImpulseScale = (exciterMode_ == ExciterMode::Bowed) ? 0.14f
                                       : (exciterMode_ == ExciterMode::EBow) ? 0.06f
                                                                             : 1.0f;

        for (int k = 1; k <= kMaxPartials; ++k) {
            const float kf = static_cast<float>(k);
            const float stiffTerm = std::max(0.12f, 1.0f + B * kf * kf);
            float fk = kf * f0 * std::sqrt(stiffTerm);

            if (prep.type == PrepType::Bolt) {
                const float inten = std::clamp(prep.intensity, 0.0f, 1.0f);
                const float pos = std::clamp(prep.position, 0.08f, 0.48f);
                const float nodeFactor = std::sin(kPi * kf * pos);
                fk *= (1.0f + inten * 0.28f * nodeFactor * (k % 2 == 0 ? 1.0f : -0.75f));
            }

            if (fk >= nyquistLimit || fk < 18.0f) {
                break;
            }

            const size_t idx = static_cast<size_t>(count);

            const float strikeComb = std::abs(std::sin(kPi * kf * beta));
            const float strikeAmp = (exciterMode_ == ExciterMode::Plucked)
                                        ? (0.06f + 0.94f * strikeComb)
                                        : (0.14f + 0.86f * strikeComb);

            const float ratio = fk / hammerCutoffHz;
            const float specAmp = 1.0f / (1.0f + std::pow(ratio, 2.2f));
            const float bassRad = std::clamp(fk / (fk + 75.0f / std::sqrt(scale)), 0.28f, 1.0f);

            const float slopeExp = (exciterMode_ == ExciterMode::Plucked) ? 0.58f : 0.72f;
            float partialAmp = (1.0f / std::pow(kf, slopeExp)) * strikeAmp * specAmp * bassRad;
            partialAmp *= (0.78f + 0.44f * nextRand01());

            if (prep.type == PrepType::FeltMute) {
                const float inten = std::clamp(prep.intensity, 0.0f, 1.0f);
                partialAmp *= std::exp(-0.42f * inten * (kf - 1.0f));
            } else if (prep.type == PrepType::Tack) {
                const float inten = std::clamp(prep.intensity, 0.0f, 1.0f);
                if (k >= 3) partialAmp *= (1.0f + 1.35f * inten);
            } else if (prep.type == PrepType::Bolt) {
                const float inten = std::clamp(prep.intensity, 0.0f, 1.0f);
                if (k >= 2 && k <= 10) partialAmp *= (1.0f + 0.55f * inten);
            }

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

            const float rA = std::exp(-6.907755f / (static_cast<float>(sampleRate_) * t60Prompt));
            const float rB = std::exp(-6.907755f / (static_cast<float>(sampleRate_) * t60Sing));
            const float dampT60 = std::max(0.045f, baseReleaseT60 / (1.0f + 0.12f * kf));
            const float rDamp = std::exp(-6.907755f / (static_cast<float>(sampleRate_) * dampT60));

            const float wA = kTwoPi * fk * invSr;
            const float beatScale = isMultiString ? (0.65f + 0.70f * nextRand01()) : 0.28f;
            const float beatSign = (k % 2 == 0) ? 1.0f : -1.0f;
            const float fkB = fk * (1.0f + beatSign * detuneRatio * beatScale);
            const float wB = kTwoPi * std::min(fkB, nyquistLimit) * invSr;

            const float cosA = std::cos(wA);
            const float sinA = std::sin(wA);
            const float cosB = std::cos(wB);
            const float sinB = std::sin(wB);

            cosA_[idx] = cosA;
            sinA_[idx] = sinA;
            cosB_[idx] = cosB;
            sinB_[idx] = sinB;
            rA_[idx] = rA;
            rB_[idx] = rB;
            rDamp_[idx] = rDamp;

            // Pre-multiplied undamped rotation coefficients (hot path saves 4 muls/mode/sample!)
            cUndampA_[idx] = cosA * rA;
            sUndampA_[idx] = sinA * rA;
            cUndampB_[idx] = cosB * rB;
            sUndampB_[idx] = sinB * rB;

            float dw = 0.0f;
            if (exciterMode_ == ExciterMode::Bowed) {
                dw = partialAmp * (k <= 12 ? 1.0f : 0.45f) * 0.0022f;
            } else if (exciterMode_ == ExciterMode::EBow) {
                if (k == 1)      dw = partialAmp * 0.0018f;
                else if (k == 2) dw = partialAmp * 0.0013f;
                else if (k == 3) dw = partialAmp * 0.0007f;
                else if (k == 4) dw = partialAmp * 0.00025f;
            }
            driveWeight_[idx] = dw;
            if (dw > 0.0f) {
                maxDriven = count + 1;
            }

            const float ampTotal = partialAmp * velGain * initImpulseScale;
            const float singRatio = (!isUpright && isMultiString)
                                        ? (0.48f + 0.32f * unaCorda)
                                        : (isMultiString ? 0.48f : 0.32f);
            const float ampA = ampTotal * (1.0f - 0.35f * singRatio);
            const float ampB = ampTotal * singRatio;

            const float phaseB = nextRand01() * kTwoPi;
            if (!isRestrike) {
                reA_[idx] = 0.0f;
                imA_[idx] = ampA;
                reB_[idx] = std::cos(phaseB) * ampB * 0.25f;
                imB_[idx] = std::sin(phaseB) * ampB;
            } else {
                imA_[idx] += ampA;
                imB_[idx] += ampB * 0.85f;
            }

            ++count;
        }

        numPartials_ = count;
        drivePartialCount_ = maxDriven;

        const float unaSoft = 1.0f - 0.35f * unaCorda;
        if (exciterMode_ == ExciterMode::Hammer) {
            thumpEnv_ = (0.032f + 0.11f * std::pow(effVel, 1.4f)) * unaSoft;
            thumpDecay_ = std::exp(-1.0f / static_cast<float>(sampleRate_ * (isUpright ? 0.009 : 0.013)));
            const float knockHz = (prep.type == PrepType::Tack)
                                      ? 2400.0f
                                      : (380.0f + 460.0f * effHardness + 260.0f * keyPos);
            thumpLpAlpha_ = std::clamp(kTwoPi * knockHz * invSr, 0.03f, 0.42f);
        } else if (exciterMode_ == ExciterMode::Plucked) {
            thumpEnv_ = (0.015f + 0.055f * effVel) * unaSoft;
            thumpDecay_ = std::exp(-1.0f / static_cast<float>(sampleRate_ * 0.0025));
            thumpLpAlpha_ = std::clamp(kTwoPi * 3400.0f * invSr, 0.15f, 0.65f);
        } else {
            thumpEnv_ = 0.0f;
        }

        rngState_ = static_cast<uint32_t>(midiNote * 2654435761u ^ static_cast<uint32_t>(triggerStamp * 1013904223u)) | 1u;

        const float pan = (keyPos * 2.0f - 1.0f) * 0.72f * std::clamp(params.stereoWidth, 0.0f, 1.0f);
        const float angle = (pan + 1.0f) * 0.25f * kPi;
        panL_ = std::cos(angle);
        panR_ = std::sin(angle);

        voiceGain_ = 1.15f - 0.18f * keyPos;
    }

    // Block-based processing (up to 64 samples): keeps SoA arrays hot in L1 cache and
    // enables full SSE/AVX auto-vectorization across modal partials!
    void processBlock(const PedalState& pedals,
                      float* outL,
                      float* outR,
                      float* bridgeBuf,
                      int numSamples) {
        if (!active_ || numSamples <= 0) {
            return;
        }

        const float targetDamper = pedals.getDamperAmount(midiNote_, physics_.hasDamper);
        // Smooth damper once at block midpoint (~1.3 ms resolution at 48 kHz -> zero audible stepping)
        const float blockAlpha = 1.0f - std::pow(1.0f - damperSmoothAlpha_, static_cast<float>(numSamples));
        smoothedDamper_ += blockAlpha * (targetDamper - smoothedDamper_);

        const bool isDamping = (smoothedDamper_ > 0.001f);
        const bool isContinuous = (exciterMode_ == ExciterMode::Bowed || exciterMode_ == ExciterMode::EBow);
        const int count = numPartials_;

        // Choose rotation tables once per block (undamped uses pre-multiplied tables directly!)
        const float* cA = cUndampA_.data();
        const float* sA = sUndampA_.data();
        const float* cB = cUndampB_.data();
        const float* sB = sUndampB_.data();

        alignas(32) float cDampA[kMaxPartials];
        alignas(32) float sDampA[kMaxPartials];
        alignas(32) float cDampB[kMaxPartials];
        alignas(32) float sDampB[kMaxPartials];

        if (isDamping) {
            const float d2 = smoothedDamper_ * smoothedDamper_;
            for (int i = 0; i < count; ++i) {
                const float gA = rA_[static_cast<size_t>(i)] +
                                 (rDamp_[static_cast<size_t>(i)] - rA_[static_cast<size_t>(i)]) * d2;
                const float gB = rB_[static_cast<size_t>(i)] +
                                 (rDamp_[static_cast<size_t>(i)] - rB_[static_cast<size_t>(i)]) * d2;
                cDampA[i] = cosA_[static_cast<size_t>(i)] * gA;
                sDampA[i] = sinA_[static_cast<size_t>(i)] * gA;
                cDampB[i] = cosB_[static_cast<size_t>(i)] * gB;
                sDampB[i] = sinB_[static_cast<size_t>(i)] * gB;
            }
            cA = cDampA;
            sA = sDampA;
            cB = cDampB;
            sB = sDampB;
        }

        const bool held = isContinuous && pedals.isKeyHeld(midiNote_);
        const bool hasRattle = (prep_.type != PrepType::None && prep_.rattle > 0.01f);
        const float rattleAmt = std::clamp(prep_.rattle, 0.0f, 1.0f);
        const float rattleThresh = 0.020f * (1.15f - 0.75f * rattleAmt);
        const float gainL = voiceGain_ * panL_;
        const float gainR = voiceGain_ * panR_;

        float* __restrict reA = reA_.data();
        float* __restrict imA = imA_.data();
        float* __restrict reB = reB_.data();
        float* __restrict imB = imB_.data();

        for (int n = 0; n < numSamples; ++n) {
            float sum = 0.0f;

            // Branchless SIMD-vectorizable inner modal rotation loop
            for (int i = 0; i < count; ++i) {
                const float rA = reA[i];
                const float iA = imA[i];
                const float nReA = rA * cA[i] - iA * sA[i];
                const float nImA = rA * sA[i] + iA * cA[i];
                reA[i] = nReA;
                imA[i] = nImA;

                const float rB = reB[i];
                const float iB = imB[i];
                const float nReB = rB * cB[i] - iB * sB[i];
                const float nImB = rB * sB[i] + iB * cB[i];
                reB[i] = nReB;
                imB[i] = nImB;

                sum += nReA + nReB;
            }

            // Continuous Bowed / E-Bow self-sustaining excitation (only iterates driven partials!)
            if (isContinuous) {
                const float targetBow = held ? (0.30f + 0.70f * bowVelocity_) : 0.0f;
                const float alpha = held ? bowAttackAlpha_ : bowReleaseAlpha_;
                bowEnv_ += alpha * (targetBow - bowEnv_);
                const float driveCeiling = std::clamp(1.0f - energy_ * 3.2f, 0.0f, 1.0f);
                const float effDrive = bowEnv_ * driveCeiling;

                if (effDrive > 0.0005f) {
                    for (int i = 0; i < drivePartialCount_; ++i) {
                        const float push = effDrive * driveWeight_[static_cast<size_t>(i)];
                        if (push > 0.0f) {
                            const float invMagA = 1.0f / std::sqrt(reA[i] * reA[i] + imA[i] * imA[i] + 1.0e-10f);
                            reA[i] += reA[i] * (invMagA * push);
                            imA[i] += imA[i] * (invMagA * push);

                            const float invMagB = 1.0f / std::sqrt(reB[i] * reB[i] + imB[i] * imB[i] + 1.0e-10f);
                            const float pushB = push * 0.72f;
                            reB[i] += reB[i] * (invMagB * pushB);
                            imB[i] += imB[i] * (invMagB * pushB);
                        }
                    }
                    if (exciterMode_ == ExciterMode::Bowed) {
                        rngState_ ^= rngState_ << 13;
                        rngState_ ^= rngState_ >> 17;
                        rngState_ ^= rngState_ << 5;
                        const float white = (static_cast<float>(rngState_ & 0xFFFFu) / 32768.0f) - 1.0f;
                        bowLp_ += 0.14f * (white - bowLp_);
                        sum += bowLp_ * bowEnv_ * 0.018f;
                    }
                }
            }

            if (ageSamples_ < static_cast<uint64_t>(attackSamples_)) {
                const float t = static_cast<float>(ageSamples_) / static_cast<float>(attackSamples_);
                const float env = 0.5f - 0.5f * std::cos(kPi * t);
                sum *= env;
            }

            if (hasRattle) {
                const float absV = std::abs(sum);
                if (absV > rattleThresh) {
                    const float excess = absV - rattleThresh;
                    const float buzz = std::tanh(excess * (8.0f + 16.0f * rattleAmt)) * (0.24f * rattleAmt);
                    const float hp = buzz - rattleHpX_ + 0.78f * rattleHpY_;
                    rattleHpX_ = buzz;
                    rattleHpY_ = hp;
                    sum += hp;
                }
            }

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
            outL[n] += sum * gainL;
            outR[n] += sum * gainR;
            bridgeBuf[n] += sample;

            energy_ = energy_ * 0.998f + std::abs(sample) * 0.002f;
            ++ageSamples_;
        }

        // Dynamic partial pruning: drop trailing silent high partials at block boundary
        if (!isContinuous && ageSamples_ > static_cast<uint64_t>(attackSamples_)) {
            while (numPartials_ > 1) {
                const int last = numPartials_ - 1;
                const float magSq = reA[last] * reA[last] + imA[last] * imA[last] +
                                    reB[last] * reB[last] + imB[last] * imB[last];
                if (magSq < 1.0e-11f) {
                    --numPartials_;
                } else {
                    break;
                }
            }
        }

        if (!isContinuous || bowEnv_ < 0.001f) {
            if (ageSamples_ > static_cast<uint64_t>(sampleRate_ * 0.08) && energy_ < 1.5e-5f) {
                active_ = false;
            }
        }
    }

    bool isActive() const { return active_; }
    int getMidiNote() const { return midiNote_; }
    uint64_t getTriggerStamp() const { return triggerStamp_; }
    float getEnergy() const { return energy_; }

private:
    double sampleRate_ = 48000.0;
    bool active_ = false;
    int midiNote_ = -1;
    int numPartials_ = 0;
    int drivePartialCount_ = 0;
    int attackSamples_ = 32;
    uint64_t triggerStamp_ = 0;
    uint64_t ageSamples_ = 0;

    KeyPhysics physics_{};
    KeyPrepSlot prep_{};
    ExciterMode exciterMode_ = ExciterMode::Hammer;

    // 32-byte aligned Structure-of-Arrays (SoA) for SIMD auto-vectorization
    alignas(32) std::array<float, kMaxPartials> reA_{};
    alignas(32) std::array<float, kMaxPartials> imA_{};
    alignas(32) std::array<float, kMaxPartials> reB_{};
    alignas(32) std::array<float, kMaxPartials> imB_{};
    alignas(32) std::array<float, kMaxPartials> cosA_{};
    alignas(32) std::array<float, kMaxPartials> sinA_{};
    alignas(32) std::array<float, kMaxPartials> cosB_{};
    alignas(32) std::array<float, kMaxPartials> sinB_{};
    alignas(32) std::array<float, kMaxPartials> rA_{};
    alignas(32) std::array<float, kMaxPartials> rB_{};
    alignas(32) std::array<float, kMaxPartials> rDamp_{};
    alignas(32) std::array<float, kMaxPartials> cUndampA_{};
    alignas(32) std::array<float, kMaxPartials> sUndampA_{};
    alignas(32) std::array<float, kMaxPartials> cUndampB_{};
    alignas(32) std::array<float, kMaxPartials> sUndampB_{};
    alignas(32) std::array<float, kMaxPartials> driveWeight_{};

    float smoothedDamper_ = 0.0f;
    float damperSmoothAlpha_ = 0.001f;
    float panL_ = 0.707f;
    float panR_ = 0.707f;
    float voiceGain_ = 1.0f;
    float energy_ = 0.0f;

    float bowVelocity_ = 0.5f;
    float bowEnv_ = 0.0f;
    float bowAttackAlpha_ = 0.0002f;
    float bowReleaseAlpha_ = 0.001f;
    float bowLp_ = 0.0f;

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
