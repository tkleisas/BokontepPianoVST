#include "plugin/PluginProcessor.h"
#include "ui/PianoEditor.h"

#include <juce_graphics/juce_graphics.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <iostream>
#include <memory>

namespace {

void simulateChord(BokontepPianoAudioProcessor& proc, const std::vector<int>& notes, bool sustainOn) {
    juce::AudioBuffer<float> audio(2, 512);
    juce::MidiBuffer midi;

    if (sustainOn) {
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 64, 127), 0);
    }
    for (int n : notes) {
        midi.addEvent(juce::MidiMessage::noteOn(1, n, 0.85f), 0);
    }
    proc.processBlock(audio, midi);
    midi.clear();

    // Let soundboard, sympathetic harp, and E-Bow/strings bloom
    for (int b = 0; b < 18; ++b) {
        proc.processBlock(audio, midi);
    }
}

void saveSnapshot(BokontepPianoEditor& editor, const juce::File& outFile) {
    editor.setBounds(0, 0, editor.getWidth(), editor.getHeight());
    editor.resized();
    for (int i = 0; i < 6; ++i) {
        editor.stepVisualizersForSnapshot();
    }
    auto img = editor.createComponentSnapshot(editor.getLocalBounds(), true, 1.5f);
    outFile.getParentDirectory().createDirectory();
    if (outFile.existsAsFile()) {
        outFile.deleteFile();
    }
    juce::FileOutputStream stream(outFile);
    juce::PNGImageFormat png;
    png.writeImageToStream(img, stream);
    std::cout << "Saved screenshot: " << outFile.getFullPathName()
              << " (" << img.getWidth() << "x" << img.getHeight() << ")\n";
}

} // namespace

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI guiInit;

    const juce::File outDir = (argc > 1)
                                  ? juce::File::getCurrentWorkingDirectory().getChildFile(argv[1])
                                  : juce::File::getCurrentWorkingDirectory().getChildFile("docs/screenshots");

    BokontepPianoAudioProcessor proc;
    proc.prepareToPlay(48000.0, 512);

    std::unique_ptr<BokontepPianoEditor> editor(
        dynamic_cast<BokontepPianoEditor*>(proc.createEditor()));

    // 1. Concert Grand — Voicing & Resonance tab (Cmaj9 chord + Sustain)
    proc.applyPreset(0);
    simulateChord(proc, {48, 55, 64, 71, 74}, true);
    editor->setActiveTab(0);
    saveSnapshot(*editor, outDir.getChildFile("voicing-grand.png"));

    // 2. Prepared Piano — Cage Bolts & Mutes tab
    proc.getKeyboardState().allNotesOff(1);
    proc.releaseResources();
    proc.prepareToPlay(48000.0, 512);
    proc.applyPreset(4);
    simulateChord(proc, {40, 47, 52, 60, 64}, true);
    editor->setActiveTab(1);
    saveSnapshot(*editor, outDir.getChildFile("prepared-piano.png"));

    // 3. Surreal & Extended — E-Bow Celestial Pad tab
    proc.getKeyboardState().allNotesOff(1);
    proc.releaseResources();
    proc.prepareToPlay(48000.0, 512);
    proc.applyPreset(8);
    simulateChord(proc, {48, 55, 62, 67, 71}, true);
    editor->setActiveTab(2);
    saveSnapshot(*editor, outDir.getChildFile("surreal-ebow.png"));

    return 0;
}
