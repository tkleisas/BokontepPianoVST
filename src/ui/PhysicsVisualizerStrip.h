#pragma once

#include "LookAndFeel.h"
#include "plugin/ParameterIDs.h"
#include "plugin/PluginProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace bokontep::ui {

// 3-Panel Live Vector Physics Strip:
//   [1] Exciter & Unison Strings  |  [2] Soundboard & Enclosure  |  [3] Sympathetic Harp
class PhysicsVisualizerStrip : public juce::Component {
public:
    explicit PhysicsVisualizerStrip(BokontepPianoAudioProcessor& proc) : processor_(proc) {}

    void tick() {
        phase_ += 0.24f;
        if (phase_ > 6283.0f) {
            phase_ -= 6283.0f;
        }

        const uint32_t trig = processor_.getNoteTriggerCount();
        if (trig != lastTriggerCount_) {
            lastTriggerCount_ = trig;
            strikeAnim_ = std::clamp(0.45f + 0.55f * processor_.getLastNoteVelocity(), 0.35f, 1.0f);
        } else {
            strikeAnim_ *= 0.84f;
        }

        const float peak = std::max(processor_.getPeakLeft(), processor_.getPeakRight());
        liveEnergy_ = std::max(peak, liveEnergy_ * 0.88f);

        for (int i = 0; i < bokontep::SympatheticHarp::kVisBands; ++i) {
            const float raw = processor_.getSympBandEnergy(i);
            const float scaled = std::clamp(raw * 26.0f, 0.0f, 1.0f);
            sympSmooth_[static_cast<size_t>(i)] =
                std::max(scaled, sympSmooth_[static_cast<size_t>(i)] * 0.86f);
        }

        repaint();
    }

    void paint(juce::Graphics& g) override {
        auto area = getLocalBounds();
        const int gap = 10;
        const int panelW = (area.getWidth() - gap * 2) / 3;

        auto p1 = area.removeFromLeft(panelW);
        area.removeFromLeft(gap);
        auto p2 = area.removeFromLeft(panelW);
        area.removeFromLeft(gap);
        auto p3 = area;

        drawExciterAndStrings(g, p1);
        drawEnclosureAndBoard(g, p2);
        drawSympatheticHarp(g, p3);
    }

private:
    void drawPanelFrame(juce::Graphics& g, const juce::Rectangle<int>& r, const juce::String& title) {
        g.setColour(Colors::panelBg);
        g.fillRoundedRectangle(r.toFloat(), 8.0f);
        g.setColour(Colors::panelBorder);
        g.drawRoundedRectangle(r.toFloat(), 8.0f, 1.0f);

        g.setColour(Colors::accent);
        g.setFont(juce::FontOptions(10.0f, juce::Font::bold));
        g.drawText(title, r.withTrimmedLeft(10).withTrimmedTop(5).removeFromTop(14),
                   juce::Justification::centredLeft);
    }

    void drawExciterAndStrings(juce::Graphics& g, const juce::Rectangle<int>& r) {
        using namespace bokontep::ParamIDs;
        auto& apvts = processor_.getAPVTS();

        const int excIdx = static_cast<int>(apvts.getRawParameterValue(exciterMode)->load());
        const float hardness = apvts.getRawParameterValue(hammerHardness)->load();
        const float strikePos = apvts.getRawParameterValue(strikePosition)->load();
        const float unison = apvts.getRawParameterValue(unisonDetune)->load();
        const float inharm = apvts.getRawParameterValue(inharmonicity)->load();
        const float warp = apvts.getRawParameterValue(inharmonicityWarp)->load();
        const float unaCorda = processor_.getUnaCordaTelemetry();

        static const char* excNames[4] = {"HAMMER", "PLUCKED", "BOWED", "E-BOW"};
        drawPanelFrame(g, r, juce::String("EXCITER & STRINGS  •  ") + excNames[std::clamp(excIdx, 0, 3)]);

        const auto inner = r.withTrimmedTop(20).reduced(10, 6).toFloat();
        const float x0 = inner.getX() + 6.0f;
        const float x1 = inner.getRight() - 6.0f;
        const float yCenter = inner.getCentreY() - 2.0f;
        const float len = std::max(10.0f, x1 - x0);

        // Nut & Bridge pins
        g.setColour(Colors::textMuted);
        g.fillRoundedRectangle(x0 - 2.0f, yCenter - 12.0f, 4.0f, 24.0f, 1.5f);
        g.fillRoundedRectangle(x1 - 2.0f, yCenter - 12.0f, 4.0f, 24.0f, 1.5f);

        // Vibrating 3 unison strings
        const float vibAmp = std::clamp(liveEnergy_ * 14.0f + strikeAnim_ * 5.0f, 0.0f, 11.0f);
        const float rippleFreq = 2.0f + 4.0f * inharm + 3.0f * std::abs(warp);
        const float stringOffsets[3] = {-5.0f, 0.0f, 5.0f};
        const juce::Colour stringCols[3] = {
            juce::Colour::fromRGB(165, 178, 200),
            juce::Colour::fromRGB(235, 224, 198),
            juce::Colour::fromRGB(165, 178, 200)
        };

        for (int s = 0; s < 3; ++s) {
            juce::Path wave;
            const float baseY = yCenter + stringOffsets[s];
            const float detunePhase = static_cast<float>(s - 1) * unison * 2.2f;
            const float unaAtten = (s == 2 && unaCorda > 0.2f) ? 0.35f : 1.0f;

            constexpr int kSegs = 40;
            for (int i = 0; i <= kSegs; ++i) {
                const float u = static_cast<float>(i) / static_cast<float>(kSegs);
                const float x = x0 + u * len;
                const float env = std::sin(3.14159265f * u);
                const float y = baseY + env * vibAmp * unaAtten *
                                            (0.75f * std::sin(phase_ + detunePhase + u * 3.14159f) +
                                             0.25f * std::sin(phase_ * 1.7f + u * 3.14159f * rippleFreq));
                if (i == 0) wave.startNewSubPath(x, y);
                else        wave.lineTo(x, y);
            }
            g.setColour(stringCols[s].withAlpha(s == 1 ? 0.95f : 0.65f));
            g.strokePath(wave, juce::PathStrokeType(s == 1 ? 1.6f : 1.1f));
        }

        // Draw Exciter at strikePosition
        const float xExc = x0 + std::clamp(strikePos, 0.05f, 0.45f) * len;
        if (excIdx == 0) {
            // Felt Hammer: swings up to strike the strings on NoteOn
            const float restY = inner.getBottom() - 4.0f;
            const float hitY = yCenter + 5.0f;
            const float curY = restY - (restY - hitY) * strikeAnim_;
            const float feltW = 14.0f - 5.0f * hardness;
            const float feltH = 11.0f - 3.0f * hardness;

            // Wooden shank
            g.setColour(juce::Colour::fromRGB(165, 118, 72));
            g.drawLine(xExc - 18.0f, inner.getBottom(), xExc, curY + feltH * 0.4f, 2.5f);

            // Felt head (softer = paler/wider, harder = tighter/warmer gold)
            const auto feltCol = juce::Colour::fromRGB(230, 224, 210)
                                     .interpolatedWith(Colors::accent, hardness * 0.7f);
            g.setColour(feltCol);
            g.fillRoundedRectangle(xExc - feltW * 0.5f, curY - feltH * 0.5f, feltW, feltH, 4.0f);
        } else if (excIdx == 1) {
            // Plucked plectrum
            const float pY = yCenter + 14.0f - 10.0f * strikeAnim_;
            juce::Path pick;
            pick.addTriangle(xExc, pY - 6.0f, xExc - 6.0f, pY + 7.0f, xExc + 6.0f, pY + 7.0f);
            g.setColour(juce::Colour::fromRGB(232, 130, 92));
            g.fillPath(pick);
        } else if (excIdx == 2) {
            // Bowed rosin rod sweeping back & forth
            const float sweep = std::sin(phase_ * 0.35f) * (8.0f + 16.0f * liveEnergy_);
            g.setColour(juce::Colour::fromRGB(214, 178, 120));
            g.drawLine(xExc - 22.0f + sweep, yCenter + 16.0f,
                       xExc + 22.0f + sweep, yCenter - 14.0f, 2.4f);
            g.setColour(juce::Colours::white.withAlpha(0.65f));
            g.drawLine(xExc - 20.0f + sweep, yCenter + 18.0f,
                       xExc + 24.0f + sweep, yCenter - 12.0f, 1.0f);
        } else {
            // E-Bow glowing electromagnetic coil
            const float glow = 0.25f + 0.75f * std::clamp(liveEnergy_ * 2.5f, 0.0f, 1.0f);
            const auto eCol = juce::Colour::fromRGB(88, 208, 240);
            g.setColour(eCol.withAlpha(0.22f * glow));
            g.fillEllipse(xExc - 18.0f, yCenter - 18.0f, 36.0f, 36.0f);
            g.setColour(eCol.withAlpha(0.75f));
            g.drawEllipse(xExc - 11.0f, yCenter - 11.0f, 22.0f, 22.0f, 1.6f);
            g.fillRoundedRectangle(xExc - 7.0f, yCenter - 18.0f, 14.0f, 8.0f, 3.0f);
        }
    }

    void drawEnclosureAndBoard(juce::Graphics& g, const juce::Rectangle<int>& r) {
        using namespace bokontep::ParamIDs;
        auto& apvts = processor_.getAPVTS();

        const bool isUpright = (static_cast<int>(apvts.getRawParameterValue(model)->load()) == 1);
        const float lid = apvts.getRawParameterValue(lidPosition)->load();
        const float bodyMix = apvts.getRawParameterValue(bodyResonance)->load();
        const float scale = apvts.getRawParameterValue(pianoScale)->load();
        const int matIdx = static_cast<int>(apvts.getRawParameterValue(boardMaterial)->load());

        juce::String title = isUpright ? "UPRIGHT CABINET" : "GRAND ENCLOSURE";
        if (scale > 1.25f || scale < 0.8f) {
            title += "  •  " + juce::String(scale, 1) + "x";
        }
        drawPanelFrame(g, r, title);

        const auto inner = r.withTrimmedTop(20).reduced(12, 6).toFloat();
        const auto cx = inner.getCentreX();
        const auto cy = inner.getCentreY() + 4.0f;

        // Material tint
        juce::Colour matCol = Colors::accent; // Spruce Wood
        if (matIdx == 1) matCol = juce::Colour::fromRGB(165, 192, 225); // Metallic Plate
        if (matIdx == 2) matCol = juce::Colour::fromRGB(110, 232, 245); // Glass Crystal

        // Visual size scaling with pianoScale
        const float visScale = std::clamp(0.68f + 0.28f * std::log2(std::max(0.25f, scale) * 2.0f), 0.58f, 1.18f);

        // Pulsing acoustic wavefronts driven by live audio energy
        const float pulse = std::clamp(liveEnergy_ * 2.2f * bodyMix, 0.0f, 1.0f);
        if (pulse > 0.02f) {
            for (int w = 0; w < 2; ++w) {
                const float rad = (18.0f + w * 13.0f + pulse * 10.0f) * visScale;
                g.setColour(matCol.withAlpha(0.24f * pulse * (1.0f - 0.35f * w)));
                g.drawEllipse(cx - rad * 1.4f, cy - rad * 0.7f, rad * 2.8f, rad * 1.4f, 1.4f);
            }
        }

        if (!isUpright) {
            // Side-profile Grand Piano silhouette with smoothly pivoting Lid!
            const float bodyW = 92.0f * visScale;
            const float bodyH = 22.0f * visScale;
            const float leftX = cx - bodyW * 0.5f;
            const float baseY = cy + bodyH * 0.45f;

            // Soundboard body
            g.setColour(matCol.withAlpha(0.16f + 0.25f * bodyMix));
            g.fillRoundedRectangle(leftX, baseY - bodyH, bodyW, bodyH, 4.0f);
            g.setColour(matCol.withAlpha(0.85f));
            g.drawRoundedRectangle(leftX, baseY - bodyH, bodyW, bodyH, 4.0f, 1.5f);

            // Pivoting Grand Lid (0 = flat closed, 1 = 42 deg open)
            const float lidAngle = -lid * 0.72f;
            const float hingeX = leftX + 6.0f;
            const float hingeY = baseY - bodyH;
            const float lidLen = bodyW - 10.0f;
            const float tipX = hingeX + std::cos(lidAngle) * lidLen;
            const float tipY = hingeY + std::sin(lidAngle) * lidLen;

            // Lid prop stick when open
            if (lid > 0.08f) {
                g.setColour(Colors::textMuted);
                g.drawLine(hingeX + lidLen * 0.65f, hingeY,
                           hingeX + std::cos(lidAngle) * lidLen * 0.65f,
                           hingeY + std::sin(lidAngle) * lidLen * 0.65f, 1.2f);
            }

            g.setColour(Colors::textPrimary);
            g.drawLine(hingeX, hingeY, tipX, tipY, 2.8f);

            // Legs
            g.setColour(Colors::textMuted);
            g.drawLine(leftX + 10.0f, baseY, leftX + 10.0f, baseY + 12.0f, 2.0f);
            g.drawLine(leftX + bodyW - 12.0f, baseY, leftX + bodyW - 12.0f, baseY + 12.0f, 2.0f);
        } else {
            // Upright Piano cabinet silhouette with opening top panel
            const float cabW = 52.0f * visScale;
            const float cabH = 44.0f * visScale;
            const float leftX = cx - cabW * 0.5f;
            const float topY = cy - cabH * 0.5f;

            g.setColour(matCol.withAlpha(0.16f + 0.25f * bodyMix));
            g.fillRoundedRectangle(leftX, topY, cabW, cabH, 4.0f);
            g.setColour(matCol.withAlpha(0.85f));
            g.drawRoundedRectangle(leftX, topY, cabW, cabH, 4.0f, 1.5f);

            // Keybed shelf
            g.setColour(Colors::textPrimary);
            g.fillRoundedRectangle(leftX + cabW * 0.55f, topY + cabH * 0.52f, cabW * 0.58f, 6.0f, 2.0f);

            // Hinged top lid opening
            const float lidAngle = -lid * 0.68f;
            const float tipX = leftX + std::cos(lidAngle) * cabW;
            const float tipY = topY + std::sin(lidAngle) * cabW;
            g.drawLine(leftX, topY, tipX, tipY, 2.6f);
        }
    }

    void drawSympatheticHarp(juce::Graphics& g, const juce::Rectangle<int>& r) {
        using namespace bokontep::ParamIDs;
        auto& apvts = processor_.getAPVTS();

        const float sympAmt = apvts.getRawParameterValue(sympathetic)->load();
        const int modeIdx = static_cast<int>(apvts.getRawParameterValue(sympMode)->load());
        const int rootIdx = static_cast<int>(apvts.getRawParameterValue(sympRoot)->load());
        const int transp = static_cast<int>(apvts.getRawParameterValue(sympTranspose)->load());
        const float drone = apvts.getRawParameterValue(sympDrone)->load();
        const float sustain = processor_.getSustainTelemetry();

        static const char* modeShort[6] = {"88-KEY", "TRANSPOSE", "5THS", "MAJ PENT", "MIN PENT", "SITAR"};
        static const char* roots[12] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};

        juce::String title = "SYMPATHETIC  •  " + juce::String(modeShort[std::clamp(modeIdx, 0, 5)]);
        if (modeIdx >= 2) {
            title += " (" + juce::String(roots[std::clamp(rootIdx, 0, 11)]) + ")";
        } else if (modeIdx == 1 && transp != 0) {
            title += (transp > 0 ? " (+" : " (") + juce::String(transp) + "st)";
        }
        drawPanelFrame(g, r, title);

        const auto inner = r.withTrimmedTop(20).reduced(10, 6).toFloat();
        constexpr int kBands = bokontep::SympatheticHarp::kVisBands;
        const float stepX = inner.getWidth() / static_cast<float>(kBands);
        const float baseY = inner.getBottom() - 3.0f;
        const float maxH = inner.getHeight() - 6.0f;

        // Harp curved bridge line
        juce::Path bridgeCurve;
        for (int i = 0; i < kBands; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(kBands - 1);
            const float x = inner.getX() + (static_cast<float>(i) + 0.5f) * stepX;
            const float strH = maxH * (1.0f - 0.52f * u);
            const float topY = baseY - strH;

            if (i == 0) bridgeCurve.startNewSubPath(x, topY);
            else        bridgeCurve.lineTo(x, topY);

            const float e = sympSmooth_[static_cast<size_t>(i)];
            const float baseGlow = std::clamp(0.18f + 0.25f * std::max(sustain, drone), 0.15f, 0.55f);
            const auto col = Colors::textMuted.interpolatedWith(
                (modeIdx >= 2 ? juce::Colour::fromRGB(94, 214, 224) : Colors::accent),
                std::clamp(e * 1.4f + drone * 0.25f, 0.0f, 1.0f));

            g.setColour(col.withAlpha(std::clamp((baseGlow + e * 0.85f) * (0.25f + 0.75f * sympAmt), 0.08f, 1.0f)));
            g.drawLine(x, baseY, x, topY, 1.4f + e * 2.0f);
        }

        g.setColour(Colors::panelBorder);
        g.strokePath(bridgeCurve, juce::PathStrokeType(1.3f));
    }

    BokontepPianoAudioProcessor& processor_;
    float phase_ = 0.0f;
    float strikeAnim_ = 0.0f;
    float liveEnergy_ = 0.0f;
    uint32_t lastTriggerCount_ = 0;
    std::array<float, bokontep::SympatheticHarp::kVisBands> sympSmooth_{};
};

} // namespace bokontep::ui
