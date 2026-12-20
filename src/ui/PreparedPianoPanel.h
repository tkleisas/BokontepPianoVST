#pragma once

#include "LookAndFeel.h"
#include "plugin/ParameterIDs.h"
#include "plugin/PluginProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <functional>

namespace bokontep::ui {

inline juce::Colour prepColour(bokontep::PrepType type) {
    switch (type) {
        case bokontep::PrepType::FeltMute: return juce::Colour::fromRGB(64, 188, 198);  // Teal
        case bokontep::PrepType::Bolt:     return juce::Colour::fromRGB(232, 152, 62);  // Copper/Amber
        case bokontep::PrepType::Tack:     return juce::Colour::fromRGB(224, 86, 108);  // Crimson
        case bokontep::PrepType::None:
        default:                           return Colors::trackBg;
    }
}

inline juce::String midiNoteName(int midiNote) {
    static const char* names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int n = std::clamp(midiNote, 0, 127);
    const int oct = (n / 12) - 1;
    return juce::String(names[n % 12]) + juce::String(oct);
}

// Interactive 88-key strip (A0..C8): click or drag to select a key or key range.
class PrepRangeStrip : public juce::Component {
public:
    explicit PrepRangeStrip(BokontepPianoAudioProcessor& proc) : processor_(proc) {}

    std::function<void(int, int)> onSelectionChanged;

    int getLowNote() const { return std::min(anchorNote_, endNote_); }
    int getHighNote() const { return std::max(anchorNote_, endNote_); }

    void setSelection(int lowNote, int highNote) {
        anchorNote_ = std::clamp(lowNote, 21, 108);
        endNote_ = std::clamp(highNote, 21, 108);
        repaint();
        if (onSelectionChanged) {
            onSelectionChanged(getLowNote(), getHighNote());
        }
    }

    void paint(juce::Graphics& g) override {
        const auto bounds = getLocalBounds().toFloat();
        g.setColour(Colors::bgDark);
        g.fillRoundedRectangle(bounds, 6.0f);

        const float keyW = bounds.getWidth() / 88.0f;
        const float keyH = bounds.getHeight() - 16.0f;
        const int selLo = getLowNote();
        const int selHi = getHighNote();

        for (int i = 0; i < 88; ++i) {
            const int note = 21 + i;
            const int pc = note % 12;
            const bool isBlack = (pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10);
            const auto slot = processor_.getKeyPrepSlot(note);

            const float x = bounds.getX() + i * keyW;
            const auto keyRect = juce::Rectangle<float>(x, bounds.getY() + 2.0f,
                                                        std::max(1.5f, keyW - 0.8f), keyH);

            if (slot.type != bokontep::PrepType::None) {
                g.setColour(prepColour(slot.type).withAlpha(isBlack ? 0.78f : 0.95f));
            } else {
                g.setColour(isBlack ? juce::Colour::fromRGB(28, 31, 40)
                                    : juce::Colour::fromRGB(58, 64, 78));
            }
            g.fillRect(keyRect);

            // Octave C labels along bottom
            if (pc == 0) {
                g.setColour(Colors::textMuted);
                g.setFont(juce::FontOptions(9.5f));
                g.drawText("C" + juce::String((note / 12) - 1),
                           juce::Rectangle<float>(x - 6.0f, bounds.getBottom() - 14.0f, 22.0f, 13.0f),
                           juce::Justification::centredLeft);
            }
        }

        // Gold selection highlight frame
        const float selX = bounds.getX() + static_cast<float>(selLo - 21) * keyW;
        const float selW = static_cast<float>(selHi - selLo + 1) * keyW;
        const auto selRect = juce::Rectangle<float>(selX, bounds.getY() + 1.0f, selW, keyH + 2.0f);
        g.setColour(Colors::accent.withAlpha(0.18f));
        g.fillRect(selRect);
        g.setColour(Colors::accent);
        g.drawRect(selRect, 1.8f);
    }

    void mouseDown(const juce::MouseEvent& e) override {
        const int note = xToMidiNote(e.x);
        anchorNote_ = note;
        endNote_ = note;
        repaint();
        if (onSelectionChanged) {
            onSelectionChanged(getLowNote(), getHighNote());
        }
    }

    void mouseDrag(const juce::MouseEvent& e) override {
        const int note = xToMidiNote(e.x);
        if (note != endNote_) {
            endNote_ = note;
            repaint();
            if (onSelectionChanged) {
                onSelectionChanged(getLowNote(), getHighNote());
            }
        }
    }

private:
    int xToMidiNote(int x) const {
        const float norm = std::clamp(static_cast<float>(x) / std::max(1.0f, static_cast<float>(getWidth())),
                                      0.0f, 0.9999f);
        return std::clamp(21 + static_cast<int>(norm * 88.0f), 21, 108);
    }

    BokontepPianoAudioProcessor& processor_;
    int anchorNote_ = 48; // C3
    int endNote_ = 60;    // C4
};

// Vector string visualizer showing Nut, Hammer Strike Point, Preparation Object, and Bridge.
class StringPrepVisualizer : public juce::Component {
public:
    void setState(const bokontep::KeyPrepSlot& slot, float strikePos) {
        slot_ = slot;
        strikePos_ = std::clamp(strikePos, 0.05f, 0.45f);
        repaint();
    }

    void paint(juce::Graphics& g) override {
        const auto r = getLocalBounds().toFloat().reduced(4.0f);
        g.setColour(Colors::bgDark);
        g.fillRoundedRectangle(r, 8.0f);
        g.setColour(Colors::panelBorder);
        g.drawRoundedRectangle(r, 8.0f, 1.0f);

        const float yMid = r.getCentreY() + 2.0f;
        const float xNut = r.getX() + 28.0f;
        const float xBridge = r.getRight() - 28.0f;
        const float strLen = std::max(10.0f, xBridge - xNut);

        // Labels
        g.setColour(Colors::textMuted);
        g.setFont(juce::FontOptions(10.5f));
        g.drawText("NUT", juce::Rectangle<float>(r.getX() + 4.0f, yMid + 14.0f, 44.0f, 14.0f),
                   juce::Justification::centredLeft);
        g.drawText("BRIDGE", juce::Rectangle<float>(r.getRight() - 52.0f, yMid + 14.0f, 48.0f, 14.0f),
                   juce::Justification::centredRight);

        // Nut & Bridge posts
        g.setColour(Colors::textMuted);
        g.fillRoundedRectangle(xNut - 3.0f, yMid - 14.0f, 6.0f, 28.0f, 2.0f);
        g.fillRoundedRectangle(xBridge - 3.0f, yMid - 14.0f, 6.0f, 28.0f, 2.0f);

        // Piano string wire (triple unison lines)
        g.setColour(juce::Colour::fromRGB(185, 195, 212));
        g.drawLine(xNut, yMid - 2.0f, xBridge, yMid - 2.0f, 1.0f);
        g.drawLine(xNut, yMid,        xBridge, yMid,        1.5f);
        g.drawLine(xNut, yMid + 2.0f, xBridge, yMid + 2.0f, 1.0f);

        // Hammer strike marker
        const float xHammer = xNut + strikePos_ * strLen;
        g.setColour(Colors::accent.withAlpha(0.85f));
        juce::Path hammer;
        hammer.addTriangle(xHammer, yMid + 5.0f, xHammer - 6.0f, yMid + 18.0f, xHammer + 6.0f, yMid + 18.0f);
        g.fillPath(hammer);
        g.setFont(juce::FontOptions(9.5f));
        g.drawText("HAMMER", juce::Rectangle<float>(xHammer - 26.0f, yMid + 20.0f, 52.0f, 12.0f),
                   juce::Justification::centred);

        // Preparation object at `slot_.position`
        if (slot_.type != bokontep::PrepType::None) {
            const float xPrep = (slot_.type == bokontep::PrepType::Tack)
                                    ? xHammer
                                    : (xNut + std::clamp(slot_.position, 0.08f, 0.48f) * strLen);
            const auto col = prepColour(slot_.type);

            // Rattle halo
            if (slot_.rattle > 0.02f) {
                g.setColour(col.withAlpha(0.22f * slot_.rattle));
                const float rad = 14.0f + 12.0f * slot_.rattle;
                g.fillEllipse(xPrep - rad, yMid - rad, rad * 2.0f, rad * 2.0f);
            }

            g.setColour(col);
            if (slot_.type == bokontep::PrepType::FeltMute) {
                const float w = 12.0f + 14.0f * slot_.intensity;
                g.fillRoundedRectangle(xPrep - w * 0.5f, yMid - 12.0f, w, 24.0f, 4.0f);
                g.setColour(Colors::textPrimary);
                g.drawText("FELT MUTE", juce::Rectangle<float>(xPrep - 38.0f, r.getY() + 6.0f, 76.0f, 14.0f),
                           juce::Justification::centred);
            } else if (slot_.type == bokontep::PrepType::Bolt) {
                // Threaded screw/bolt icon
                g.fillRoundedRectangle(xPrep - 4.0f, yMid - 15.0f, 8.0f, 30.0f, 2.0f);
                g.fillRoundedRectangle(xPrep - 9.0f, yMid - 19.0f, 18.0f, 6.0f, 2.0f);
                g.setColour(Colors::textPrimary);
                g.drawText("BOLT / SCREW", juce::Rectangle<float>(xPrep - 44.0f, r.getY() + 6.0f, 88.0f, 14.0f),
                           juce::Justification::centred);
            } else if (slot_.type == bokontep::PrepType::Tack) {
                // Metallic tack tip on hammer
                g.fillEllipse(xPrep - 5.0f, yMid + 1.0f, 10.0f, 10.0f);
                g.setColour(Colors::textPrimary);
                g.drawText("HAMMER TACK", juce::Rectangle<float>(xPrep - 44.0f, r.getY() + 6.0f, 88.0f, 14.0f),
                           juce::Justification::centred);
            }
        } else {
            g.setColour(Colors::textMuted);
            g.setFont(juce::FontOptions(11.0f));
            g.drawText("Unprepared String (select a type below to prepare selected keys)",
                       r.withTrimmedTop(6.0f).removeFromTop(18.0f), juce::Justification::centred);
        }
    }

private:
    bokontep::KeyPrepSlot slot_{};
    float strikePos_ = 0.125f;
};

// Complete Prepared Piano Tab Panel
class PreparedPianoPanel : public juce::Component {
public:
    explicit PreparedPianoPanel(BokontepPianoAudioProcessor& proc)
        : processor_(proc), strip_(proc) {
        strip_.onSelectionChanged = [this](int lo, int hi) {
            refreshFromSelection(lo, hi);
        };
        addAndMakeVisible(strip_);

        selLabel_.setFont(juce::FontOptions(12.0f, juce::Font::bold));
        selLabel_.setColour(juce::Label::textColourId, Colors::accent);
        addAndMakeVisible(selLabel_);

        auto styleActionBtn = [this](juce::TextButton& b, std::function<void()> cb) {
            b.setColour(juce::TextButton::buttonColourId, Colors::bgDark);
            b.setColour(juce::TextButton::textColourOffId, Colors::textPrimary);
            b.onClick = std::move(cb);
            addAndMakeVisible(b);
        };
        styleActionBtn(selectAllBtn_, [this]() { strip_.setSelection(21, 108); });
        styleActionBtn(clearSelBtn_, [this]() {
            processor_.setPrepRange(strip_.getLowNote(), strip_.getHighNote(), bokontep::KeyPrepSlot{});
            refreshFromSelection(strip_.getLowNote(), strip_.getHighNote());
        });
        styleActionBtn(clearAllBtn_, [this]() {
            processor_.clearAllPreparations();
            refreshFromSelection(strip_.getLowNote(), strip_.getHighNote());
        });

        auto setupTypeBtn = [this](juce::TextButton& b, bokontep::PrepType t) {
            b.setRadioGroupId(404);
            b.setClickingTogglesState(true);
            b.setColour(juce::TextButton::buttonColourId, Colors::bgDark);
            b.setColour(juce::TextButton::buttonOnColourId,
                        t == bokontep::PrepType::None ? Colors::panelBorder : prepColour(t).withAlpha(0.45f));
            b.setColour(juce::TextButton::textColourOffId, Colors::textMuted);
            b.setColour(juce::TextButton::textColourOnId, Colors::textPrimary);
            b.onClick = [this, t]() {
                currentSlot_.type = t;
                applyCurrentToSelection();
            };
            addAndMakeVisible(b);
        };
        setupTypeBtn(typeNoneBtn_, bokontep::PrepType::None);
        setupTypeBtn(typeFeltBtn_, bokontep::PrepType::FeltMute);
        setupTypeBtn(typeBoltBtn_, bokontep::PrepType::Bolt);
        setupTypeBtn(typeTackBtn_, bokontep::PrepType::Tack);

        auto setupKnob = [this](juce::Slider& s, juce::Label& l, const juce::String& name,
                                double minV, double maxV, double defV) {
            s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            s.setRange(minV, maxV, 0.005);
            s.setValue(defV, juce::dontSendNotification);
            s.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 56, 16);
            s.setColour(juce::Slider::textBoxTextColourId, Colors::textMuted);
            s.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            s.onValueChange = [this]() {
                currentSlot_.position = static_cast<float>(posSlider_.getValue());
                currentSlot_.intensity = static_cast<float>(intSlider_.getValue());
                currentSlot_.rattle = static_cast<float>(rattleSlider_.getValue());
                applyCurrentToSelection();
            };
            addAndMakeVisible(s);

            l.setText(name, juce::dontSendNotification);
            l.setJustificationType(juce::Justification::centred);
            l.setFont(juce::FontOptions(11.5f, juce::Font::bold));
            addAndMakeVisible(l);
        };

        setupKnob(posSlider_, posLabel_, "Position", 0.08, 0.48, 0.25);
        setupKnob(intSlider_, intLabel_, "Intensity", 0.0, 1.0, 0.70);
        setupKnob(rattleSlider_, rattleLabel_, "Rattle", 0.0, 1.0, 0.25);

        addAndMakeVisible(visualizer_);

        refreshFromSelection(strip_.getLowNote(), strip_.getHighNote());
    }

    void syncFromProcessor() {
        refreshFromSelection(strip_.getLowNote(), strip_.getHighNote());
    }

    void paint(juce::Graphics& g) override {
        const auto bounds = getLocalBounds().toFloat();
        g.setColour(Colors::panelBg);
        g.fillRoundedRectangle(bounds, 10.0f);
        g.setColour(Colors::panelBorder);
        g.drawRoundedRectangle(bounds, 10.0f, 1.0f);
    }

    void resized() override {
        auto area = getLocalBounds().reduced(14, 10);

        // Top info & quick actions row
        auto topRow = area.removeFromTop(26);
        selLabel_.setBounds(topRow.removeFromLeft(360));
        clearAllBtn_.setBounds(topRow.removeFromRight(84));
        topRow.removeFromRight(6);
        clearSelBtn_.setBounds(topRow.removeFromRight(92));
        topRow.removeFromRight(6);
        selectAllBtn_.setBounds(topRow.removeFromRight(76));

        area.removeFromTop(6);
        // 88-key interactive strip
        strip_.setBounds(area.removeFromTop(58));

        area.removeFromTop(10);
        // Bottom split: Left controls | Right string visualizer
        auto leftControls = area.removeFromLeft(static_cast<int>(area.getWidth() * 0.54f));
        area.removeFromLeft(12);
        visualizer_.setBounds(area);

        // Type buttons row
        auto typeRow = leftControls.removeFromTop(28);
        const int tGap = 6;
        const int tW = (typeRow.getWidth() - tGap * 3) / 4;
        typeNoneBtn_.setBounds(typeRow.removeFromLeft(tW));
        typeRow.removeFromLeft(tGap);
        typeFeltBtn_.setBounds(typeRow.removeFromLeft(tW));
        typeRow.removeFromLeft(tGap);
        typeBoltBtn_.setBounds(typeRow.removeFromLeft(tW));
        typeRow.removeFromLeft(tGap);
        typeTackBtn_.setBounds(typeRow);

        leftControls.removeFromTop(6);
        // 3 rotary knobs
        const int kW = leftControls.getWidth() / 3;
        auto layoutOne = [&](juce::Slider& s, juce::Label& l, int idx) {
            auto c = leftControls.withX(leftControls.getX() + idx * kW).withWidth(kW);
            l.setBounds(c.removeFromTop(16));
            s.setBounds(c);
        };
        layoutOne(posSlider_, posLabel_, 0);
        layoutOne(intSlider_, intLabel_, 1);
        layoutOne(rattleSlider_, rattleLabel_, 2);
    }

private:
    void refreshFromSelection(int lo, int hi) {
        const int count = hi - lo + 1;
        juce::String txt = "Selected: " + midiNoteName(lo);
        if (count > 1) {
            txt += " - " + midiNoteName(hi) + " (" + juce::String(count) + " keys)";
        } else {
            txt += " (1 key)";
        }
        selLabel_.setText(txt, juce::dontSendNotification);

        currentSlot_ = processor_.getKeyPrepSlot(lo);
        typeNoneBtn_.setToggleState(currentSlot_.type == bokontep::PrepType::None, juce::dontSendNotification);
        typeFeltBtn_.setToggleState(currentSlot_.type == bokontep::PrepType::FeltMute, juce::dontSendNotification);
        typeBoltBtn_.setToggleState(currentSlot_.type == bokontep::PrepType::Bolt, juce::dontSendNotification);
        typeTackBtn_.setToggleState(currentSlot_.type == bokontep::PrepType::Tack, juce::dontSendNotification);

        posSlider_.setValue(currentSlot_.position, juce::dontSendNotification);
        intSlider_.setValue(currentSlot_.intensity, juce::dontSendNotification);
        rattleSlider_.setValue(currentSlot_.rattle, juce::dontSendNotification);

        const float strike = processor_.getAPVTS().getRawParameterValue(bokontep::ParamIDs::strikePosition)->load();
        visualizer_.setState(currentSlot_, strike);
        strip_.repaint();
    }

    void applyCurrentToSelection() {
        processor_.setPrepRange(strip_.getLowNote(), strip_.getHighNote(), currentSlot_);
        const float strike = processor_.getAPVTS().getRawParameterValue(bokontep::ParamIDs::strikePosition)->load();
        visualizer_.setState(currentSlot_, strike);
        strip_.repaint();
    }

    BokontepPianoAudioProcessor& processor_;
    PrepRangeStrip strip_;
    StringPrepVisualizer visualizer_;
    bokontep::KeyPrepSlot currentSlot_{};

    juce::Label selLabel_;
    juce::TextButton selectAllBtn_{"All 88"};
    juce::TextButton clearSelBtn_{"Clear Sel"};
    juce::TextButton clearAllBtn_{"Clear All"};

    juce::TextButton typeNoneBtn_{"None"};
    juce::TextButton typeFeltBtn_{"Felt / Mute"};
    juce::TextButton typeBoltBtn_{"Bolt / Screw"};
    juce::TextButton typeTackBtn_{"Tack"};

    juce::Slider posSlider_, intSlider_, rattleSlider_;
    juce::Label posLabel_, intLabel_, rattleLabel_;
};

} // namespace bokontep::ui
