#include "PluginProcessor.h"
#include "ParameterIDs.h"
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

    return {params.begin(), params.end()};
}

const juce::String BokontepPianoAudioProcessor::getProgramName(int index) {
    switch (index) {
        case 0: return "Concert Grand (Open Lid)";
        case 1: return "Intimate Grand (Half Lid)";
        case 2: return "Studio Upright";
        case 3: return "Mellow Felt Upright";
        case 4: return "Prepared: Cage Bolts & Mutes";
        case 5: return "Prepared: Tack Upright";
        default: return "Concert Grand (Open Lid)";
    }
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
    const int lo = std::clamp(std::min(lowMidiNote, highMidiNote), 21, 108);
    const int hi = std::clamp(std::max(lowMidiNote, highMidiNote), 21, 108);
    for (int n = lo; n <= hi; ++n) {
        uiPrepSlots_[static_cast<size_t>(n - 21)] = slot;
    }
    publishPrepSlotsLockFree();
}

void BokontepPianoAudioProcessor::clearAllPreparations() {
    uiPrepSlots_.fill(bokontep::KeyPrepSlot{});
    publishPrepSlotsLockFree();
}

bokontep::KeyPrepSlot BokontepPianoAudioProcessor::getKeyPrepSlot(int midiNote) const {
    const int idx = std::clamp(midiNote - 21, 0, 87);
    return uiPrepSlots_[static_cast<size_t>(idx)];
}

void BokontepPianoAudioProcessor::applyPreset(int presetIndex) {
    using namespace bokontep::ParamIDs;
    currentPreset_ = std::clamp(presetIndex, 0, 5);

    auto setParam = [this](const char* id, float plainValue) {
        if (auto* p = apvts_.getParameter(id)) {
            p->setValueNotifyingHost(p->convertTo0to1(plainValue));
        }
    };

    uiPrepSlots_.fill(bokontep::KeyPrepSlot{});

    switch (currentPreset_) {
        case 0: // Concert Grand (Open Lid)
            setParam(model, 0.0f);
            setParam(hammerHardness, 0.55f);
            setParam(brightness, 0.65f);
            setParam(decay, 0.72f);
            setParam(strikePosition, 0.125f);
            setParam(inharmonicity, 0.34f);
            setParam(unisonDetune, 0.32f);
            setParam(stretchTuning, 0.68f);
            setParam(sympathetic, 0.60f);
            setParam(bodyResonance, 0.64f);
            setParam(lidPosition, 0.92f);
            setParam(stereoWidth, 0.75f);
            break;
        case 1: // Intimate Grand (Half Lid)
            setParam(model, 0.0f);
            setParam(hammerHardness, 0.36f);
            setParam(brightness, 0.48f);
            setParam(decay, 0.68f);
            setParam(strikePosition, 0.135f);
            setParam(inharmonicity, 0.30f);
            setParam(unisonDetune, 0.38f);
            setParam(stretchTuning, 0.62f);
            setParam(sympathetic, 0.52f);
            setParam(bodyResonance, 0.70f);
            setParam(lidPosition, 0.45f);
            setParam(stereoWidth, 0.60f);
            break;
        case 2: // Studio Upright
            setParam(model, 1.0f);
            setParam(hammerHardness, 0.58f);
            setParam(brightness, 0.56f);
            setParam(decay, 0.55f);
            setParam(strikePosition, 0.140f);
            setParam(inharmonicity, 0.48f);
            setParam(unisonDetune, 0.46f);
            setParam(stretchTuning, 0.75f);
            setParam(sympathetic, 0.40f);
            setParam(bodyResonance, 0.68f);
            setParam(lidPosition, 0.72f);
            setParam(stereoWidth, 0.52f);
            break;
        case 3: // Mellow Felt Upright
            setParam(model, 1.0f);
            setParam(hammerHardness, 0.18f);
            setParam(brightness, 0.28f);
            setParam(decay, 0.46f);
            setParam(strikePosition, 0.160f);
            setParam(inharmonicity, 0.42f);
            setParam(unisonDetune, 0.50f);
            setParam(stretchTuning, 0.65f);
            setParam(sympathetic, 0.32f);
            setParam(bodyResonance, 0.74f);
            setParam(lidPosition, 0.25f);
            setParam(stereoWidth, 0.48f);
            break;
        case 4: // Prepared: Cage Bolts & Mutes
            setParam(model, 0.0f);
            setParam(hammerHardness, 0.62f);
            setParam(brightness, 0.70f);
            setParam(decay, 0.75f);
            setParam(strikePosition, 0.125f);
            setParam(inharmonicity, 0.42f);
            setParam(unisonDetune, 0.42f);
            setParam(stretchTuning, 0.65f);
            setParam(sympathetic, 0.65f);
            setParam(bodyResonance, 0.66f);
            setParam(lidPosition, 0.90f);
            setParam(stereoWidth, 0.78f);
            // Bass/low-mid: Metallic Bolts with rattle
            for (int n = 36; n <= 55; ++n) {
                uiPrepSlots_[static_cast<size_t>(n - 21)] = {
                    bokontep::PrepType::Bolt, 0.23f + 0.008f * static_cast<float>(n - 36), 0.72f, 0.40f
                };
            }
            // Mid register: Felt/Rubber Mutes (percussive woody thud)
            for (int n = 56; n <= 67; ++n) {
                uiPrepSlots_[static_cast<size_t>(n - 21)] = {
                    bokontep::PrepType::FeltMute, 0.22f, 0.78f, 0.0f
                };
            }
            // Upper register: Crisp Tacks
            for (int n = 68; n <= 88; ++n) {
                uiPrepSlots_[static_cast<size_t>(n - 21)] = {
                    bokontep::PrepType::Tack, 0.15f, 0.80f, 0.18f
                };
            }
            break;
        case 5: // Prepared: Tack Upright
            setParam(model, 1.0f);
            setParam(hammerHardness, 0.72f);
            setParam(brightness, 0.76f);
            setParam(decay, 0.58f);
            setParam(strikePosition, 0.130f);
            setParam(inharmonicity, 0.52f);
            setParam(unisonDetune, 0.62f);
            setParam(stretchTuning, 0.78f);
            setParam(sympathetic, 0.45f);
            setParam(bodyResonance, 0.70f);
            setParam(lidPosition, 0.85f);
            setParam(stereoWidth, 0.58f);
            for (int n = 21; n <= 108; ++n) {
                uiPrepSlots_[static_cast<size_t>(n - 21)] = {
                    bokontep::PrepType::Tack, 0.14f, 0.75f, 0.12f
                };
            }
            break;
    }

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
