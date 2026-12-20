#include "PluginProcessor.h"
#include "ParameterIDs.h"
#include "dsp/PianoConstants.h"
#include "dsp/Presets.h"
#include "ui/PianoEditor.h"

#include <algorithm>
#include <cmath>

BokontepPianoAudioProcessor::BokontepPianoAudioProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts_(*this, nullptr, "BokontepState", createParameterLayout()) {}

juce::AudioProcessorValueTreeState::ParameterLayout
BokontepPianoAudioProcessor::createParameterLayout() {
    using namespace bokontep::ParamIDs;
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{model, 1},
        "Piano Model",
        juce::StringArray{"Grand Piano", "Upright Piano"},
        0));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{hammerHardness, 1},
        "Hammer Hardness",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f),
        0.52f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{brightness, 1},
        "Brightness",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f),
        0.62f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{decay, 1},
        "Decay",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f),
        0.68f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{strikePosition, 1},
        "Strike Position",
        juce::NormalisableRange<float>(0.05f, 0.45f, 0.001f),
        0.125f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{inharmonicity, 1},
        "Inharmonicity",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f),
        0.35f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{unisonDetune, 1},
        "Unison Detune",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f),
        0.35f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{stretchTuning, 1},
        "Stretch Tuning",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f),
        0.65f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{sympathetic, 1},
        "Sympathetic Resonance",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f),
        0.55f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{bodyResonance, 1},
        "Soundboard & Enclosure",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f),
        0.62f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{lidPosition, 1},
        "Lid / Panel Position",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f),
        0.88f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{stereoWidth, 1},
        "Stereo Width",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f),
        0.72f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{masterGain, 1},
        "Master Gain",
        juce::NormalisableRange<float>(0.0f, 1.5f, 0.001f),
        0.85f));

    // Extended / Surreal parameters (v0.2.0)
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{exciterMode, 1},
        "Exciter Mode",
        juce::StringArray{"Hammer", "Plucked", "Bowed", "E-Bow"},
        0));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{boardMaterial, 1},
        "Soundboard Material",
        juce::StringArray{"Spruce Wood", "Metallic Plate", "Glass Crystal"},
        0));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{pianoScale, 1},
        "Piano Scale",
        juce::NormalisableRange<float>(0.25f, 4.0f, 0.01f, 0.5f),
        1.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{inharmonicityWarp, 1},
        "Inharmonicity Warp",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.005f),
        0.0f));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{sympMode, 1},
        "Sympathetic Tuning",
        juce::StringArray{"Natural 88-Key", "Transpose", "Open Fifths",
                          "Major Pentatonic", "Minor Pentatonic", "Sitar / Taraf"},
        0));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{sympRoot, 1},
        "Sympathetic Root",
        juce::StringArray{"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"},
        0));

    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{sympTranspose, 1},
        "Sympathetic Transpose",
        -24, 24, 0));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{sympDrone, 1},
        "Sympathetic Drone",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.005f),
        0.0f));

    return {params.begin(), params.end()};
}

const juce::String BokontepPianoAudioProcessor::getProgramName(int index) {
    const auto& presets = bokontep::getFactoryPresets();
    const int idx = std::clamp(index, 0, static_cast<int>(presets.size()) - 1);
    return presets[static_cast<size_t>(idx)].name;
}

void BokontepPianoAudioProcessor::publishPrepSlotsLockFree() {
    const int nextIdx = 1 - activePrepBuf_.load(std::memory_order_relaxed);
    prepBuffers_[static_cast<size_t>(nextIdx)] = uiPrepSlots_;
    activePrepBuf_.store(nextIdx, std::memory_order_release);
    prepVersion_.fetch_add(1, std::memory_order_release);
}

void BokontepPianoAudioProcessor::setPrepRange(int lowMidiNote,
                                               int highMidiNote,
                                               const bokontep::KeyPrepSlot& slot) {
    const int lo = std::clamp(std::min(lowMidiNote, highMidiNote),
                              bokontep::kFirstMidiNote, bokontep::kLastMidiNote);
    const int hi = std::clamp(std::max(lowMidiNote, highMidiNote),
                              bokontep::kFirstMidiNote, bokontep::kLastMidiNote);
    for (int n = lo; n <= hi; ++n) {
        uiPrepSlots_[static_cast<size_t>(bokontep::midiToKeyIndex(n))] = slot;
    }
    publishPrepSlotsLockFree();
}

void BokontepPianoAudioProcessor::clearAllPreparations() {
    uiPrepSlots_.fill(bokontep::KeyPrepSlot{});
    publishPrepSlotsLockFree();
}

bokontep::KeyPrepSlot BokontepPianoAudioProcessor::getKeyPrepSlot(int midiNote) const {
    return uiPrepSlots_[static_cast<size_t>(bokontep::midiToKeyIndex(midiNote))];
}

void BokontepPianoAudioProcessor::applyPreset(int presetIndex) {
    using namespace bokontep::ParamIDs;
    const auto& presets = bokontep::getFactoryPresets();
    currentPreset_ = std::clamp(presetIndex, 0, static_cast<int>(presets.size()) - 1);
    const auto& preset = presets[static_cast<size_t>(currentPreset_)];
    const auto& g = preset.params;

    auto setParam = [this](const char* id, float plainValue) {
        if (auto* p = apvts_.getParameter(id)) {
            p->setValueNotifyingHost(p->convertTo0to1(plainValue));
        }
    };

    setParam(model, static_cast<float>(g.model));
    setParam(hammerHardness, g.hammerHardness);
    setParam(brightness, g.brightness);
    setParam(decay, g.decay);
    setParam(strikePosition, g.strikePosition);
    setParam(inharmonicity, g.inharmonicity);
    setParam(unisonDetune, g.unisonDetune);
    setParam(stretchTuning, g.stretchTuning);
    setParam(sympathetic, g.sympathetic);
    setParam(bodyResonance, g.bodyResonance);
    setParam(lidPosition, g.lidPosition);
    setParam(stereoWidth, g.stereoWidth);
    setParam(exciterMode, static_cast<float>(g.exciterMode));
    setParam(boardMaterial, static_cast<float>(g.boardMaterial));
    setParam(pianoScale, g.pianoScale);
    setParam(inharmonicityWarp, g.inharmonicityWarp);
    setParam(sympMode, static_cast<float>(g.sympMode));
    setParam(sympRoot, static_cast<float>(g.sympRoot));
    setParam(sympTranspose, static_cast<float>(g.sympTranspose));
    setParam(sympDrone, g.sympDrone);

    bokontep::populatePrepProfile(preset.prepProfile, uiPrepSlots_);
    publishPrepSlotsLockFree();
}

void BokontepPianoAudioProcessor::prepareToPlay(double sampleRate, int /*samplesPerBlock*/) {
    engine_.prepare(sampleRate);
    syncGlobalParamsFromAPVTS();
}

void BokontepPianoAudioProcessor::releaseResources() {
    engine_.reset();
}

bool BokontepPianoAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void BokontepPianoAudioProcessor::syncGlobalParamsFromAPVTS() {
    using namespace bokontep::ParamIDs;
    bokontep::GlobalParams gp;
    gp.model = (static_cast<int>(apvts_.getRawParameterValue(model)->load()) == 1)
                   ? bokontep::PianoModel::Upright
                   : bokontep::PianoModel::Grand;
    gp.hammerHardness = apvts_.getRawParameterValue(hammerHardness)->load();
    gp.brightness = apvts_.getRawParameterValue(brightness)->load();
    gp.decay = apvts_.getRawParameterValue(decay)->load();
    gp.strikePosition = apvts_.getRawParameterValue(strikePosition)->load();
    gp.inharmonicity = apvts_.getRawParameterValue(inharmonicity)->load();
    gp.unisonDetune = apvts_.getRawParameterValue(unisonDetune)->load();
    gp.stretchTuning = apvts_.getRawParameterValue(stretchTuning)->load();
    gp.sympathetic = apvts_.getRawParameterValue(sympathetic)->load();
    gp.bodyResonance = apvts_.getRawParameterValue(bodyResonance)->load();
    gp.lidPosition = apvts_.getRawParameterValue(lidPosition)->load();
    gp.stereoWidth = apvts_.getRawParameterValue(stereoWidth)->load();
    gp.masterGain = apvts_.getRawParameterValue(masterGain)->load();

    gp.exciterMode = static_cast<bokontep::ExciterMode>(
        std::clamp(static_cast<int>(apvts_.getRawParameterValue(exciterMode)->load()), 0, 3));
    gp.boardMaterial = static_cast<bokontep::BoardMaterial>(
        std::clamp(static_cast<int>(apvts_.getRawParameterValue(boardMaterial)->load()), 0, 2));
    gp.pianoScale = apvts_.getRawParameterValue(pianoScale)->load();
    gp.inharmonicityWarp = apvts_.getRawParameterValue(inharmonicityWarp)->load();
    gp.sympMode = static_cast<bokontep::SympatheticMode>(
        std::clamp(static_cast<int>(apvts_.getRawParameterValue(sympMode)->load()), 0, 5));
    gp.sympRoot = std::clamp(static_cast<int>(apvts_.getRawParameterValue(sympRoot)->load()), 0, 11);
    gp.sympTranspose = std::clamp(static_cast<int>(apvts_.getRawParameterValue(sympTranspose)->load()), -24, 24);
    gp.sympDrone = apvts_.getRawParameterValue(sympDrone)->load();

    engine_.setGlobalParams(gp);
}

void BokontepPianoAudioProcessor::setUiPedalOverride(int ccNumber, float value01) {
    if (ccNumber == 64) {
        uiSustain_.store(value01, std::memory_order_relaxed);
    } else if (ccNumber == 66) {
        uiSostenuto_.store(value01, std::memory_order_relaxed);
    } else if (ccNumber == 67) {
        uiUnaCorda_.store(value01, std::memory_order_relaxed);
    }
}

void BokontepPianoAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                               juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    if (numSamples <= 0) {
        return;
    }

    buffer.clear();
    syncGlobalParamsFromAPVTS();

    // Lock-free sync of 88-key preparation slots whenever UI/preset updates them
    const uint64_t ver = prepVersion_.load(std::memory_order_acquire);
    if (ver != lastAudioPrepVersion_) {
        const int idx = activePrepBuf_.load(std::memory_order_acquire);
        engine_.setAllPrepSlots(prepBuffers_[static_cast<size_t>(idx)]);
        lastAudioPrepVersion_ = ver;
    }

    if (const float s = uiSustain_.exchange(-1.0f, std::memory_order_relaxed); s >= 0.0f) {
        engine_.handleControlChange(64, static_cast<int>(std::lround(s * 127.0f)));
    }
    if (const float s = uiSostenuto_.exchange(-1.0f, std::memory_order_relaxed); s >= 0.0f) {
        engine_.handleControlChange(66, static_cast<int>(std::lround(s * 127.0f)));
    }
    if (const float s = uiUnaCorda_.exchange(-1.0f, std::memory_order_relaxed); s >= 0.0f) {
        engine_.handleControlChange(67, static_cast<int>(std::lround(s * 127.0f)));
    }

    keyboardState_.processNextMidiBuffer(midiMessages, 0, numSamples, true);

    auto* outL = buffer.getWritePointer(0);
    auto* outR = buffer.getWritePointer(1);

    int currentSample = 0;
    for (const auto metadata : midiMessages) {
        const int eventPos = std::clamp(metadata.samplePosition, currentSample, numSamples);
        if (eventPos > currentSample) {
            engine_.processBlock(outL + currentSample, outR + currentSample, eventPos - currentSample);
            currentSample = eventPos;
        }

        const auto msg = metadata.getMessage();
        if (msg.isNoteOn()) {
            engine_.noteOn(msg.getNoteNumber(), msg.getFloatVelocity());
            lastNoteMidi_.store(msg.getNoteNumber(), std::memory_order_relaxed);
            lastNoteVelocity_.store(msg.getFloatVelocity(), std::memory_order_relaxed);
            noteTriggerCount_.fetch_add(1, std::memory_order_relaxed);
        } else if (msg.isNoteOff()) {
            engine_.noteOff(msg.getNoteNumber());
        } else if (msg.isController()) {
            engine_.handleControlChange(msg.getControllerNumber(), msg.getControllerValue());
        } else if (msg.isAllNotesOff()) {
            engine_.handleControlChange(123, 0);
        } else if (msg.isAllSoundOff()) {
            engine_.handleControlChange(120, 0);
        }
    }

    if (currentSample < numSamples) {
        engine_.processBlock(outL + currentSample, outR + currentSample, numSamples - currentSample);
    }

    const auto& pedals = engine_.getPedalState();
    sustainTelemetry_.store(pedals.getSustain(), std::memory_order_relaxed);
    sostenutoTelemetry_.store(pedals.isSostenutoEngaged(), std::memory_order_relaxed);
    unaCordaTelemetry_.store(pedals.getUnaCorda(), std::memory_order_relaxed);
    activeVoicesTelemetry_.store(engine_.getActiveVoiceCount(), std::memory_order_relaxed);

    float pL = 0.0f;
    float pR = 0.0f;
    for (int i = 0; i < numSamples; ++i) {
        pL = std::max(pL, std::abs(outL[i]));
        pR = std::max(pR, std::abs(outR[i]));
    }
    peakL_.store(pL, std::memory_order_relaxed);
    peakR_.store(pR, std::memory_order_relaxed);

    std::array<float, bokontep::SympatheticHarp::kVisBands> bands{};
    engine_.fillSympatheticVisualBands(bands);
    for (size_t b = 0; b < bands.size(); ++b) {
        sympBands_[b].store(bands[b], std::memory_order_relaxed);
    }
}

juce::AudioProcessorEditor* BokontepPianoAudioProcessor::createEditor() {
    return new BokontepPianoEditor(*this);
}

void BokontepPianoAudioProcessor::getStateInformation(juce::MemoryBlock& destData) {
    auto state = apvts_.copyState();
    if (auto xml = state.createXml()) {
        auto* prepsXml = xml->createNewChildElement("Preparations");
        for (int i = 0; i < 88; ++i) {
            const auto& slot = uiPrepSlots_[static_cast<size_t>(i)];
            if (slot.type != bokontep::PrepType::None) {
                auto* keyXml = prepsXml->createNewChildElement("Key");
                keyXml->setAttribute("note", 21 + i);
                keyXml->setAttribute("type", static_cast<int>(slot.type));
                keyXml->setAttribute("pos", static_cast<double>(slot.position));
                keyXml->setAttribute("intensity", static_cast<double>(slot.intensity));
                keyXml->setAttribute("rattle", static_cast<double>(slot.rattle));
            }
        }
        copyXmlToBinary(*xml, destData);
    }
}

void BokontepPianoAudioProcessor::setStateInformation(const void* data, int sizeInBytes) {
    if (auto xml = getXmlFromBinary(data, sizeInBytes)) {
        if (xml->hasTagName(apvts_.state.getType())) {
            uiPrepSlots_.fill(bokontep::KeyPrepSlot{});
            if (auto* prepsXml = xml->getChildByName("Preparations")) {
                for (auto* keyXml : prepsXml->getChildWithTagNameIterator("Key")) {
                    const int note = keyXml->getIntAttribute("note", -1);
                    if (note >= 21 && note <= 108) {
                        bokontep::KeyPrepSlot slot;
                        slot.type = static_cast<bokontep::PrepType>(
                            std::clamp(keyXml->getIntAttribute("type", 0), 0, 3));
                        slot.position = static_cast<float>(keyXml->getDoubleAttribute("pos", 0.25));
                        slot.intensity = static_cast<float>(keyXml->getDoubleAttribute("intensity", 0.5));
                        slot.rattle = static_cast<float>(keyXml->getDoubleAttribute("rattle", 0.0));
                        uiPrepSlots_[static_cast<size_t>(note - 21)] = slot;
                    }
                }
                xml->removeChildElement(prepsXml, true);
            }
            apvts_.replaceState(juce::ValueTree::fromXml(*xml));
            publishPrepSlotsLockFree();
        }
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new BokontepPianoAudioProcessor();
}
