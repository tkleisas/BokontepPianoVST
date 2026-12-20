#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace bokontep::ui {

namespace Colors {
    inline const juce::Colour bgDark      = juce::Colour::fromRGB(18, 20, 26);
    inline const juce::Colour panelBg     = juce::Colour::fromRGB(26, 29, 38);
    inline const juce::Colour panelBorder = juce::Colour::fromRGB(44, 50, 66);
    inline const juce::Colour accent      = juce::Colour::fromRGB(232, 168, 76); // Warm brass/gold
    inline const juce::Colour accentDim   = juce::Colour::fromRGB(130, 96, 48);
    inline const juce::Colour textPrimary = juce::Colour::fromRGB(238, 240, 246);
    inline const juce::Colour textMuted   = juce::Colour::fromRGB(142, 150, 170);
    inline const juce::Colour trackBg     = juce::Colour::fromRGB(42, 47, 60);
}

class BokontepLookAndFeel : public juce::LookAndFeel_V4 {
public:
    BokontepLookAndFeel() {
        setColour(juce::ResizableWindow::backgroundColourId, Colors::bgDark);
        setColour(juce::Label::textColourId, Colors::textPrimary);
        setColour(juce::ComboBox::backgroundColourId, Colors::panelBg);
        setColour(juce::ComboBox::outlineColourId, Colors::panelBorder);
        setColour(juce::ComboBox::textColourId, Colors::textPrimary);
        setColour(juce::ComboBox::arrowColourId, Colors::accent);
        setColour(juce::PopupMenu::backgroundColourId, Colors::panelBg);
        setColour(juce::PopupMenu::textColourId, Colors::textPrimary);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, Colors::accentDim);
    }

    void drawRotarySlider(juce::Graphics& g,
                          int x,
                          int y,
                          int width,
                          int height,
                          float sliderPos,
                          float rotaryStartAngle,
                          float rotaryEndAngle,
                          juce::Slider& /*slider*/) override {
        const auto bounds = juce::Rectangle<float>(static_cast<float>(x),
                                                   static_cast<float>(y),
                                                   static_cast<float>(width),
                                                   static_cast<float>(height)).reduced(6.0f);
        const float radius = std::min(bounds.getWidth(), bounds.getHeight()) * 0.5f;
        const auto centre = bounds.getCentre();
        const float angle = rotaryStartAngle + sliderPos * (rotaryEndAngle - rotaryStartAngle);

        // Background track arc
        juce::Path bgArc;
        bgArc.addCentredArc(centre.x, centre.y, radius - 3.0f, radius - 3.0f,
                            0.0f, rotaryStartAngle, rotaryEndAngle, true);
        g.setColour(Colors::trackBg);
        g.strokePath(bgArc, juce::PathStrokeType(4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Active value arc
        juce::Path valArc;
        valArc.addCentredArc(centre.x, centre.y, radius - 3.0f, radius - 3.0f,
                             0.0f, rotaryStartAngle, angle, true);
        g.setColour(Colors::accent);
        g.strokePath(valArc, juce::PathStrokeType(4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Inner knob cap
        const float capR = radius * 0.68f;
        g.setColour(Colors::panelBg);
        g.fillEllipse(centre.x - capR, centre.y - capR, capR * 2.0f, capR * 2.0f);
        g.setColour(Colors::panelBorder);
        g.drawEllipse(centre.x - capR, centre.y - capR, capR * 2.0f, capR * 2.0f, 1.2f);

        // Pointer tick
        juce::Path pointer;
        pointer.startNewSubPath(centre.x, centre.y - capR * 0.28f);
        pointer.lineTo(centre.x, centre.y - capR * 0.82f);
        pointer.applyTransform(juce::AffineTransform::rotation(angle, centre.x, centre.y));
        g.setColour(Colors::textPrimary);
        g.strokePath(pointer, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
};

} // namespace bokontep::ui
