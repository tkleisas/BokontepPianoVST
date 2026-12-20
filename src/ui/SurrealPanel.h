#pragma once

#include "LookAndFeel.h"
#include "plugin/ParameterIDs.h"
#include "plugin/PluginProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

namespace bokontep::ui {

// 3rd Tab: Surreal & Extended Physical Modeling Controls
// Left Card: Exciter (Hammer/Plucked/Bowed/E-Bow), Board Material, Piano Scale, Inharmonicity Warp
// Right Card: Tunable Sympathetic Resonator (Mode, Root, Transpose, Drone Sustain)
class SurrealPanel : public juce::Component {
public:
    explicit SurrealPanel(BokontepPianoAudioProcessor& proc) : processor_(proc) {
        using namespace bokontep::ParamIDs;
        auto& apvts = processor_.getAPVTS();

        auto setupBox = [this, &apvts](juce::ComboBox& box, juce::Label& lbl,
                                       const juce::String& title, const juce::StringArray& items,
                                       const char* paramId,
                                       std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>& att) {
            for (int i = 0; i < items.size(); ++i) {
                box.addItem(items[i], i + 1);
            }
            addAndMakeVisible(box);
            att = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(apvts, paramId, box);

            lbl.setText(title, juce::dontSendNotification);
            lbl.setFont(juce::FontOptions(11.5f, juce::Font::bold));
            lbl.setColour(juce::Label::textColourId, Colors::textMuted);
            addAndMakeVisible(lbl);
        };

        setupBox(exciterBox_, exciterLabel_, "Exciter",
                 {"Hammer", "Plucked", "Bowed", "E-Bow"}, exciterMode, exciterAtt_);
        setupBox(materialBox_, materialLabel_, "Soundboard Material",
                 {"Spruce Wood", "Metallic Plate", "Glass Crystal"}, boardMaterial, materialAtt_);

        setupBox(sympModeBox_, sympModeLabel_, "Sympathetic Tuning",
                 {"Natural 88-Key", "Transpose", "Open Fifths",
                  "Major Pentatonic", "Minor Pentatonic", "Sitar / Taraf"},
                 sympMode, sympModeAtt_);
        setupBox(sympRootBox_, sympRootLabel_, "Scale Root",
                 {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"},
                 sympRoot, sympRootAtt_);

        auto setupKnob = [this, &apvts](juce::Slider& s, juce::Label& l,
                                        const juce::String& title, const char* paramId,
                                        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>& att,
                                        const juce::String& suffix = {}) {
            s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            s.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 68, 17);
            s.setTextValueSuffix(suffix);
            s.setColour(juce::Slider::textBoxTextColourId, Colors::textMuted);
            s.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            addAndMakeVisible(s);

            l.setText(title, juce::dontSendNotification);
            l.setJustificationType(juce::Justification::centred);
            l.setFont(juce::FontOptions(12.0f, juce::Font::bold));
            addAndMakeVisible(l);

            att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(apvts, paramId, s);
        };

        setupKnob(scaleSlider_, scaleLabel_, "Piano Scale", pianoScale, scaleAtt_, "x");
        setupKnob(warpSlider_, warpLabel_, "Inharm. Warp", inharmonicityWarp, warpAtt_);
        setupKnob(transpSlider_, transpLabel_, "Harp Transpose", sympTranspose, transpAtt_, " st");
        setupKnob(droneSlider_, droneLabel_, "Drone Sustain", sympDrone, droneAtt_);
    }

    void paint(juce::Graphics& g) override {
        auto drawCard = [&](const juce::Rectangle<int>& b, const juce::String& heading) {
            g.setColour(Colors::panelBg);
            g.fillRoundedRectangle(b.toFloat(), 10.0f);
            g.setColour(Colors::panelBorder);
            g.drawRoundedRectangle(b.toFloat(), 10.0f, 1.0f);

            g.setColour(Colors::accent);
            g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
            g.drawText(heading, b.withTrimmedLeft(14).withTrimmedTop(8).removeFromTop(18),
                       juce::Justification::centredLeft);
        };

        drawCard(leftCard_, "EXCITATION & IMPOSSIBLE PHYSICS");
        drawCard(rightCard_, "TUNABLE SYMPATHETIC RESONATOR");
    }

    void resized() override {
        auto area = getLocalBounds();
        const int gap = 14;
        const int halfW = (area.getWidth() - gap) / 2;
        leftCard_ = area.removeFromLeft(halfW);
        area.removeFromLeft(gap);
        rightCard_ = area;

        auto layoutCard = [](const juce::Rectangle<int>& card,
                             juce::Label& l1, juce::ComboBox& b1,
                             juce::Label& l2, juce::ComboBox& b2,
                             juce::Label& kl1, juce::Slider& k1,
                             juce::Label& kl2, juce::Slider& k2) {
            auto inner = card.withTrimmedTop(30).reduced(14, 8);
            auto topRow = inner.removeFromTop(52);
            const int half = (topRow.getWidth() - 12) / 2;
            auto col1 = topRow.removeFromLeft(half);
            topRow.removeFromLeft(12);
            auto col2 = topRow;

            l1.setBounds(col1.removeFromTop(18));
            b1.setBounds(col1.removeFromTop(28));
            l2.setBounds(col2.removeFromTop(18));
            b2.setBounds(col2.removeFromTop(28));

            inner.removeFromTop(10);
            const int kHalf = inner.getWidth() / 2;
            auto kc1 = inner.removeFromLeft(kHalf).reduced(6, 0);
            auto kc2 = inner.reduced(6, 0);

            kl1.setBounds(kc1.removeFromTop(18));
            k1.setBounds(kc1);
            kl2.setBounds(kc2.removeFromTop(18));
            k2.setBounds(kc2);
        };

        layoutCard(leftCard_, exciterLabel_, exciterBox_, materialLabel_, materialBox_,
                   scaleLabel_, scaleSlider_, warpLabel_, warpSlider_);
        layoutCard(rightCard_, sympModeLabel_, sympModeBox_, sympRootLabel_, sympRootBox_,
                   transpLabel_, transpSlider_, droneLabel_, droneSlider_);
    }

private:
    BokontepPianoAudioProcessor& processor_;
    juce::Rectangle<int> leftCard_;
    juce::Rectangle<int> rightCard_;

    juce::ComboBox exciterBox_, materialBox_, sympModeBox_, sympRootBox_;
    juce::Label exciterLabel_, materialLabel_, sympModeLabel_, sympRootLabel_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> exciterAtt_, materialAtt_, sympModeAtt_, sympRootAtt_;

    juce::Slider scaleSlider_, warpSlider_, transpSlider_, droneSlider_;
    juce::Label scaleLabel_, warpLabel_, transpLabel_, droneLabel_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> scaleAtt_, warpAtt_, transpAtt_, droneAtt_;
};

} // namespace bokontep::ui
