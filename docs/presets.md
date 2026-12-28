# Presets

Advanced MB comes with 58 factory presets in 12 categories, and keeps your own next to them.
Click the preset name for the browser: search, categories, favourites, and a hint per preset
that says what to adjust first. `[` and `]` step through the list.

## Your own presets

Everything is in the menu of the save button, and most of it also on a right-click in the browser.

| To | Do this |
|---|---|
| Save | **Save as...**, type a name, pick or type a category |
| Keep a change | **Save "name"**. Saving under a name you already used replaces that preset |
| Rename, delete | right-click the preset in the browser. A deleted preset goes to the trash |
| Share one | right-click, **Export "name"...**. **Export the current settings...** needs no saving first |
| Share or back up all | **Export all my presets...** puts them in one file |
| Import | drag files or folders onto the plugin window, or **Import presets...** |

Importing and exporting never change the sound that is playing. An imported preset never
overwrites one of yours: if the name is taken by a different sound it gets a number, and if
you already have the same sound it is skipped.

The same menu copies all settings to the clipboard, pastes them into another instance, and
makes them the start settings of new instances.

### Files

| Platform | Folder |
|---|---|
| macOS | `~/Library/Application Support/AdvancedMB/User Presets/` |
| Windows | `%APPDATA%/AdvancedMB/User Presets/` |
| Linux | `~/.config/AdvancedMB/User Presets/` |

Each preset is one XML file in the format of the plugin's state. Exported files are JSON and
hold one or many presets with their names and categories. Both can be imported, and so can
older files.

## What a preset changes

A preset sets everything about the sound; what it does not name goes back to its default.
Oversampling, the analyzer, MIDI learn and bypass stay as they are, and solo, mute and listen
are never switched on by a preset.


Presets for a single band are separate: they are in the right-click menu of a band.


## Factory presets

### Mastering (7)

| Preset | What it is for |
|---|---|
| Gentle Master | For a finished mix. Lower the thresholds until each band moves by 1 to 3 dB. |
| Loud Master | For a finished mix. Lower the thresholds until each band moves by 1 to 3 dB. |
| Broadcast | For a finished mix. Lower the thresholds until each band moves by 1 to 3 dB. |
| Mastering Four Bands Soft | Low ratios and small ranges: 1 to 2 dB per band. |
| Mastering Narrow Lows | Turns down the sides of the lows only when they get loud. |
| Mastering Jam Release | A live-sounding jam: steady kick and bass, calm cymbals, everything else alive. |
| Mastering Wake Up Quiet Parts | Lifts soft passages by a few dB and leaves the loud ones alone. |

### Vocals (6)

| Preset | What it is for |
|---|---|
| Vocal Polish | Even body, a little more presence. |
| De-ess | The top above 5.5 kHz comes down with every S. |
| Vocal Boom And Esses | Two bands: one holds the boom of a close mic, one the S sounds. The middle stays untouched. |
| Vocal Harsh Notes | Softens loud notes between 2 and 5 kHz; quiet singing keeps its bite. |
| Vocal Quiet Air Up | Lifts breath and detail when the voice is soft, not when it is loud. |
| Vocal Four Bands Even | The same tone from whisper to belt. Lower all thresholds together for more. |

### Bass (4)

| Preset | What it is for |
|---|---|
| Bass Tightener | Firm lows, light touch above 250 Hz. |
| Bass Low End Locked | Solid under 120 Hz, free above it. |
| Bass Growl Forward | Brings up the mids when they fade, so every note speaks. |
| Bass Gives Way To Kick | Send the kick to the sidechain input: only the lows duck. |

### Drums (6)

| Preset | What it is for |
|---|---|
| Drum Bus | Kick, shells and cymbals, each with its own band. |
| E-Drums Tight | The stereo output of an electronic kit: short lows, controlled shell, softer cymbals. |
| Drums More Hit | Pushes kick and stick up on every hit instead of holding them down. |
| Drums Cymbals Down | Turns down only the crashes and hats when they get loud. |
| Snare Without Hi-Hat | Turns the top down between the hits. Raise the threshold until the hat is gone. |
| Kick Short Boom | Keeps the front of the kick and shortens the ring under 100 Hz. |

### Creative (6)

| Preset | What it is for |
|---|---|
| Pumping Low End | Heavy lows that breathe. |
| Breathing | Three bands that swell after every hit. |
| Wide Stereo | Lows tied together, highs free on each side. |
| Everything Up | The loud, hissing, modern sound: quiet details at full height. Lower Mix to taste. |
| Strobe Highs | Send a kick or a click to the sidechain input: the top chops in time. |
| Only The Hits | Everything between the hits drops away in three bands. |

### Starting Points (3)

| Preset | What it is for |
|---|---|
| 3-Band Basic | A blank three-band start. Drag the bands and set the thresholds. |
| 4-Band Rock | Four bands with sensible timing for a rock mix. |
| 5-Band Full Range | Five bands across the whole range. |

### Guitars (5)

| Preset | What it is for |
|---|---|
| Guitar Leveler | Even rhythm guitar from low strings to pick noise. |
| Guitar Palm Mutes | Holds the thump of muted strings; open chords stay full. |
| Guitar Harsh Bite | For amps that hurt when you dig in. |
| Acoustic Body And Strings | Less boom from the body, even strings. |
| Guitars Make Room For Vocals | Send the vocal to the sidechain input: only the centre between 1 and 4 kHz steps back. |

### Keys & Synths (5)

| Preset | What it is for |
|---|---|
| Piano Glue | Gentle, for piano in a mix. |
| Synth Lead Glare | Catches a resonant lead at 2 to 7 kHz. |
| Synth Pad Under Vocals | Send the vocal to the sidechain input: the pad opens up around the words. |
| Synth Bass Three Layers | Sub, body and buzz, each on its own leash. |
| Synth Filter Sweep Safe | Wide sweeps stay at one level, from the bottom to the top. |

### Buses (4)

| Preset | What it is for |
|---|---|
| Vocal Bus Smooth | All voices together: even low mids, soft esses. |
| Synth Bus Three Synths | Stops several synths from piling up at 200 to 600 Hz. |
| Band Makes Room For Vocals | On everything but the vocal. Send the vocal to the sidechain input. |
| Mix Bus Low Mids | One slow band that keeps a busy mix from getting muddy. |

### Jams (5)

| Preset | What it is for |
|---|---|
| Jam Rough Mix | First stop for a jam: steady lows, less mud, softer cymbals. |
| Jam Cymbal Wash | A loud kit in a small room: only the wash comes down. |
| Jam Boomy Room | Holds the note the room likes best. Move the band onto it. |
| Jam Hear The Details | Lifts everything quiet in three bands. For finding ideas, not for the final mix. |
| Jam Phone Recording | Fuller lows and calmer highs for a phone in the corner. |

### Talk & Comedy (3)

| Preset | What it is for |
|---|---|
| Talk Even | Speech that stays clear when people turn their heads. |
| Comedy Quiet Room | Turns the room down between lines, band by band. Raise the thresholds until it is quiet. |
| Radio Host | Dense, close and bright, like late-night radio. |

### Fixes (4)

| Preset | What it is for |
|---|---|
| Fix Hiss Between Notes | The hiss fades when nobody plays. Raise the threshold until it does. |
| Fix Rumble When Quiet | Turns down stage rumble unless a real low note plays. |
| Fix Harsh Moments | Any track that hurts now and then. |
| Fix Boomy Notes | A few low notes jump out: this pushes them back. |

## Switching presets by MIDI

Choose *Load presets by MIDI program change* in the preset menu. The preset browser then shows a number next to each preset that has one, and a MIDI program
change loads it. In Live, that is **Pgm** in a MIDI clip.

- Without your own list, programs 1 to 128 are the first 128 presets, factory presets first.
- To choose what is where, save presets in a category called `Programs`. Program 1 is then the
  first of them by name, so names such as `1 Intro` and `2 Verse` fix the order.
- The change comes a few milliseconds after the message, not on the exact sample, and it is one
  undo step. Bank select is not used.
- It works in VST3 and CLAP. Hosts do not send MIDI to the AU version, because it is registered as
  a plain audio effect. In VST3 the program is a parameter, so sending the same program twice in a
  row does nothing the second time.

## Adding a factory preset

Add it to `source/presets/FactoryPresets.cpp` with a name, a category and a hint, and only the
settings that differ from the defaults:

```cpp
add ( "Bass Tightener", "Bass", "Firm lows, light touch above 250 Hz.",
      { { .from = 20, .to = 250, .threshold = -16, .ratio = 5, .attack = 75, .release = 55, .knee = 4 },
        { .from = 250, .to = 20000, .threshold = -12, .ratio = 1.5f, .attack = 40, .release = 45 } } );
```

MIDI program changes pick a preset by its position, so add new ones at the end.

The tests load every factory preset, check that its values are in range and that it survives
saving and loading, and measure how much louder or quieter it makes a signal.
`PFS_LIST_PRESETS=1` prints those level changes.

## Code

`PresetManager` derives from `pfs::PresetLibrary` in `libs/pfs-core`, which does the files,
lists, import and export for all plugins. The plugin only says which parameters belong to the
instance (`isGlobal`) and how old states are upgraded. The menu is `pfs::PresetActions`, the
browser `pfs::PresetBrowserPanel`.
