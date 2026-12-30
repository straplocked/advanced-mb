# Changelog

All notable changes to this project will be documented in this file.

## [Unreleased]

### Fixed
- The band layout is made of parameters now, so undo and automation cover it.
- Undo no longer records host automation and MIDI; a drag is one step.
- A/B is saved with the session, and undo starts afresh with it.
- S and M on the display were listen and on/off. They are solo and mute now.
- The gain reduction meter kept the last value of a band that was removed.
- Removing a band while it was working could click.
- Presets leave oversampling, the analyzer, MIDI learn and bypass alone.
- Threshold did nothing in Compress mode when Range was negative. The DSP ignored
  the Range sign, so a negative Range turned the band into a fixed boost. Range now
  works like Pro-MB: negative = downward, positive = upward compression/expansion.
- Expand mode attack and release were swapped (the gate opened at the release speed).
- Auto gain fully cancelled threshold changes; it now compensates half the
  full-scale reduction, so the threshold stays audible.
- Envelope timing now uses each band's real centre frequency instead of a fixed 1 kHz.

### Added
- **All** button: the Advanced plugins of every track in one window. Change, bypass, copy and load presets on any of them from here, and select several to move a control on all of them. See [All plugins in one window](https://github.com/straplocked/pfs-core/blob/main/docs/all-plugins.md)
- Presets can be switched by MIDI program change (VST3 and CLAP): turn it on in the preset menu. Presets saved in the category "Programs" make up your own numbered list
- 58 factory presets sorted by what you put them on: vocals, talk and comedy, drums, guitars, bass, keys and synths, jams, buses, mastering. Each has a hint that says what to adjust first
- User presets: save, overwrite and rename with your own categories; export one, all or the current settings to a single file; import by dragging files or folders onto the plugin
- The preset name shows when a setting has changed since loading, and is kept with the session
- A slope for each edge, split and unsnap, solo, mute, mid or side only,
  mid/side balance, adaptive attack and release, input level, input and output
  balance, a switch for lookahead, bypass as a host parameter.
- Exact gain curves with the sum of all bands, a gain scale of 3 to 30 dB, zoom,
  several bands selected at once, typed values, keys, a menu for each band.
- Band presets, settings for new bands and new instances, copy and paste,
  A/B copy, window sizes, analyzer resolution, speed, tilt, freeze and the
  spectrum of the sidechain.
- Track clashes: the Clashes button shows where this track and others with an
  Advanced plugin mask each other, marks it on the display, and adds a band there
  that turns this track down, all the time or only while the other one plays.
- Per-band threshold line on the display (drag it, Shift for fine) with the band's
  live detector level and a highlight while the band is working. The line wins
  over the band's gain dot unless you click right on the dot, and its label is a
  grab handle too.
- dBFS level scale on the right edge of the display (spectrum, band level and
  threshold), separate from the band gain scale on the left.
- Gain-change display shows upward boosts as well as cuts.
- DSP regression tests (`-DADVANCED_MB_BUILD_TESTS=ON`).

### Changed
- New bands start with adaptive timing on. Bands of older sessions keep it off.
- New bands start at ratio 4:1 and range -30 dB (threshold 0 dB) instead of 1:1 and
  0 dB, so dragging the threshold works straight away. The threshold label says
  when ratio or range is what's keeping a band idle.
- Range defaults to -30 dB. Old sessions and presets are migrated on load.

## [0.1.0] - 2026-02-12

### Added
- Initial release of Advanced MB multiband compressor
- Up to 6 bands with dynamic add/remove via spectrum display
- Linkwitz-Riley crossover filters (6/12/18/24/36/48 dB/oct)
- Per-band compress and expand modes
- Three processing modes: Dynamic Phase, Linear Phase, Minimum Phase
- Percentage-based attack/release (Pro-MB style)
- Per-band sidechain options (Band/Free/External)
- Interactive multiband spectrum display with draggable crossovers and thresholds
- Real-time spectrum analyzer (Pre/Post/Pre+Post)
- 15 factory presets across Mastering, Mixing, Creative, and Starting Points categories
- MIDI Learn support for all parameters
- A/B comparison
- Oversampling (1x/2x/4x)
- Dry/wet mix (0-200%)
- Plugin formats: VST3, AU, CLAP, Standalone
