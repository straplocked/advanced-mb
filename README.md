# Advanced MB

[![License: GPL-3.0](https://img.shields.io/badge/License-GPL--3.0--or--later-blue.svg)](LICENSE)
[![Build](https://github.com/straplocked/advanced-mb/actions/workflows/build.yml/badge.svg)](https://github.com/straplocked/advanced-mb/actions/workflows/build.yml)

An open-source multiband compressor audio plugin inspired by FabFilter Pro-MB. Built with JUCE 8 and C++20.

Advanced MB is part of a family of sibling plugins: **advanced-eq**, **advanced-compressor**, and **advanced-limiter**.

![Advanced MB](docs/images/plugin-screenshot.png)

## Features

- Up to 6 bands with dynamic add/remove via an interactive spectrum display
- Bands stand alone or share an edge; every edge has its own slope (6/12/18/24/36/48 dB/oct). Split, unsnap and slope buttons sit on the edge
- Exact gain curves: what each band may do, what it does now, and the sum of all bands
- Select several bands and edit them together
- Compress and Expand modes per band, downward or upward (the sign of Range)
- Attack and release in ms, scaled with the frequency of the band; Adaptive follows the music
- Three processing modes: Dynamic Phase, Linear Phase (FIR), Minimum Phase (IIR)
- Oversampling: Off, 2x, 4x (linear-phase, latency reported to the host)
- Triggered by the band itself, by a free range of the spectrum or by the external sidechain, with a button to listen to it
- Solo and mute per band (hold: only for a moment)
- Full spectrum analyzer (pre, post, or both)
- Per-band gain reduction metering
- 58 factory presets for vocals, talk and comedy, drums, guitars, bass, synths, jams, buses and mastering, each with a hint
- Your own presets: save, rename, export one or all to a single file, import by drag and drop
- Stereo and Mid/Side processing with adjustable stereo link per band, mid only or side only, and a mid/side balance
- Band presets, and your own settings for new bands and new instances
- Input and output level and balance, bypass as a host parameter
- Dry/wet mix (0--200%)
- MIDI Learn for CC mapping
- Presets by MIDI program change ([how](docs/presets.md#switching-presets-by-midi))
- Undo and redo of everything, bands included; A/B comparison that is saved with the session
- Track clashes: shows where this track and others with an Advanced plugin mask each other, and adds a band there (fixed cut, or ducking from the sidechain)
- **[All plugins in one window](https://github.com/straplocked/pfs-core/blob/main/docs/all-plugins.md):** see and change the Advanced plugins of every track from here
- Type any value, notes included ("A4", "2x"); zoom into the frequency scale; window sizes up to the whole screen; text and controls up to twice as big

## Screenshots

Captured headless from the real editor and processor (a synthetic drum loop over pink noise feeds the analyzer and meters). Regenerate with `tools/capture_screenshots.sh` after building the `AdvancedMBDocShotHost` target with `-DADVANCED_MB_BUILD_TESTS=ON`.

| | |
|---|---|
| ![Three bands](docs/images/overnight-mb-bands.png) | ![Adding bands and moving an edge](docs/images/overnight-mb-add-band.gif) |
| Shaded: how far each band may go, and what it does now. Yellow: all bands together. | Click an empty place for a band; drag its edges. |
| ![Split and unsnap](docs/images/mb-split.gif) | ![Several bands](docs/images/mb-select.gif) |
| The buttons on a shared edge put a band there, or take the two apart. | Select bands with a drag or Cmd/Ctrl-click, then edit them together. |
| ![Band panel](docs/images/mb-band-panel.png) | ![Band 1 selected](docs/images/overnight-mb-band-range.png) |
| Mostly the side, a free trigger range (bar at the bottom), and different slopes on the two edges. | Band 1 selected: threshold -34 dB, range -9 dB, ratio 4:1. |

## Mouse and keys

| Where | What |
|---|---|
| Empty place | click: new band; drag: select |
| Band | click: select, Cmd/Ctrl: add, Shift: up to there; hold: freeze the spectrum; wheel: width; right-click: menu |
| Dot | up/down: level, sideways: frequency, Alt: both, Cmd/Ctrl: width, double-click: type |
| Edge | drag, double-click: type; the buttons split, unsnap and set the slope |
| Threshold line, range curve | drag, double-click: type |
| S, M | click; Cmd/Ctrl: only this one; hold: only for a moment |
| Frequency scale | sideways: move, up/down or wheel: zoom, double-click: all of it |
| Knobs, sliders | Shift: fine, double-click: type, Cmd/Ctrl-click: default, right-click: MIDI learn; Alt on Output: also turns Mid/Side the other way |
| Keys | arrows: level and frequency, Tab: next band, Enter: type the frequency, Delete, Esc, Cmd/Ctrl+A, Cmd/Ctrl+Z, Shift+Cmd/Ctrl+Z |

## Window and text size

The **View** button in the header opens the sizes of the window (Small, Medium, Large, Fill the screen) and **Text and controls**,
which draws everything bigger, from 100 to 200 %, in the same layout.

- The window size is saved with the session. The text size is one setting for all Advanced plugins
  on this computer; windows that are already open follow when they are opened again.
- A size that would not fit on the screen is greyed out. On a smaller screen the window opens with
  the largest one that fits, and the setting stays.

![The View menu, and the window with bigger text and controls](docs/images/text-size.png)

## Plugin Formats

| Format     | macOS | Windows | Linux |
|------------|:-----:|:-------:|:-----:|
| VST3       | Yes   | Yes     | Yes   |
| AU         | Yes   | --      | --    |
| CLAP       | Yes   | Yes     | Yes   |
| Standalone | Yes   | Yes     | Yes   |

## Build Instructions

### Prerequisites

- C++20-compatible compiler (Clang 14+, GCC 12+, MSVC 2022+)
- [CMake](https://cmake.org/) 3.25 or later
- Platform SDK (Xcode on macOS, Visual Studio on Windows, system dev packages on Linux)

### Clone and Build

```bash
git clone --recurse-submodules https://github.com/your-org/advanced-mb-compressor.git
cd advanced-mb-compressor
```

If you already cloned without submodules:

```bash
git submodule update --init --recursive
```

#### macOS / Linux

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

#### Windows

```bash
cmake -B build -G "Visual Studio 17 2022"
cmake --build build --config Release
```

#### Linux Dependencies

On Debian/Ubuntu you will need:

```bash
sudo apt install libasound2-dev libcurl4-openssl-dev libfreetype6-dev \
  libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev \
  libxrandr-dev libxrender-dev libgl1-mesa-dev
```

### Build Options

| Option                    | Default | Description              |
|---------------------------|---------|--------------------------|
| `ADVANCED_MB_BUILD_TESTS` | `OFF`   | Build the test suite     |
| `AAX_SDK_PATH`            | --      | Path to AAX SDK for AAX builds |

Built plugins are copied to the system plugin folder automatically (`COPY_PLUGIN_AFTER_BUILD` is enabled).

## Architecture

### Signal Flow

```
Input level/balance -> Crossover Filter Bank -> Per-Band Compression -> Sum -> Dry/Wet Mix -> Global Output
               |                        |
        Linkwitz-Riley              Threshold
        split (2-6 bands)           Ratio / Knee
                                    Attack / Release
                                    Gain Computer
                                    Envelope Follower
```

### Processing Modes

- **Dynamic Phase** -- zero-latency IIR crossover, but only the change a band makes is added back to the untouched input, so the crossover's phase shift is heard only where (and while) a band changes the gain. With no gain change the output equals the input.
- **Linear Phase** -- FIR crossover that preserves phase relationships across bands (adds latency)
- **Minimum Phase** -- the plain zero-latency IIR Linkwitz-Riley crossover sum (magnitude-flat, with the crossover's phase shift always present)

## Project Structure

```
advanced-mb-compressor/
├── CMakeLists.txt
├── JUCE/                          # JUCE framework (submodule)
├── libs/
│   └── clap-juce-extensions/      # CLAP format support (submodule)
├── cmake/
│   └── PlatformDefaults.cmake
├── resources/
│   └── fonts/
├── source/
│   ├── PluginProcessor.cpp/.h     # Main audio processor
│   ├── PluginEditor.cpp/.h        # Main editor
│   ├── dsp/
│   │   ├── CrossoverFilterBank     # Linkwitz-Riley band splitting
│   │   ├── LinearPhaseCrossover    # FIR linear-phase crossover
│   │   ├── LinkwitzRileyFilter     # Per-slope LR filter
│   │   ├── SVFFilter               # State-variable filter
│   │   ├── BandCompressorCore      # Per-band compression engine
│   │   ├── GainComputer            # Threshold/ratio/knee math
│   │   ├── EnvelopeFollower        # Attack/release envelope
│   │   ├── LevelDetector           # RMS/peak detection
│   │   ├── MidSideProcessor        # M/S encoding/decoding
│   │   ├── MultibandEngine         # Top-level DSP orchestrator
│   │   └── Oversampler             # 2x/4x oversampling
│   ├── analyzer/
│   │   ├── FFTProcessor            # Spectrum analysis
│   │   └── TripleBuffer            # Lock-free UI data exchange
│   ├── metering/
│   │   └── LevelMeterData          # Thread-safe meter values
│   ├── parameters/
│   │   ├── ParameterIDs            # Canonical parameter ID strings
│   │   ├── ParameterLayout         # APVTS parameter creation
│   │   └── MultibandParameterAttachment
│   ├── presets/
│   │   ├── PresetManager           # Save/load/factory presets
│   │   └── FactoryPresets          # 58 built-in presets
│   ├── midi/
│   │   └── MIDILearnManager        # CC-to-parameter mapping
│   ├── ui/
│   │   ├── components/
│   │   │   ├── MultibandDisplay    # Interactive spectrum/band editor
│   │   │   ├── BandControlPanel    # Per-band knobs and controls
│   │   │   ├── HeaderToolbar       # Preset selector, A/B, menus
│   │   │   ├── BottomControlStrip  # Global controls
│   │   │   └── LevelMeterComponent # I/O and GR meters
│   │   ├── help/
│   │   │   ├── HelpOverlay         # On-screen help system
│   │   │   └── HelpTextDatabase    # Contextual help strings
│   │   └── LookAndFeel/
│   │       ├── AdvancedMBLookAndFeel
│   │       ├── ColourPalette
│   │       └── Fonts
│   └── utils/
│       ├── Constants               # Global constants and enums
│       ├── CompressorMath          # DSP math utilities
│       ├── FrequencyUtils          # Hz/log conversion helpers
│       └── MathUtils               # General math helpers
└── tests/                          # Unit tests (optional build)
```

## Built With

- [JUCE 8](https://juce.com/) -- Cross-platform C++ audio framework
- C++20
- [clap-juce-extensions](https://github.com/free-audio/clap-juce-extensions) -- CLAP format support

## Contributing

Contributions are welcome. Please see [CONTRIBUTING.md](CONTRIBUTING.md) for guidelines on how to get started.

## License

This project is licensed under the **GNU General Public License v3.0 or later** -- see the [LICENSE](LICENSE) file for details.

```
SPDX-License-Identifier: GPL-3.0-or-later
```
