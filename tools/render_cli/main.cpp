#include "dsp/PianoEngine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

void writeWav16Stereo(const std::string& path,
                      const std::vector<float>& left,
                      const std::vector<float>& right,
                      uint32_t sampleRate) {
    const uint32_t numSamples = static_cast<uint32_t>(left.size());
    const uint16_t numChannels = 2;
    const uint16_t bitsPerSample = 16;
    const uint32_t byteRate = sampleRate * numChannels * (bitsPerSample / 8);
    const uint16_t blockAlign = numChannels * (bitsPerSample / 8);
    const uint32_t dataSize = numSamples * blockAlign;
    const uint32_t chunkSize = 36 + dataSize;

    std::ofstream out(path, std::ios::binary);
    auto writeU32 = [&](uint32_t v) { out.write(reinterpret_cast<const char*>(&v), 4); };
    auto writeU16 = [&](uint16_t v) { out.write(reinterpret_cast<const char*>(&v), 2); };

    out.write("RIFF", 4);
    writeU32(chunkSize);
    out.write("WAVE", 4);

    out.write("fmt ", 4);
    writeU32(16);
    writeU16(1); // PCM
    writeU16(numChannels);
    writeU32(sampleRate);
    writeU32(byteRate);
    writeU16(blockAlign);
    writeU16(bitsPerSample);

    out.write("data", 4);
    writeU32(dataSize);

    for (uint32_t i = 0; i < numSamples; ++i) {
        const auto toInt16 = [](float x) -> int16_t {
            const float c = std::clamp(x, -1.0f, 1.0f);
            return static_cast<int16_t>(std::lround(c * 32767.0f));
        };
        const int16_t l = toInt16(left[i]);
        const int16_t r = toInt16(right[i]);
        out.write(reinterpret_cast<const char*>(&l), 2);
        out.write(reinterpret_cast<const char*>(&r), 2);
    }
}

struct ScheduledEvent {
    double timeSec;
    enum class Type { NoteOn, NoteOff, CC } type;
    int a; // note or cc
    int b; // vel(0..127) or ccVal(0..127)
};

} // namespace

int main(int argc, char** argv) {
    const std::string outPath = (argc > 1) ? argv[1] : "test_render.wav";
    const std::string modeArg = (argc > 2) ? argv[2] : "";
    const bool usePrepared = (modeArg == "--prepared");
    const bool useSurreal  = (modeArg == "--surreal");
    constexpr uint32_t kSampleRate = 48000;
    constexpr double kDurationSec = 7.5;
    const size_t totalSamples = static_cast<size_t>(kSampleRate * kDurationSec);

    bokontep::PianoEngine engine;
    engine.prepare(static_cast<double>(kSampleRate));

    bokontep::GlobalParams params;
    params.model = bokontep::PianoModel::Grand;
    params.masterGain = 0.85f;

    if (useSurreal) {
        params.exciterMode = bokontep::ExciterMode::EBow;
        params.boardMaterial = bokontep::BoardMaterial::GlassCrystal;
        params.pianoScale = 2.5f;
        params.inharmonicityWarp = -0.5f;
        params.sympMode = bokontep::SympatheticMode::SitarTaraf;
        params.sympRoot = 2;
        params.sympTranspose = 12;
        params.sympDrone = 0.75f;
        params.sympathetic = 0.85f;
    }

    engine.setGlobalParams(params);

    if (usePrepared) {
        for (int n = 36; n <= 55; ++n) {
            engine.setKeyPrepSlot(n, {bokontep::PrepType::Bolt, 0.25f, 0.72f, 0.42f});
        }
        for (int n = 56; n <= 67; ++n) {
            engine.setKeyPrepSlot(n, {bokontep::PrepType::FeltMute, 0.22f, 0.78f, 0.0f});
        }
        for (int n = 68; n <= 88; ++n) {
            engine.setKeyPrepSlot(n, {bokontep::PrepType::Tack, 0.15f, 0.80f, 0.18f});
        }
    }

    // Musical test sequence covering velocity dynamics + all 3 pedals:
    // 0.0 - 2.6s: Cmaj9 arpeggio with Sustain pedal (CC64)
    // 3.0 - 5.0s: Sostenuto test (hold C3, engage CC66, release C3, play staccato notes)
    // 5.2 - 7.0s: Una Corda (CC67) soft chord
    std::vector<ScheduledEvent> events = {
        {0.05, ScheduledEvent::Type::CC, 64, 127}, // Sustain ON
        {0.10, ScheduledEvent::Type::NoteOn, 48, 85},  // C3
        {0.35, ScheduledEvent::Type::NoteOn, 55, 78},  // G3
        {0.60, ScheduledEvent::Type::NoteOn, 64, 92},  // E4
        {0.85, ScheduledEvent::Type::NoteOn, 71, 88},  // B4
        {1.10, ScheduledEvent::Type::NoteOn, 74, 100}, // D5
        {1.40, ScheduledEvent::Type::NoteOff, 48, 0},
        {1.40, ScheduledEvent::Type::NoteOff, 55, 0},
        {1.40, ScheduledEvent::Type::NoteOff, 64, 0},
        {1.40, ScheduledEvent::Type::NoteOff, 71, 0},
        {1.40, ScheduledEvent::Type::NoteOff, 74, 0},
        {2.30, ScheduledEvent::Type::CC, 64, 64},  // Half-pedaling
        {2.65, ScheduledEvent::Type::CC, 64, 0},   // Sustain OFF

        // Sostenuto test
        {3.00, ScheduledEvent::Type::NoteOn, 36, 105}, // C2 bass
        {3.10, ScheduledEvent::Type::CC, 66, 127},     // Sostenuto ON (latches C2)
        {3.25, ScheduledEvent::Type::NoteOff, 36, 0},  // Release C2 (stays sustained!)
        {3.50, ScheduledEvent::Type::NoteOn, 67, 80},  // G4 staccato
        {3.65, ScheduledEvent::Type::NoteOff, 67, 0},
        {4.00, ScheduledEvent::Type::NoteOn, 72, 85},  // C5 staccato
        {4.15, ScheduledEvent::Type::NoteOff, 72, 0},
        {4.80, ScheduledEvent::Type::CC, 66, 0},       // Sostenuto OFF (C2 damps)

        // Una corda soft chord
        {5.20, ScheduledEvent::Type::CC, 67, 127},     // Una Corda ON
        {5.25, ScheduledEvent::Type::CC, 64, 127},     // Sustain ON
        {5.30, ScheduledEvent::Type::NoteOn, 60, 55},  // C4
        {5.32, ScheduledEvent::Type::NoteOn, 64, 52},  // E4
        {5.34, ScheduledEvent::Type::NoteOn, 67, 50},  // G4
        {5.36, ScheduledEvent::Type::NoteOn, 72, 48},  // C5
        {5.80, ScheduledEvent::Type::NoteOff, 60, 0},
        {5.80, ScheduledEvent::Type::NoteOff, 64, 0},
        {5.80, ScheduledEvent::Type::NoteOff, 67, 0},
        {5.80, ScheduledEvent::Type::NoteOff, 72, 0},
        {7.10, ScheduledEvent::Type::CC, 64, 0},
        {7.10, ScheduledEvent::Type::CC, 67, 0},
    };

    std::vector<float> outL(totalSamples, 0.0f);
    std::vector<float> outR(totalSamples, 0.0f);

    size_t eventIdx = 0;
    constexpr size_t kBlockSize = 64;

    float peak = 0.0f;
    double sumSq = 0.0;
    bool hasNonFinite = false;

    for (size_t pos = 0; pos < totalSamples; pos += kBlockSize) {
        const size_t n = std::min(kBlockSize, totalSamples - pos);
        const double blockEndSec = static_cast<double>(pos + n) / static_cast<double>(kSampleRate);

        while (eventIdx < events.size() && events[eventIdx].timeSec <= blockEndSec) {
            const auto& e = events[eventIdx++];
            if (e.type == ScheduledEvent::Type::NoteOn) {
                engine.noteOn(e.a, static_cast<float>(e.b) / 127.0f);
            } else if (e.type == ScheduledEvent::Type::NoteOff) {
                engine.noteOff(e.a);
            } else {
                engine.handleControlChange(e.a, e.b);
            }
        }

        engine.processBlock(outL.data() + pos, outR.data() + pos, static_cast<int>(n));

        for (size_t i = 0; i < n; ++i) {
            const float l = outL[pos + i];
            const float r = outR[pos + i];
            if (!std::isfinite(l) || !std::isfinite(r)) {
                hasNonFinite = true;
            }
            peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
            sumSq += static_cast<double>(l) * l + static_cast<double>(r) * r;
        }
    }

    const double rms = std::sqrt(sumSq / static_cast<double>(totalSamples * 2));
    writeWav16Stereo(outPath, outL, outR, kSampleRate);

    std::cout << "Rendered: " << outPath << "\n"
              << "  Duration: " << kDurationSec << " s @ " << kSampleRate << " Hz\n"
              << "  Peak:     " << peak << "\n"
              << "  RMS:      " << rms << "\n"
              << "  Finite:   " << (hasNonFinite ? "FAIL (NaN/Inf detected!)" : "OK") << "\n"
              << "  End active voices: " << engine.getActiveVoiceCount() << "\n";

    return hasNonFinite ? 1 : 0;
}
