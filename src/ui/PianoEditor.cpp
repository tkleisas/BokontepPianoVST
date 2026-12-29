#include "PianoEditor.h"
#include "plugin/ParameterIDs.h"

#include <algorithm>

BokontepPianoEditor::BokontepPianoEditor(BokontepPianoAudioProcessor& processor)
    : AudioProcessorEditor(&processor),
      processor_(processor),
      physicsStrip_(processor),
      preparedPanel_(processor),
      surrealPanel_(processor),
      keyboard_(processor.getKeyboardState(), juce::MidiKeyboardComponent::horizontalKeyboard) {
    setLookAndFeel(&lookAndFeel_);
    setSize(1000, 610);

    // Preset selector
    for (int i = 0; i < processor_.getNumPrograms(); ++i) {
        presetBox_.addItem(processor_.getProgramName(i), i + 1);
    }
    presetBox_.setSelectedId(processor_.getCurrentProgram() + 1, juce::dontSendNotification);
    presetBox_.onChange = [this]() {
        const int idx = presetBox_.getSelectedId() - 1;
        if (idx >= 0) {
            processor_.applyPreset(idx);
            preparedPanel_.syncFromProcessor();
            if (idx == 4 || idx == 5) {
                setActiveTab(1); // Prepared Piano tab
            } else if (idx >= 6) {
                setActiveTab(2); // Surreal & Extended tab
            }
        }
    };
    addAndMakeVisible(presetBox_);

    // Model selector
    modelBox_.addItem("Grand Piano", 1);
    modelBox_.addItem("Upright Piano", 2);
    addAndMakeVisible(modelBox_);
    modelAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        processor_.getAPVTS(), bokontep::ParamIDs::model, modelBox_);

    addAndMakeVisible(physicsStrip_);

    // Tab buttons
    auto setupTabBtn = [this](juce::TextButton& btn, int tabIdx) {
        btn.setRadioGroupId(101);
        btn.setClickingTogglesState(true);
        btn.setColour(juce::TextButton::buttonColourId, bokontep::ui::Colors::panelBg);
        btn.setColour(juce::TextButton::buttonOnColourId, bokontep::ui::Colors::accentDim);
        btn.setColour(juce::TextButton::textColourOffId, bokontep::ui::Colors::textMuted);
        btn.setColour(juce::TextButton::textColourOnId, bokontep::ui::Colors::textPrimary);
        btn.onClick = [this, tabIdx]() { setActiveTab(tabIdx); };
        addAndMakeVisible(btn);
    };
    setupTabBtn(tabVoicingBtn_, 0);
    setupTabBtn(tabPreparedBtn_, 1);
    setupTabBtn(tabSurrealBtn_, 2);

    // Group 1: Strings & Hammer (7 knobs)
    addKnob(stringKnobs_, bokontep::ParamIDs::hammerHardness, "Hammer");
    addKnob(stringKnobs_, bokontep::ParamIDs::brightness, "Brightness");
    addKnob(stringKnobs_, bokontep::ParamIDs::decay, "Decay");
    addKnob(stringKnobs_, bokontep::ParamIDs::strikePosition, "Strike Pos");
    addKnob(stringKnobs_, bokontep::ParamIDs::inharmonicity, "Stiffness");
    addKnob(stringKnobs_, bokontep::ParamIDs::unisonDetune, "Unison");
    addKnob(stringKnobs_, bokontep::ParamIDs::stretchTuning, "Stretch");

    // Group 2: Resonance & Enclosure (5 knobs)
    addKnob(resonanceKnobs_, bokontep::ParamIDs::sympathetic, "Sympathetic");
    addKnob(resonanceKnobs_, bokontep::ParamIDs::bodyResonance, "Soundboard");
    addKnob(resonanceKnobs_, bokontep::ParamIDs::lidPosition, "Lid / Panel");
    addKnob(resonanceKnobs_, bokontep::ParamIDs::stereoWidth, "Width");
    addKnob(resonanceKnobs_, bokontep::ParamIDs::masterGain, "Master");

    addAndMakeVisible(preparedPanel_);
    addAndMakeVisible(surrealPanel_);

    auto setupPedalBtn = [this](juce::TextButton& btn, int ccNum) {
        btn.setClickingTogglesState(true);
        btn.setColour(juce::TextButton::buttonColourId, bokontep::ui::Colors::panelBg);
        btn.setColour(juce::TextButton::buttonOnColourId, bokontep::ui::Colors::accentDim);
        btn.setColour(juce::TextButton::textColourOffId, bokontep::ui::Colors::textMuted);
        btn.setColour(juce::TextButton::textColourOnId, bokontep::ui::Colors::textPrimary);
        btn.onClick = [this, &btn, ccNum]() {
            processor_.setUiPedalOverride(ccNum, btn.getToggleState() ? 1.0f : 0.0f);
        };
        addAndMakeVisible(btn);
    };
    setupPedalBtn(unaCordaBtn_, 67);
    setupPedalBtn(sostenutoBtn_, 66);
    setupPedalBtn(sustainBtn_, 64);

    auto setupOctBtn = [this](juce::TextButton& btn, int delta) {
        btn.setColour(juce::TextButton::buttonColourId, bokontep::ui::Colors::panelBg);
        btn.setColour(juce::TextButton::textColourOffId, bokontep::ui::Colors::textPrimary);
        btn.onClick = [this, delta]() { setBaseOctave(currentOctave_ + delta); };
        addAndMakeVisible(btn);
    };
    setupOctBtn(octDownBtn_, -1);
    setupOctBtn(octUpBtn_, +1);

    octLabel_.setJustificationType(juce::Justification::centred);
    octLabel_.setFont(juce::FontOptions(12.5f, juce::Font::bold));
    octLabel_.setColour(juce::Label::textColourId, bokontep::ui::Colors::accent);
    addAndMakeVisible(octLabel_);

    keyboard_.setAvailableRange(21, 108);
    keyboard_.setKeyWidth(17.5f);
    keyboard_.addKeyListener(this);
    addAndMakeVisible(keyboard_);

    setWantsKeyboardFocus(true);
    setBaseOctave(4);
    setActiveTab(0);

    startTimerHz(30);
}

BokontepPianoEditor::~BokontepPianoEditor() {
    stopTimer();
    keyboard_.removeKeyListener(this);
    setLookAndFeel(nullptr);
}

void BokontepPianoEditor::setActiveTab(int tabIndex) {
    activeTab_ = std::clamp(tabIndex, 0, 2);
    const bool showVoicing  = (activeTab_ == 0);
    const bool showPrepared = (activeTab_ == 1);
    const bool showSurreal  = (activeTab_ == 2);

    tabVoicingBtn_.setToggleState(showVoicing, juce::dontSendNotification);
    tabPreparedBtn_.setToggleState(showPrepared, juce::dontSendNotification);
    tabSurrealBtn_.setToggleState(showSurreal, juce::dontSendNotification);

    for (auto& k : stringKnobs_) {
        k->slider.setVisible(showVoicing);
        k->label.setVisible(showVoicing);
    }
    for (auto& k : resonanceKnobs_) {
        k->slider.setVisible(showVoicing);
        k->label.setVisible(showVoicing);
    }
    preparedPanel_.setVisible(showPrepared);
    surrealPanel_.setVisible(showSurreal);

    if (showPrepared) {
        preparedPanel_.syncFromProcessor();
    }
    repaint();
}

void BokontepPianoEditor::setBaseOctave(int newOctave) {
    currentOctave_ = std::clamp(newOctave, 1, 7);
    keyboard_.setKeyPressBaseOctave(currentOctave_);
    const int baseMidi = currentOctave_ * 12;
    keyboard_.setLowestVisibleKey(std::clamp(baseMidi - 12, 21, 72));
    octLabel_.setText("C" + juce::String(currentOctave_ - 1), juce::dontSendNotification);
}

bool BokontepPianoEditor::keyPressed(const juce::KeyPress& key) {
    return keyPressed(key, this);
}

bool BokontepPianoEditor::keyPressed(const juce::KeyPress& key, juce::Component* /*originatingComponent*/) {
    const auto ch = juce::CharacterFunctions::toLowerCase(key.getTextCharacter());
    if (ch == 'z' || key.isKeyCode(juce::KeyPress::leftKey)) {
        setBaseOctave(currentOctave_ - 1);
        return true;
    }
    if (ch == 'x' || key.isKeyCode(juce::KeyPress::rightKey)) {
        setBaseOctave(currentOctave_ + 1);
        return true;
    }
    return false;
}

void BokontepPianoEditor::addKnob(std::vector<std::unique_ptr<KnobControl>>& group,
                                  const juce::String& paramId,
                                  const juce::String& title) {
    auto k = std::make_unique<KnobControl>();
    k->slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    k->slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 60, 17);
    k->slider.setColour(juce::Slider::textBoxTextColourId, bokontep::ui::Colors::textMuted);
    k->slider.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    addAndMakeVisible(k->slider);

    k->label.setText(title, juce::dontSendNotification);
    k->label.setJustificationType(juce::Justification::centred);
    k->label.setFont(juce::FontOptions(12.0f, juce::Font::bold));
    addAndMakeVisible(k->label);

    k->attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.getAPVTS(), paramId, k->slider);
    group.push_back(std::move(k));
}

void BokontepPianoEditor::timerCallback() {
    meterL_ = std::max(processor_.getPeakLeft(), meterL_ * 0.85f);
    meterR_ = std::max(processor_.getPeakRight(), meterR_ * 0.85f);
    sustainVal_ = processor_.getSustainTelemetry();
    sostenutoVal_ = processor_.getSostenutoTelemetry();
    unaCordaVal_ = processor_.getUnaCordaTelemetry();
    activeVoices_ = processor_.getActiveVoicesTelemetry();

    unaCordaBtn_.setToggleState(unaCordaVal_ >= 0.5f, juce::dontSendNotification);
    sostenutoBtn_.setToggleState(sostenutoVal_, juce::dontSendNotification);
    sustainBtn_.setToggleState(sustainVal_ >= 0.5f, juce::dontSendNotification);

    const uint64_t ver = processor_.getPrepVersion();
    if (ver != lastSeenPrepVersion_) {
        lastSeenPrepVersion_ = ver;
        if (activeTab_ == 1) {
            preparedPanel_.syncFromProcessor();
        }
    }

    const int progId = processor_.getCurrentProgram() + 1;
    if (presetBox_.getSelectedId() != progId) {
        presetBox_.setSelectedId(progId, juce::dontSendNotification);
    }

    physicsStrip_.tick();
    // Only repaint the header telemetry/meter region at 30 Hz instead of the entire 1000x610 window!
    repaint(getWidth() - 230, 0, 230, 56);
}

void BokontepPianoEditor::paint(juce::Graphics& g) {
    g.fillAll(bokontep::ui::Colors::bgDark);

    // Header bar
    auto header = getLocalBounds().removeFromTop(56);
    g.setColour(bokontep::ui::Colors::panelBg);
    g.fillRect(header);
    g.setColour(bokontep::ui::Colors::panelBorder);
    g.drawLine(0.0f, static_cast<float>(header.getBottom()),
               static_cast<float>(getWidth()), static_cast<float>(header.getBottom()), 1.0f);

    // Brand title
    g.setColour(bokontep::ui::Colors::textPrimary);
    g.setFont(juce::FontOptions(20.0f, juce::Font::bold));
    g.drawText("BOKONTEP PIANO", header.withTrimmedLeft(18).removeFromLeft(220),
               juce::Justification::centredLeft);

    g.setColour(bokontep::ui::Colors::accent);
    g.setFont(juce::FontOptions(10.5f, juce::Font::plain));
    g.drawText("MODAL PHYSICAL MODEL  |  v0.2", header.withTrimmedLeft(18).withTrimmedTop(33).removeFromLeft(220),
               juce::Justification::centredLeft);

    // Voice count & stereo meter
    auto rightArea = header.withTrimmedRight(16).removeFromRight(205);
    g.setColour(bokontep::ui::Colors::textMuted);
    g.setFont(juce::FontOptions(12.0f));
    g.drawText("Voices: " + juce::String(activeVoices_) + " / 64",
               rightArea.removeFromLeft(95), juce::Justification::centredRight);

    auto meterArea = rightArea.reduced(8, 17);
    const int barH = 7;
    auto drawMeter = [&](juce::Rectangle<int> r, float val) {
        g.setColour(bokontep::ui::Colors::trackBg);
        g.fillRoundedRectangle(r.toFloat(), 3.0f);
        const float clamped = std::clamp(val, 0.0f, 1.0f);
        g.setColour(clamped > 0.92f ? juce::Colours::indianred : bokontep::ui::Colors::accent);
        g.fillRoundedRectangle(r.toFloat().withWidth(r.getWidth() * clamped), 3.0f);
    };
    drawMeter(meterArea.removeFromTop(barH), meterL_);
    meterArea.removeFromTop(4);
    drawMeter(meterArea.removeFromTop(barH), meterR_);

    if (activeTab_ == 0) {
        auto drawCard = [&](const juce::Rectangle<int>& bounds, const juce::String& heading) {
            g.setColour(bokontep::ui::Colors::panelBg);
            g.fillRoundedRectangle(bounds.toFloat(), 10.0f);
            g.setColour(bokontep::ui::Colors::panelBorder);
            g.drawRoundedRectangle(bounds.toFloat(), 10.0f, 1.0f);

            g.setColour(bokontep::ui::Colors::accent);
            g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
            g.drawText(heading, bounds.withTrimmedLeft(14).withTrimmedTop(8).removeFromTop(18),
                       juce::Justification::centredLeft);
        };

        drawCard(leftCardBounds_, "STRINGS & HAMMER");
        drawCard(rightCardBounds_, "RESONANCE & ENCLOSURE");
    }
}

void BokontepPianoEditor::resized() {
    auto area = getLocalBounds();
    auto header = area.removeFromTop(56);

    // Model + Preset boxes centered in header
    auto selectors = header.withSizeKeepingCentre(440, 30);
    modelBox_.setBounds(selectors.removeFromLeft(155));
    selectors.removeFromLeft(10);
    presetBox_.setBounds(selectors);

    // Live 3-panel physics visualizer strip
    physicsStrip_.setBounds(area.removeFromTop(112).reduced(16, 8));

    // Tab bar
    auto tabRow = area.removeFromTop(34).reduced(16, 3);
    tabVoicingBtn_.setBounds(tabRow.removeFromLeft(185));
    tabRow.removeFromLeft(8);
    tabPreparedBtn_.setBounds(tabRow.removeFromLeft(205));
    tabRow.removeFromLeft(8);
    tabSurrealBtn_.setBounds(tabRow.removeFromLeft(185));

    // Main content area (shared by Voicing cards, Prepared Piano, and Surreal panel)
    auto mainArea = area.removeFromTop(254).reduced(16, 6);
    preparedPanel_.setBounds(mainArea);
    surrealPanel_.setBounds(mainArea);

    const int cardGap = 14;
    auto cardArea = mainArea;
    const int leftW = static_cast<int>((cardArea.getWidth() - cardGap) * 0.56f);
    leftCardBounds_ = cardArea.removeFromLeft(leftW);
    cardArea.removeFromLeft(cardGap);
    rightCardBounds_ = cardArea;

    auto layoutKnobGrid = [](const juce::Rectangle<int>& card,
                             std::vector<std::unique_ptr<KnobControl>>& knobs,
                             int cols) {
        auto inner = card.withTrimmedTop(28).reduced(10, 6);
        const int rows = (static_cast<int>(knobs.size()) + cols - 1) / cols;
        const int cellW = inner.getWidth() / std::max(1, cols);
        const int cellH = inner.getHeight() / std::max(1, rows);

        for (size_t i = 0; i < knobs.size(); ++i) {
            const int r = static_cast<int>(i) / cols;
            const int c = static_cast<int>(i) % cols;
            auto cell = juce::Rectangle<int>(inner.getX() + c * cellW,
                                             inner.getY() + r * cellH,
                                             cellW, cellH).reduced(2);
            knobs[i]->label.setBounds(cell.removeFromTop(18));
            knobs[i]->slider.setBounds(cell);
        }
    };

    layoutKnobGrid(leftCardBounds_, stringKnobs_, 4);
    layoutKnobGrid(rightCardBounds_, resonanceKnobs_, 3);

    // Pedal + Octave bar
    auto pedalRow = area.removeFromTop(42).reduced(16, 4);
    const int gap = 10;

    auto octArea = pedalRow.removeFromRight(210);
    octDownBtn_.setBounds(octArea.removeFromLeft(78));
    octLabel_.setBounds(octArea.removeFromLeft(54));
    octUpBtn_.setBounds(octArea);
    pedalRow.removeFromRight(14);

    const int btnW = (pedalRow.getWidth() - gap * 2) / 3;
    unaCordaBtn_.setBounds(pedalRow.removeFromLeft(btnW));
    pedalRow.removeFromLeft(gap);
    sostenutoBtn_.setBounds(pedalRow.removeFromLeft(btnW));
    pedalRow.removeFromLeft(gap);
    sustainBtn_.setBounds(pedalRow);

    // Playable keyboard at bottom
    keyboard_.setBounds(area.reduced(10, 6));
}
