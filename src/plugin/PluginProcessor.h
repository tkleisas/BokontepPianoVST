#pragma once

#include "dsp/PianoEngine.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include <atomic>

class BokontepPianoAudioProcessor : public juce::AudioProcessor {
public:
    BokontepPianoAudioProcessor();
    ~BokontepPianoAudioProcessor() override = default;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 10.0; }

    int getNumPrograms() override { return 10; }
    int getCurrentProgram() override { return currentPreset_; }
    void setCurrentProgram(int index) override { applyPreset(index); }
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void applyPreset(int presetIndex);

    // Per-key / key-range Prepared Piano API (called from UI/message thread)
    void setPrepRange(int lowMidiNote, int highMidiNote, const bokontep::KeyPrepSlot& slot);
    void clearAllPreparations();
    bokontep::KeyPrepSlot getKeyPrepSlot(int midiNote) const;
    uint64_t getPrepVersion() const { return prepVersion_.load(std::memory_order_relaxed); }

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState& getAPVTS() { return apvts_; }
    juce::MidiKeyboardState& getKeyboardState() { return keyboardState_; }

    void setUiPedalOverride(int ccNumber, float value01);

    float getSustainTelemetry() const { return sustainTelemetry_.load(std::memory_order_relaxed); }
    bool getSostenutoTelemetry() const { return sostenutoTelemetry_.load(std::memory_order_relaxed); }
    float getUnaCordaTelemetry() const { return unaCordaTelemetry_.load(std::memory_order_relaxed); }
    int getActiveVoicesTelemetry() const { return activeVoicesTelemetry_.load(std::memory_order_relaxed); }
    float getPeakLeft() const { return peakL_.load(std::memory_order_relaxed); }
    float getPeakRight() const { return peakR_.load(std::memory_order_relaxed); }

    // Live physics visualizer telemetry
    uint32_t getNoteTriggerCount() const { return noteTriggerCount_.load(std::memory_order_relaxed); }
    float getLastNoteVelocity() const { return lastNoteVelocity_.load(std::memory_order_relaxed); }
    int getLastNoteMidi() const { return lastNoteMidi_.load(std::memory_order_relaxed); }
    float getSympBandEnergy(int bandIndex) const {
        if (bandIndex < 0 || bandIndex >= bokontep::SympatheticHarp::kVisBands) return 0.0f;
        return sympBands_[static_cast<size_t>(bandIndex)].load(std::memory_order_relaxed);
    }

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

private:
    void syncGlobalParamsFromAPVTS();
    void publishPrepSlotsLockFree();

    juce::AudioProcessorValueTreeState apvts_;
    juce::MidiKeyboardState keyboardState_;
    bokontep::PianoEngine engine_;
    int currentPreset_ = 0;

    // Lock-free double-buffered 88-key preparation slots (MIDI 21..108)
    std::array<bokontep::KeyPrepSlot, 88> uiPrepSlots_{};
    std::array<std::array<bokontep::KeyPrepSlot, 88>, 2> prepBuffers_{};
    std::atomic<int> activePrepBuf_{0};
    std::atomic<uint64_t> prepVersion_{0};
    uint64_t lastAudioPrepVersion_{0};

    std::atomic<float> uiSustain_{-1.0f};
    std::atomic<float> uiSostenuto_{-1.0f};
    std::atomic<float> uiUnaCorda_{-1.0f};

    std::atomic<float> sustainTelemetry_{0.0f};
    std::atomic<bool> sostenutoTelemetry_{false};
    std::atomic<float> unaCordaTelemetry_{0.0f};
    std::atomic<int> activeVoicesTelemetry_{0};
    std::atomic<float> peakL_{0.0f};
    std::atomic<float> peakR_{0.0f};
    std::atomic<uint32_t> noteTriggerCount_{0};
    std::atomic<float> lastNoteVelocity_{0.7f};
    std::atomic<int> lastNoteMidi_{60};
    std::array<std::atomic<float>, bokontep::SympatheticHarp::kVisBands> sympBands_{};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BokontepPianoAudioProcessor)
};
