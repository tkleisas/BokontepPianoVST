#include "dsp/PianoEngine.h"
#include "dsp/Presets.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {

int gTestsRun = 0;
int gTestsPassed = 0;

#define CHECK(cond, msg)                                                           \
    do {                                                                           \
        ++gTestsRun;                                                               \
        if (!(cond)) {                                                             \
            std::cerr << "[FAIL] " << __func__ << ": " << (msg) << "\n";           \
            return false;                                                          \
        } else {                                                                   \
            ++gTestsPassed;                                                        \
        }                                                                          \
    } while (false)

struct RenderStats {
    float peak = 0.0f;
    double rms = 0.0;
    bool allFinite = true;
    std::vector<float> mono;
};

RenderStats renderEngine(bokontep::PianoEngine& engine, double sampleRate, double seconds) {
    const size_t total = static_cast<size_t>(sampleRate * seconds);
    std::vector<float> bufL(total, 0.0f);
    std::vector<float> bufR(total, 0.0f);

    constexpr int kBlock = 64;
    for (size_t pos = 0; pos < total; pos += kBlock) {
        const int n = static_cast<int>(std::min<size_t>(kBlock, total - pos));
        engine.processBlock(bufL.data() + pos, bufR.data() + pos, n);
    }

    RenderStats st;
    st.mono.resize(total);
    double sumSq = 0.0;
    for (size_t i = 0; i < total; ++i) {
        const float l = bufL[i];
        const float r = bufR[i];
        if (!std::isfinite(l) || !std::isfinite(r)) {
            st.allFinite = false;
        }
        st.peak = std::max(st.peak, std::max(std::abs(l), std::abs(r)));
        const float m = 0.5f * (l + r);
        st.mono[i] = m;
        sumSq += static_cast<double>(l) * l + static_cast<double>(r) * r;
    }
    st.rms = std::sqrt(sumSq / static_cast<double>(std::max<size_t>(1, total * 2)));
    return st;
}

double windowRms(const std::vector<float>& x, size_t start, size_t end) {
    start = std::min(start, x.size());
    end = std::min(end, x.size());
    if (end <= start) return 0.0;
    double s = 0.0;
    for (size_t i = start; i < end; ++i) {
        s += static_cast<double>(x[i]) * x[i];
    }
    return std::sqrt(s / static_cast<double>(end - start));
}

// Measure energy at a specific frequency via single-bin DFT
double dftMag(const std::vector<float>& x, size_t start, size_t len, double freqHz, double sampleRate) {
    const size_t end = std::min(x.size(), start + len);
    if (end <= start) return 0.0;
    double re = 0.0, im = 0.0;
    const double w = 6.283185307179586 * freqHz / sampleRate;
    for (size_t i = start; i < end; ++i) {
        const double n = static_cast<double>(i - start);
        re += x[i] * std::cos(w * n);
        im += x[i] * std::sin(w * n);
    }
    return std::hypot(re, im) / static_cast<double>(end - start);
}

bool testStretchTuningAndPitchAccuracy() {
    // 1. Railsback curve: bass flat, treble sharp, upright steeper
    const float a0Grand   = bokontep::computeRailsbackCents(21, false, 1.0f);
    const float c4Grand   = bokontep::computeRailsbackCents(60, false, 1.0f);
    const float c8Grand   = bokontep::computeRailsbackCents(108, false, 1.0f);
    const float c8Upright = bokontep::computeRailsbackCents(108, true, 1.0f);

    CHECK(a0Grand < -10.0f, "A0 should stretch flat");
    CHECK(std::abs(c4Grand) < 0.1f, "C4 should be near 0 cents");
    CHECK(c8Grand > 20.0f, "C8 should stretch sharp");
    CHECK(c8Upright > c8Grand, "Upright stretch should be steeper than Grand");

    // 2. Verify rendered pitch matches target fundamental across low, mid, and high keys
    constexpr double kSr = 48000.0;
    bokontep::PianoEngine engine;
    engine.prepare(kSr);
    bokontep::GlobalParams gp;
    gp.bodyResonance = 0.0f;
    gp.sympathetic = 0.0f;
    gp.stretchTuning = 0.0f; // pure equal temperament for exact Hz check
    gp.unisonDetune = 0.0f;
    engine.setGlobalParams(gp);

    for (int note : {36, 60, 69, 84, 96, 108}) {
        engine.reset();
        const float targetHz = bokontep::computeKeyPhysics(note, gp).fundamentalHz;
        engine.noteOn(note, 0.85f);
        auto st = renderEngine(engine, kSr, 0.25);
        CHECK(st.allFinite && st.peak > 0.01f, "Note rendered cleanly");

        const double magAtTarget = dftMag(st.mono, 2000, 8192, targetHz, kSr);
        const double magOffLow   = dftMag(st.mono, 2000, 8192, targetHz * 0.94, kSr);
        const double magOffHigh  = dftMag(st.mono, 2000, 8192, targetHz * 1.06, kSr);
        CHECK(magAtTarget > magOffLow * 2.0 && magAtTarget > magOffHigh * 2.0,
              "Peak energy should lock tightly onto fundamental Hz for note " + std::to_string(note));
    }
    return true;
}

bool testVelocityDynamics() {
    constexpr double kSr = 48000.0;
    bokontep::PianoEngine engine;
    engine.prepare(kSr);
    bokontep::GlobalParams gp;
    engine.setGlobalParams(gp);

    engine.noteOn(60, 0.20f);
    auto soft = renderEngine(engine, kSr, 0.5);

    engine.reset();
    engine.noteOn(60, 0.98f);
    auto loud = renderEngine(engine, kSr, 0.5);

    CHECK(soft.allFinite && loud.allFinite, "Finite velocity renders");
    CHECK(loud.peak > soft.peak * 2.0f, "Forte should be significantly louder than piano");

    // Forte should have stronger 5th harmonic relative to fundamental than soft note
    const float f0 = bokontep::computeKeyPhysics(60, gp).fundamentalHz;
    const double softRatio = dftMag(soft.mono, 1000, 8192, f0 * 5.0, kSr) /
                             std::max(1e-9, dftMag(soft.mono, 1000, 8192, f0, kSr));
    const double loudRatio = dftMag(loud.mono, 1000, 8192, f0 * 5.0, kSr) /
                             std::max(1e-9, dftMag(loud.mono, 1000, 8192, f0, kSr));
    CHECK(loudRatio > softRatio * 1.3, "Forte strike must excite brighter upper harmonics than soft strike");
    return true;
}

bool testThreePedals() {
    // Unit-test PedalState directly for Sostenuto, Sustain, Half-Pedaling, and Undamped Treble
    bokontep::PedalState p;
    p.reset();
    CHECK(p.getDamperAmount(95, false) == 0.0f, "Top treble notes without dampers stay undamped");

    // Sostenuto latches only held notes
    p.setKeyHeld(36, true);
    p.setSostenuto(1.0f);
    p.setKeyHeld(36, false);
    p.setKeyHeld(67, true);
    p.setKeyHeld(67, false);
    CHECK(p.getDamperAmount(36, true) == 0.0f, "Sostenuto should keep latched C2 undamped");
    CHECK(p.getDamperAmount(67, true) == 1.0f, "Sostenuto should NOT latch G4 played after pedal press");
    p.setSostenuto(0.0f);
    CHECK(p.getDamperAmount(36, true) == 1.0f, "Releasing sostenuto should damp C2");

    // Half-pedaling
    p.setSustain(0.5f);
    CHECK(std::abs(p.getDamperAmount(60, true) - 0.5f) < 1e-4f, "Half-pedaling damper amount should be 0.5");

    // Audio test: Sustain ON vs Half-Pedal vs Sustain OFF
    constexpr double kSr = 48000.0;
    auto runReleaseTest = [&](int sustainCC) {
        bokontep::PianoEngine eng;
        eng.prepare(kSr);
        eng.handleControlChange(64, sustainCC);
        eng.noteOn(60, 0.85f);
        (void)renderEngine(eng, kSr, 0.10);
        eng.noteOff(60);
        return renderEngine(eng, kSr, 0.80);
    };

    auto offSt  = runReleaseTest(0);
    auto halfSt = runReleaseTest(64);
    auto fullSt = runReleaseTest(127);

    const double offTail  = windowRms(offSt.mono,  static_cast<size_t>(0.35 * kSr), static_cast<size_t>(0.75 * kSr));
    const double halfTail = windowRms(halfSt.mono, static_cast<size_t>(0.35 * kSr), static_cast<size_t>(0.75 * kSr));
    const double fullTail = windowRms(fullSt.mono, static_cast<size_t>(0.35 * kSr), static_cast<size_t>(0.75 * kSr));

    CHECK(fullTail > halfTail && halfTail > offTail, "Sustain > Half-Pedal > Dry release tail energy");

    // Una Corda softens peak
    bokontep::PianoEngine eng;
    eng.prepare(kSr);
    eng.noteOn(60, 0.85f);
    auto normal = renderEngine(eng, kSr, 0.25);
    eng.reset();
    eng.handleControlChange(67, 127);
    eng.noteOn(60, 0.85f);
    auto softPedal = renderEngine(eng, kSr, 0.25);
    CHECK(softPedal.peak < normal.peak, "Una Corda should soften note peak");
    return true;
}

bool testSympatheticHarpAndTuning() {
    // Scale quantization checks
    const int qFifth = bokontep::SympatheticHarp::quantizeNoteToScale(62, bokontep::SympatheticMode::OpenFifths, 0);
    CHECK((qFifth % 12) == 0 || (qFifth % 12) == 7, "OpenFifths quantizes to C or G for root C");

    const int qSitar = bokontep::SympatheticHarp::quantizeNoteToScale(61, bokontep::SympatheticMode::SitarTaraf, 0);
    const int pc = qSitar % 12;
    CHECK(pc == 0 || pc == 2 || pc == 4 || pc == 6 || pc == 7 || pc == 9 || pc == 11,
          "SitarTaraf quantizes to Raga Yaman scale degrees");

    // Audio test: Tuned Drone Harp produces measurable sympathetic band energy even with sustain OFF
    constexpr double kSr = 48000.0;
    bokontep::PianoEngine eng;
    eng.prepare(kSr);
    bokontep::GlobalParams gp;
    gp.sympathetic = 0.90f;
    gp.sympMode = bokontep::SympatheticMode::SitarTaraf;
    gp.sympRoot = 2; // D
    gp.sympTranspose = 12;
    gp.sympDrone = 0.85f;
    eng.setGlobalParams(gp);

    eng.noteOn(50, 0.90f); // D3
    auto st = renderEngine(eng, kSr, 0.6);
    CHECK(st.allFinite && st.peak > 0.05f, "Tuned Sitar Drone renders cleanly");

    std::array<float, bokontep::SympatheticHarp::kVisBands> bands{};
    eng.fillSympatheticVisualBands(bands);
    float maxBand = 0.0f;
    for (float b : bands) maxBand = std::max(maxBand, b);
    CHECK(maxBand > 1e-4f, "Sympathetic visual bands should light up when harp resonates");
    return true;
}

bool testAllExcitersAndSurrealPhysics() {
    constexpr double kSr = 48000.0;
    bokontep::PianoEngine eng;
    eng.prepare(kSr);

    // 1. Plucked
    {
        bokontep::GlobalParams gp;
        gp.exciterMode = bokontep::ExciterMode::Plucked;
        eng.setGlobalParams(gp);
        eng.reset();
        eng.noteOn(64, 0.85f);
        auto st = renderEngine(eng, kSr, 0.5);
        CHECK(st.allFinite && st.peak > 0.05f && st.peak <= 1.0f, "Plucked exciter finite & bounded");
    }

    // 2. Bowed & E-Bow: must continuously sustain while held, stay bounded, and decay on release
    for (auto mode : {bokontep::ExciterMode::Bowed, bokontep::ExciterMode::EBow}) {
        bokontep::GlobalParams gp;
        gp.exciterMode = mode;
        eng.setGlobalParams(gp);
        eng.reset();
        eng.noteOn(60, 0.80f);
        auto held = renderEngine(eng, kSr, 1.4);
        CHECK(held.allFinite && held.peak <= 1.0f, "Continuous exciter finite & bounded while held");

        const double lateHeldRms = windowRms(held.mono, static_cast<size_t>(0.9 * kSr), static_cast<size_t>(1.35 * kSr));
        CHECK(lateHeldRms > 0.005, "Bowed/E-Bow must sustain energy continuously while key is held");

        eng.noteOff(60);
        auto rel = renderEngine(eng, kSr, 1.2);
        const double endRelRms = windowRms(rel.mono, static_cast<size_t>(0.9 * kSr), static_cast<size_t>(1.15 * kSr));
        CHECK(rel.allFinite && endRelRms < lateHeldRms * 0.25, "Bowed/E-Bow must decay cleanly after key release");
    }

    // 3. Extreme Piano Scale (0.25x Micro & 4.0x Giant), Negative/Extreme Inharm Warp, All Materials
    for (float scale : {0.25f, 1.0f, 4.0f}) {
        for (float warp : {-1.0f, 0.0f, 1.0f}) {
            for (auto mat : {bokontep::BoardMaterial::SpruceWood,
                             bokontep::BoardMaterial::MetallicPlate,
                             bokontep::BoardMaterial::GlassCrystal}) {
                bokontep::GlobalParams gp;
                gp.pianoScale = scale;
                gp.inharmonicityWarp = warp;
                gp.boardMaterial = mat;
                eng.setGlobalParams(gp);
                eng.reset();
                eng.noteOn(24, 0.85f);
                eng.noteOn(60, 0.85f);
                eng.noteOn(104, 0.85f);
                auto st = renderEngine(eng, kSr, 0.3);
                CHECK(st.allFinite && st.peak > 0.01f && st.peak <= 1.0f,
                      "Surreal physics combination must remain strictly finite and bounded");
            }
        }
    }
    return true;
}

bool testPreparedPianoModes() {
    constexpr double kSr = 48000.0;
    bokontep::PianoEngine eng;
    eng.prepare(kSr);

    // Baseline unprepared C4
    eng.noteOn(60, 0.85f);
    auto base = renderEngine(eng, kSr, 0.8);

    // FeltMute should decay much faster than unprepared
    eng.reset();
    eng.setKeyPrepSlot(60, {bokontep::PrepType::FeltMute, 0.25f, 0.90f, 0.0f});
    eng.noteOn(60, 0.85f);
    auto felt = renderEngine(eng, kSr, 0.8);
    const double baseTail = windowRms(base.mono, static_cast<size_t>(0.4 * kSr), static_cast<size_t>(0.75 * kSr));
    const double feltTail = windowRms(felt.mono, static_cast<size_t>(0.4 * kSr), static_cast<size_t>(0.75 * kSr));
    CHECK(felt.allFinite && feltTail < baseTail * 0.45, "FeltMute should damp tail significantly faster");

    // Bolt at max intensity & max rattle must stay finite and bounded
    eng.reset();
    eng.setKeyPrepSlot(60, {bokontep::PrepType::Bolt, 0.27f, 1.0f, 1.0f});
    eng.noteOn(60, 1.0f);
    auto bolt = renderEngine(eng, kSr, 0.8);
    CHECK(bolt.allFinite && bolt.peak > 0.05f && bolt.peak <= 1.0f, "Max Bolt + Rattle stays finite & bounded");

    // Tack produces sharp finite transient
    eng.reset();
    eng.setKeyPrepSlot(60, {bokontep::PrepType::Tack, 0.15f, 1.0f, 0.4f});
    eng.noteOn(60, 0.90f);
    auto tack = renderEngine(eng, kSr, 0.5);
    CHECK(tack.allFinite && tack.peak > 0.05f && tack.peak <= 1.0f, "Tack preparation stays finite & bounded");
    return true;
}

bool testMultiSampleRateAndPolyphonyStress() {
    for (double sr : {44100.0, 48000.0, 96000.0}) {
        bokontep::PianoEngine eng;
        eng.prepare(sr);
        eng.handleControlChange(64, 127); // Sustain ON

        // Trigger 80 notes (> 64 voice limit) to exercise voice stealing
        for (int n = 24; n < 104; ++n) {
            eng.noteOn(n, 0.70f);
            float l[16], r[16];
            eng.processBlock(l, r, 16);
        }
        CHECK(eng.getActiveVoiceCount() <= static_cast<int>(bokontep::PianoEngine::kMaxVoices),
              "Active voices must never exceed kMaxVoices");

        auto st = renderEngine(eng, sr, 0.15);
        CHECK(st.allFinite && st.peak <= 1.0f, "80-note polyphony stress must stay finite & bounded");

        // Release all notes & sustain -> all voices must deactivate cleanly
        eng.handleControlChange(123, 0);
        eng.handleControlChange(64, 0);
        auto tail = renderEngine(eng, sr, 1.8);
        CHECK(tail.allFinite, "Release tail finite");
        CHECK(eng.getActiveVoiceCount() == 0, "All voices should deactivate cleanly after release");
    }
    return true;
}

bool testAllFactoryPresets() {
    constexpr double kSr = 48000.0;
    bokontep::PianoEngine eng;
    eng.prepare(kSr);

    const auto& presets = bokontep::getFactoryPresets();
    CHECK(presets.size() == 10, "Expected 10 factory presets");

    for (const auto& preset : presets) {
        eng.reset();
        eng.setGlobalParams(preset.params);
        std::array<bokontep::KeyPrepSlot, bokontep::kNumPianoKeys> slots{};
        bokontep::populatePrepProfile(preset.prepProfile, slots);
        eng.setAllPrepSlots(slots);

        eng.noteOn(48, 0.85f);
        eng.noteOn(60, 0.85f);
        eng.noteOn(67, 0.85f);
        auto st = renderEngine(eng, kSr, 0.45);
        CHECK(st.allFinite && st.peak > 0.02f && st.peak <= 1.0f,
              std::string("Factory preset failed sanity check: ") + preset.name);
    }
    return true;
}

} // namespace

int main() {
    bool ok = true;
    ok &= testStretchTuningAndPitchAccuracy();
    ok &= testVelocityDynamics();
    ok &= testThreePedals();
    ok &= testSympatheticHarpAndTuning();
    ok &= testAllExcitersAndSurrealPhysics();
    ok &= testPreparedPianoModes();
    ok &= testMultiSampleRateAndPolyphonyStress();
    ok &= testAllFactoryPresets();

    std::cout << "BokontepPiano DSP Test Suite: " << gTestsPassed << " / " << gTestsRun
              << " checks passed.\n";
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
