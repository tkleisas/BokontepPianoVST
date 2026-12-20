#pragma once

#include "LookAndFeel.h"
#include "PhysicsVisualizerStrip.h"
#include "PreparedPianoPanel.h"
#include "SurrealPanel.h"
#include "plugin/PluginProcessor.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

class BokontepPianoEditor : public juce::AudioProcessorEditor,
                            private juce::Timer,
                            private juce::KeyListener {
public:
    explicit BokontepPianoEditor(BokontepPianoAudioProcessor& processor);
    ~BokontepPianoEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

    // Public helpers for automated UI screenshot generation
    void setActiveTab(int tabIndex);
    void stepVisualizersForSnapshot() { timerCallback(); }

private:
    bool keyPressed(const juce::KeyPress& key, juce::Component* originatingComponent) override;
    void setBaseOctave(int newOctave);
    void timerCallback() override;

    struct KnobControl {
        juce::Slider slider;
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    void addKnob(std::vector<std::unique_ptr<KnobControl>>& group,
                 const juce::String& paramId,
                 const juce::String& title);

    BokontepPianoAudioProcessor& processor_;
    bokontep::ui::BokontepLookAndFeel lookAndFeel_;

    juce::ComboBox presetBox_;
    juce::ComboBox modelBox_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> modelAttachment_;

    // Live 3-panel physics visualizer strip
    bokontep::ui::PhysicsVisualizerStrip physicsStrip_;

    // Tab switcher: 0 = Voicing & Resonance, 1 = Prepared Piano, 2 = Surreal & Extended
    juce::TextButton tabVoicingBtn_{"Voicing & Resonance"};
    juce::TextButton tabPreparedBtn_{"Prepared Piano (Per-Key)"};
    juce::TextButton tabSurrealBtn_{"Surreal & Extended"};
    int activeTab_ = 0;

    std::vector<std::unique_ptr<KnobControl>> stringKnobs_;
    std::vector<std::unique_ptr<KnobControl>> resonanceKnobs_;
    bokontep::ui::PreparedPianoPanel preparedPanel_;
    bokontep::ui::SurrealPanel surrealPanel_;

    juce::TextButton unaCordaBtn_{"Una Corda (CC67)"};
    juce::TextButton sostenutoBtn_{"Sostenuto (CC66)"};
    juce::TextButton sustainBtn_{"Sustain (CC64)"};

    juce::TextButton octDownBtn_{"Oct - (Z)"};
    juce::Label octLabel_;
    juce::TextButton octUpBtn_{"Oct + (X)"};
    int currentOctave_ = 4;

    juce::MidiKeyboardComponent keyboard_;

    juce::Rectangle<int> leftCardBounds_;
    juce::Rectangle<int> rightCardBounds_;

    uint64_t lastSeenPrepVersion_ = 0;
    float meterL_ = 0.0f;
    float meterR_ = 0.0f;
    float sustainVal_ = 0.0f;
    bool sostenutoVal_ = false;
    float unaCordaVal_ = 0.0f;
    int activeVoices_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BokontepPianoEditor)
};
