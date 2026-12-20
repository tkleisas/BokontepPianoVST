#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace bokontep {

enum class PianoModel : int {
    Grand = 0,
    Upright = 1
};

enum class PrepType : int {
    None = 0,
    FeltMute = 1,
    Bolt = 2,
    Tack = 3
};

struct KeyPrepSlot {
    PrepType type = PrepType::None;
    float position = 0.25f;   // Fractional position along string [0.05, 0.50]
    float intensity = 0.5f;   // Damping / mass / hardness intensity [0.0, 1.0]
    float rattle = 0.0f;      // Nonlinear buzz / rattle amount [0.0, 1.0]
};

struct GlobalParams {
    PianoModel model = PianoModel::Grand;
    float masterGain = 0.85f;      // [0.0, 1.5]
    float hammerHardness = 0.50f;  // [0.0, 1.0]
    float brightness = 0.60f;      // [0.0, 1.0]
    float decay = 0.65f;           // [0.0, 1.0]
    float strikePosition = 0.125f; // [0.05, 0.45]
    float inharmonicity = 0.35f;   // [0.0, 1.0]
    float unisonDetune = 0.35f;    // [0.0, 1.0]
    float stretchTuning = 0.65f;   // [0.0, 1.0]
    float sympathetic = 0.55f;     // [0.0, 1.0]
    float bodyResonance = 0.60f;   // [0.0, 1.0]
    float lidPosition = 0.85f;     // [0.0, 1.0] (Grand lid / Upright panel)
    float stereoWidth = 0.70f;     // [0.0, 1.0]
};

struct KeyPhysics {
    float fundamentalHz = 440.0f;
    float stringImpedance = 1.0f;  // Normalized wave impedance Z0
    float hammerMass = 0.008f;     // Effective hammer mass (kg)
    float hammerStiffness = 1.0e8f;// Nonlinear felt stiffness K
    float hammerExponent = 2.5f;   // Felt nonlinearity exponent p
    float baseDecaySeconds = 6.0f; // Natural undamped decay time
    float dispersionCoeff = 0.0f;  // Allpass dispersion coefficient
    float unisonDetuneCents = 0.8f;// Max unison spread in cents
    bool hasDamper = true;         // Top treble notes (> MIDI 88) have no dampers
    int numStrings = 3;            // 1 (bass), 2 (tenor), 3 (treble)
};

// Railsback stretch tuning offset in cents for an 88-key piano.
// Bass notes are tuned slightly flat (-16..-22 cents at A0),
// mid-register is near 0, and high treble stretches sharp (+24..+32 cents at C8).
inline float computeRailsbackCents(int midiNote, bool isUpright, float stretchAmount) {
    const float n = static_cast<float>(std::clamp(midiNote, 21, 108));
    // Centered around A4 (69) / C4 (60)
    const float x = (n - 60.0f) / 48.0f; // approx [-0.81, +1.0]
    // Asymmetric cubic curve matching classic Railsback measurements
    const float baseCents = (x < 0.0f)
                                ? (26.0f * x * x * x)   // down to ~ -14..-18c in bass
                                : (30.0f * x * x * x);  // up to ~ +30c at C8
    const float uprightScale = isUpright ? 1.18f : 1.0f;
    return baseCents * uprightScale * std::clamp(stretchAmount, 0.0f, 1.0f);
}

inline KeyPhysics computeKeyPhysics(int midiNote, const GlobalParams& params) {
    KeyPhysics kp;
    const int clampedNote = std::clamp(midiNote, 21, 108);
    // Normalized keyboard position: 0.0 at A0 (21), 1.0 at C8 (108)
    const float keyPos = static_cast<float>(clampedNote - 21) / 87.0f;
    const bool isUpright = (params.model == PianoModel::Upright);

    // Equal temperament + Railsback stretch tuning
    const float stretchCents = computeRailsbackCents(clampedNote, isUpright, params.stretchTuning);
    const float totalSemitones = (static_cast<float>(clampedNote) - 69.0f) + (stretchCents / 100.0f);
    kp.fundamentalHz = 440.0f * std::pow(2.0f, totalSemitones / 12.0f);

    // String count across 88-key range (monochords -> bichords -> trichords)
    if (clampedNote < 31) {
        kp.numStrings = 1;
    } else if (clampedNote < 43) {
        kp.numStrings = 2;
    } else {
        kp.numStrings = 3;
    }

    // Real pianos have no dampers above ~E6 (MIDI 88)
    kp.hasDamper = (clampedNote <= 88);

    // Unison detuning spread (cents): rich, musical piano beating across bichords & trichords
    const float detuneNorm = std::clamp(params.unisonDetune, 0.0f, 1.0f);
    kp.unisonDetuneCents = (0.45f + 3.2f * detuneNorm) * (0.85f + 0.45f * keyPos) * (isUpright ? 1.18f : 1.0f);

    // Effective string wave impedance scales down gently from bass to treble
    kp.stringImpedance = 1.6f * std::pow(0.45f, keyPos);

    // Hammer mass decreases from bass (~10g) to treble (~4g)
    kp.hammerMass = (0.010f * std::pow(0.40f, keyPos)) * (isUpright ? 0.90f : 1.0f);

    // Acoustic piano felt stiffness: balanced across registers so bass/mid have rich harmonics
    // and high treble has a warm, crystalline woody ping (not harsh metallic fizz)
    const float h = std::clamp(params.hammerHardness, 0.0f, 1.0f);
    const float baseK = isUpright ? 1.4e9f : 1.8e9f;
    kp.hammerStiffness = baseK * std::pow(14.0f, h) * std::pow(2.4f, keyPos);
    kp.hammerExponent = 2.2f + 0.9f * h;

    // Natural undamped decay time: longer in bass (~16s), shorter in treble (~1.4s)
    const float decayScale = 0.4f + 1.2f * std::clamp(params.decay, 0.0f, 1.0f);
    const float modelDecay = isUpright ? 0.78f : 1.0f;
    kp.baseDecaySeconds = (15.0f * std::pow(0.08f, keyPos) + 0.70f) * decayScale * modelDecay;

    // Allpass dispersion coefficient for wire stiffness (steeper on upright's shorter strings)
    const float inharm = std::clamp(params.inharmonicity, 0.0f, 1.0f);
    const float uprightFactor = isUpright ? 1.30f : 1.0f;
    kp.dispersionCoeff = std::clamp(0.075f * inharm * uprightFactor * (0.35f + 0.95f * keyPos * keyPos), 0.0f, 0.48f);

    return kp;
}

} // namespace bokontep
