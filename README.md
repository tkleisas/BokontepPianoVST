# Bokontep Piano

A physically modeled **Grand, Upright, Prepared, and Surreal Piano** virtual instrument built in C++20 and JUCE 8, targeting **Linux (Ubuntu)** and **Windows** in **VST3**, **CLAP**, **LV2**, and **Standalone** formats.

![Bokontep Piano — Voicing & Resonance](docs/screenshots/voicing-grand.png)

## Screenshots

| Prepared Piano (Per-Key Bolts, Felt Mutes & Tacks) | Surreal & Extended (E-Bow, Glass Soundboard & Tunable Harp) |
| :---: | :---: |
| ![Prepared Piano Tab](docs/screenshots/prepared-piano.png) | ![Surreal & Extended Tab](docs/screenshots/surreal-ebow.png) |

## Features

* **Modal Physical Modeling Engine** (64-voice polyphony)
  * Up to 32 paired **Prompt (vertical) + Singing (horizontal/unison)** complex modal resonators per voice for authentic two-stage piano decay and lush unison beating.
  * Exact stiff-string inharmonicity ($f_k = k f_0 \sqrt{1 + B k^2}$) and **Railsback stretch tuning** across all 88 keys.
  * Velocity-dependent hammer felt contact spectrum with smooth onset ramp and acoustic wooden keybed knock.
  * Realistic time-calibrated wool damper release with smooth felt-settling ramp.
* **88-String Sympathetic Harp**
  * Dedicated lightweight sympathetic waveguide bank excited by the shared bridge bus.
  * Models sustain pedal bloom, half-pedaling, silently held / sostenuto-latched notes, and permanently undamped top treble strings (MIDI 89–108).
* **Grand & Upright Soundboard + Enclosure**
  * 32-mode dense spruce soundboard resonator bank coupled to an 8-channel orthogonal Hadamard FDN cabinet/rim enclosure.
  * Distinct **Grand Piano** (open/half/closed lid) and **Upright Piano** (vertical wooden cabinet & front panel) acoustic profiles.
* **All 3 Piano Pedals**
  * **Sustain / Damper (CC64)** — continuous half-pedaling support.
  * **Sostenuto (CC66)** — latches dampers open only for keys held when pressed.
  * **Una Corda / Soft (CC67)** — shifts grand energy toward singing mode + softer felt; shortens upright hammer throw.
* **Per-Key / Key-Range Prepared Piano**
  * Interactive 88-key click-and-drag range strip and live vector string visualizer.
  * **Felt / Mute** (localized high-frequency damping + sympathetic muting), **Bolt / Screw** (nodal inharmonic mode shifting + velocity-sensitive metallic rattle), and **Tack** (rigid metallic hammer transient).
  * Lock-free audio-thread state synchronization and full DAW session XML recall.
* **10 Built-in Presets**
  * *Concert Grand (Open Lid)*, *Intimate Grand (Half Lid)*, *Studio Upright*, *Mellow Felt Upright*, *Prepared: Cage Bolts & Mutes*, *Prepared: Tack Upright*, *Surreal: Leviathan 10m Grand*, *Surreal: Sitar Drone Piano*, *Surreal: E-Bow Celestial Pad*, and *Surreal: Bowed Alien Bells*.
* **Extended / Surreal Physical Modeling & Live Visualizers**
  * **3-Panel Live Physics Strip**: Real-time vector visualizers for Exciter & Unison Strings, Grand/Upright Enclosure & Lid, and the 24-band Sympathetic Harp.
  * **4 Exciters**: Hammer, Plucked, Bowed (continuous rosin sustain), and E-Bow (infinite magnetic harmonic swell).
  * **Impossible Physics**: Piano Scale (`0.25x` Micro ↔ `4.0x` Giant), bipolar Inharmonicity Warp (`-1.0` alien flat ↔ `+1.0` bell), Soundboard Materials (Spruce Wood / Metallic Plate / Glass Crystal), and **Tunable Sympathetic Harp** (Natural, Transpose, Open Fifths, Major/Minor Pentatonic, Sitar/Taraf + Drone Sustain).

## Architecture

The codebase maintains a strict separation between real-time DSP and UI/plugin host integration:

* `src/dsp/` — **Pure C++20 DSP engine** (zero JUCE dependency, lock-free & allocation-free on the audio thread):
  * `PianoConstants.h`, `PianoParameters.h`, `Presets.h` — Shared constants, 88-key physical parameter tables, and declarative factory presets.
  * `PianoVoice.h` — 32-mode paired Prompt+Singing modal voice with 4 exciters and per-key preparations.
  * `SympatheticHarp.h` — 88-string tunable sympathetic waveguide harp + 24-band visual telemetry.
  * `SoundboardEnclosure.h` — 32-mode dense soundboard + 8-channel Hadamard FDN enclosure.
  * `PedalState.h`, `PianoEngine.h` — 3-pedal state machine and 64-voice polyphonic engine.
* `src/plugin/` — JUCE `AudioProcessor`, `APVTS` parameter layout, lock-free double-buffered preparation sync, and XML session recall.
* `src/ui/` — Custom vector JUCE `LookAndFeel`, 3-panel live physics visualizer, Voicing/Prepared/Surreal tabs.
* `tests/dsp_tests.cpp` — Automated CTest suite validating tuning, dynamics, pedals, sympathetic harp, all exciters, prepared modes, factory presets, and multi-rate polyphony stress.
* `tools/render_cli/` — Headless WAV renderer for offline DSP inspection.

## Building from Source

JUCE 8 and `clap-juce-extensions` are fetched automatically via CMake `FetchContent`.

### Ubuntu / Linux

Install build dependencies:
```bash
sudo apt update
sudo apt install -y build-essential cmake git pkg-config \
  libasound2-dev libfreetype-dev libfontconfig-dev \
  libx11-dev libxext-dev libxinerama-dev libxrandr-dev libxcursor-dev libgl1-mesa-dev
```

Configure and build (VST3, CLAP, LV2, Standalone, and headless CLI renderer):
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

Built artifacts will be placed in `build/BokontepPiano_artefacts/Release/`:
* `Standalone/Bokontep Piano`
* `VST3/Bokontep Piano.vst3` -> copy to `~/.vst3/`
* `CLAP/Bokontep Piano.clap` -> copy to `~/.clap/`
* `LV2/Bokontep Piano.lv2` -> copy to `~/.lv2/`

### Windows (MSVC / Visual Studio 2022)

```powershell
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
```

Built artifacts will be placed in `build\BokontepPiano_artefacts\Release\` (`VST3`, `CLAP`, `LV2`, and `Standalone`).

### Headless CLI Renderer & Automated Tests

Run the automated CTest DSP verification suite:
```bash
ctest --test-dir build --output-on-failure
```

Render offline WAV files for DSP inspection:
```bash
./build/bokontep_render_cli grand_test.wav
./build/bokontep_render_cli prepared_test.wav --prepared
./build/bokontep_render_cli surreal_test.wav --surreal
```

## Keyboard Shortcuts (Standalone / UI)

* **`A W S E D F T G Y H U J K O L P ;`** — Play notes on your computer keyboard
* **`Z` / `Left Arrow`** — Shift keyboard octave down
* **`X` / `Right Arrow`** — Shift keyboard octave up

## License

This project is licensed under the **GNU General Public License v3.0 (GPL-3.0)** — see the [LICENSE](LICENSE) file for details.
