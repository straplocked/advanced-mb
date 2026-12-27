/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "FactoryPresets.h"
#include "../parameters/ParameterIDs.h"

namespace
{

namespace Band = ParameterIDs::Band;
using Setting = std::pair<juce::String, float>;     // of a band: the end of the ID

struct BandSettings
{
    float from, to;     // Hz
    float threshold = -20, ratio = 4;
    float range = -30;  // most gain change. Compress: < 0 turns loud down, > 0 quiet up. Expand: < 0 turns quiet down, > 0 loud up
    float attack = 5, release = 100, knee = 6, gain = 0;
    bool adaptive = false;
    std::vector<Setting> more {};
};

std::vector<Setting> expand()   { return { { Band::mode, 1.0f } }; }
std::vector<Setting> external() { return { { Band::scExternal, 1.0f } }; }
std::vector<Setting> midOnly()  { return { { Band::msFocus, -100.0f } }; }
std::vector<Setting> sideOnly() { return { { Band::msFocus, 100.0f } }; }

std::vector<Setting> operator+ ( std::vector<Setting> a, const std::vector<Setting>& b )
{
    a.insert ( a.end(), b.begin(), b.end() );
    return a;
}

} // namespace

std::vector<pfs::Preset> FactoryPresets::getAll()
{
    std::vector<pfs::Preset> presets;
    auto add = [&presets] ( const char* name, const char* category, const char* hint, const std::vector<BandSettings>& bands,
                            float output = 0, float mix = 100 )
    {
        pfs::Preset preset { name, category, hint, true, {},
            { { ParameterIDs::Global::numBands, static_cast<float> ( bands.size() ) },
              { ParameterIDs::Global::globalOutput, output }, { ParameterIDs::Global::mix, mix } } };
        for ( int i = 0; i < static_cast<int> ( bands.size() ); ++i )
        {
            const auto& b = bands[static_cast<size_t> ( i )];
            const auto set = [&] ( const juce::String& suffix, float value ) { preset.values.emplace_back ( ParameterIDs::bandParam ( i, suffix ), value ); };
            set ( Band::used, 1 );
            set ( Band::loFreq, b.from );
            set ( Band::hiFreq, b.to );
            set ( Band::threshold, b.threshold );
            set ( Band::ratio, b.ratio );
            set ( Band::range, b.range );
            set ( Band::attack, b.attack );
            set ( Band::release, b.release );
            set ( Band::knee, b.knee );
            set ( Band::outputGain, b.gain );
            set ( Band::adaptive, b.adaptive ? 1.0f : 0.0f );
            for ( const auto& [suffix, value] : b.more )
                set ( suffix, value );
        }
        presets.push_back ( std::move ( preset ) );
    };

    add ( "Gentle Master", "Mastering", "For a finished mix. Lower the thresholds until each band moves by 1 to 3 dB.",
          { { .from = 20, .to = 200, .threshold = -18, .ratio = 2, .attack = 60, .release = 55, .knee = 12 },
            { .from = 200, .to = 3000, .threshold = -16, .ratio = 1.8f, .attack = 45, .release = 50, .knee = 10 },
            { .from = 3000, .to = 20000, .threshold = -14, .ratio = 1.5f, .attack = 30, .release = 40, .knee = 8 } } );
    add ( "Loud Master", "Mastering", "For a finished mix. Lower the thresholds until each band moves by 1 to 3 dB.",
          { { .from = 20, .to = 120, .threshold = -22, .attack = 70, .release = 50, .gain = 2 },
            { .from = 120, .to = 1200, .ratio = 3.5f, .attack = 55, .release = 45, .gain = 1.5f },
            { .from = 1200, .to = 6000, .threshold = -18, .ratio = 3, .attack = 40, .release = 40, .gain = 1 },
            { .from = 6000, .to = 20000, .threshold = -16, .ratio = 2.5f, .attack = 25, .release = 35, .gain = 0.5f } } );
    add ( "Broadcast", "Mastering", "For a finished mix. Lower the thresholds until each band moves by 1 to 3 dB.",
          { { .from = 20, .to = 80, .threshold = -24, .ratio = 6, .attack = 80, .release = 60 },
            { .from = 80, .to = 500, .threshold = -22, .attack = 60, .release = 50 },
            { .from = 500, .to = 2500, .ratio = 3.5f, .attack = 40, .release = 45 },
            { .from = 2500, .to = 8000, .threshold = -18, .ratio = 3, .attack = 25, .release = 40 },
            { .from = 8000, .to = 20000, .threshold = -16, .ratio = 2.5f, .attack = 15, .release = 35 } } );
    add ( "Vocal Polish", "Vocals", "Even body, a little more presence.",
          { { .from = 20, .to = 3000, .ratio = 3, .attack = 45, .release = 50, .knee = 8 },
            { .from = 3000, .to = 20000, .threshold = -18, .ratio = 2, .attack = 30, .release = 40, .gain = 1.5f } } );
    add ( "Bass Tightener", "Bass", "Firm lows, light touch above 250 Hz.",
          { { .from = 20, .to = 250, .threshold = -16, .ratio = 5, .attack = 75, .release = 55, .knee = 4 },
            { .from = 250, .to = 20000, .threshold = -12, .ratio = 1.5f, .attack = 40, .release = 45 } } );
    add ( "Drum Bus", "Drums", "Kick, shells and cymbals, each with its own band.",
          { { .from = 20, .to = 150, .attack = 80, .release = 55, .gain = 1 },
            { .from = 150, .to = 4000, .threshold = -18, .ratio = 3, .attack = 55, .release = 45 },
            { .from = 4000, .to = 20000, .threshold = -14, .ratio = 2, .attack = 20, .release = 35 } } );
    add ( "De-ess", "Vocals", "The top above 5.5 kHz comes down with every S.",
          { { .from = 20, .to = 5500, .threshold = 0, .ratio = 1 },
            { .from = 5500, .to = 20000, .threshold = -24, .ratio = 8, .range = -12, .attack = 10, .release = 25, .knee = 3 } } );
    add ( "Pumping Low End", "Creative", "Heavy lows that breathe.",
          { { .from = 20, .to = 200, .threshold = -30, .ratio = 10, .attack = 90, .release = 70, .gain = 4 },
            { .from = 200, .to = 20000, .threshold = 0, .ratio = 1 } } );
    add ( "Breathing", "Creative", "Three bands that swell after every hit.",
          { { .from = 20, .to = 300, .threshold = -26, .ratio = 8, .attack = 95, .release = 80 },
            { .from = 300, .to = 3000, .threshold = -28, .ratio = 6, .attack = 85, .release = 75 },
            { .from = 3000, .to = 20000, .threshold = -24, .ratio = 5, .attack = 70, .release = 65 } }, 0, 75 );
    add ( "Wide Stereo", "Creative", "Lows tied together, highs free on each side.",
          { { .from = 20, .to = 250, .threshold = -18, .attack = 65, .release = 50 },
            { .from = 250, .to = 4000, .threshold = -16, .ratio = 2.5f, .attack = 45, .release = 45, .more = { { Band::stereoLink, 50 } } },
            { .from = 4000, .to = 20000, .threshold = -14, .ratio = 2, .attack = 25, .release = 35, .more = { { Band::stereoLink, 0 } } } } );
    add ( "3-Band Basic", "Starting Points", "A blank three-band start. Drag the bands and set the thresholds.",
          { { .from = 20, .to = 200, .attack = 50, .release = 50 },
            { .from = 200, .to = 3000, .attack = 50, .release = 50 },
            { .from = 3000, .to = 20000, .attack = 50, .release = 50 } } );
    add ( "4-Band Rock", "Starting Points", "Four bands with sensible timing for a rock mix.",
          { { .from = 20, .to = 100, .threshold = -18, .attack = 70, .release = 55 },
            { .from = 100, .to = 1000, .threshold = -16, .ratio = 3, .attack = 50, .release = 50 },
            { .from = 1000, .to = 6000, .threshold = -14, .ratio = 2.5f, .attack = 35, .release = 40 },
            { .from = 6000, .to = 20000, .threshold = -12, .ratio = 2, .attack = 20, .release = 35 } } );
    add ( "5-Band Full Range", "Starting Points", "Five bands across the whole range.",
          { { .from = 20, .to = 80, .attack = 75, .release = 55 },
            { .from = 80, .to = 400, .ratio = 3.5f, .attack = 60, .release = 50 },
            { .from = 400, .to = 2500, .ratio = 3, .attack = 45, .release = 45 },
            { .from = 2500, .to = 8000, .ratio = 2.5f, .attack = 30, .release = 40 },
            { .from = 8000, .to = 20000, .ratio = 2, .attack = 15, .release = 35 } } );
    add ( "Guitar Leveler", "Guitars", "Even rhythm guitar from low strings to pick noise.",
          { { .from = 20, .to = 250, .threshold = -22, .attack = 65, .release = 50 },
            { .from = 250, .to = 3500, .threshold = -16, .ratio = 2.5f, .attack = 50, .release = 45, .knee = 10 },
            { .from = 3500, .to = 20000, .threshold = -14, .ratio = 2, .attack = 25, .release = 35 } } );
    add ( "Piano Glue", "Keys & Synths", "Gentle, for piano in a mix.",
          { { .from = 20, .to = 300, .threshold = -18, .ratio = 3, .attack = 60, .release = 55, .knee = 12 },
            { .from = 300, .to = 4000, .threshold = -16, .ratio = 2, .attack = 45, .release = 50, .knee = 10 },
            { .from = 4000, .to = 20000, .threshold = -14, .ratio = 1.5f, .attack = 30, .release = 40, .knee = 8 } } );

    //==========================================================================
    // Vocals
    add ( "Vocal Boom And Esses", "Vocals", "Two bands: one holds the boom of a close mic, one the S sounds. The middle stays untouched.",
          { { .from = 90, .to = 280, .threshold = -26, .ratio = 4, .range = -8, .attack = 10, .release = 120, .adaptive = true },
            { .from = 5500, .to = 11000, .threshold = -34, .ratio = 5, .range = -8, .attack = 0.5f, .release = 50, .knee = 4 } } );
    add ( "Vocal Harsh Notes", "Vocals", "Softens loud notes between 2 and 5 kHz; quiet singing keeps its bite.",
          { { .from = 2000, .to = 5000, .threshold = -30, .ratio = 4, .range = -7, .attack = 3, .release = 90, .adaptive = true } } );
    add ( "Vocal Quiet Air Up", "Vocals", "Lifts breath and detail when the voice is soft, not when it is loud.",
          { { .from = 7000, .to = 18000, .threshold = -36, .ratio = 2, .range = 6, .attack = 10, .release = 150, .adaptive = true } } );
    add ( "Vocal Four Bands Even", "Vocals", "The same tone from whisper to belt. Lower all thresholds together for more.",
          { { .from = 80, .to = 250, .threshold = -26, .ratio = 3, .range = -9, .attack = 12, .release = 150, .knee = 10, .adaptive = true },
            { .from = 250, .to = 1500, .threshold = -22, .ratio = 2.5f, .range = -9, .attack = 10, .release = 130, .knee = 10, .adaptive = true },
            { .from = 1500, .to = 5000, .threshold = -26, .ratio = 2.5f, .range = -8, .attack = 5, .release = 100, .knee = 10, .gain = 1, .adaptive = true },
            { .from = 5000, .to = 20000, .threshold = -32, .ratio = 3, .range = -8, .attack = 1, .release = 70, .knee = 6, .gain = 1, .adaptive = true } } );

    //==========================================================================
    // Drums
    add ( "E-Drums Tight", "Drums", "The stereo output of an electronic kit: short lows, controlled shell, softer cymbals.",
          { { .from = 20, .to = 110, .threshold = -20, .ratio = 4, .range = -9, .attack = 25, .release = 90, .gain = 1.5f },
            { .from = 180, .to = 600, .threshold = -24, .ratio = 3, .range = -6, .attack = 15, .release = 80 },
            { .from = 5000, .to = 20000, .threshold = -30, .ratio = 3, .range = -7, .attack = 2, .release = 120 } } );
    add ( "Drums More Hit", "Drums", "Pushes kick and stick up on every hit instead of holding them down.",
          { { .from = 45, .to = 120, .threshold = -26, .ratio = 2, .range = 5, .attack = 2, .release = 70, .more = expand() },
            { .from = 2000, .to = 6000, .threshold = -32, .ratio = 2, .range = 4, .attack = 0.5f, .release = 50, .more = expand() } } );
    add ( "Drums Cymbals Down", "Drums", "Turns down only the crashes and hats when they get loud.",
          { { .from = 4000, .to = 20000, .threshold = -36, .ratio = 4, .range = -10, .attack = 1, .release = 180 } } );
    add ( "Snare Without Hi-Hat", "Drums", "Turns the top down between the hits. Raise the threshold until the hat is gone.",
          { { .from = 4500, .to = 20000, .threshold = -28, .ratio = 4, .range = -15, .attack = 0.5f, .release = 90, .more = expand() } } );
    add ( "Kick Short Boom", "Drums", "Keeps the front of the kick and shortens the ring under 100 Hz.",
          { { .from = 20, .to = 100, .threshold = -24, .ratio = 5, .range = -10, .attack = 40, .release = 60 } } );

    //==========================================================================
    // Guitars
    add ( "Guitar Palm Mutes", "Guitars", "Holds the thump of muted strings; open chords stay full.",
          { { .from = 70, .to = 220, .threshold = -28, .ratio = 5, .range = -9, .attack = 6, .release = 90 } } );
    add ( "Guitar Harsh Bite", "Guitars", "For amps that hurt when you dig in.",
          { { .from = 2200, .to = 5500, .threshold = -30, .ratio = 4, .range = -7, .attack = 3, .release = 90, .adaptive = true } } );
    add ( "Acoustic Body And Strings", "Guitars", "Less boom from the body, even strings.",
          { { .from = 80, .to = 250, .threshold = -26, .ratio = 4, .range = -8, .attack = 15, .release = 150, .adaptive = true },
            { .from = 3000, .to = 9000, .threshold = -34, .ratio = 2.5f, .range = -5, .attack = 4, .release = 90, .gain = 1.5f, .adaptive = true } } );
    add ( "Guitars Make Room For Vocals", "Guitars", "Send the vocal to the sidechain input: only the centre between 1 and 4 kHz steps back.",
          { { .from = 1000, .to = 4000, .threshold = -40, .ratio = 4, .range = -5, .attack = 15, .release = 250, .more = external() + midOnly() } } );

    //==========================================================================
    // Bass
    add ( "Bass Low End Locked", "Bass", "Solid under 120 Hz, free above it.",
          { { .from = 20, .to = 120, .threshold = -26, .ratio = 6, .range = -12, .attack = 20, .release = 150, .knee = 8, .gain = 2, .adaptive = true } } );
    add ( "Bass Growl Forward", "Bass", "Brings up the mids when they fade, so every note speaks.",
          { { .from = 20, .to = 150, .threshold = -24, .ratio = 4, .range = -9, .attack = 20, .release = 140, .gain = 1, .adaptive = true },
            { .from = 600, .to = 2500, .threshold = -34, .ratio = 2, .range = 6, .attack = 10, .release = 120, .adaptive = true } } );
    add ( "Bass Gives Way To Kick", "Bass", "Send the kick to the sidechain input: only the lows duck.",
          { { .from = 20, .to = 120, .threshold = -36, .ratio = 6, .range = -8, .attack = 0.5f, .release = 90, .more = external() } } );

    //==========================================================================
    // Keys and synths
    add ( "Synth Lead Glare", "Keys & Synths", "Catches a resonant lead at 2 to 7 kHz.",
          { { .from = 2000, .to = 7000, .threshold = -30, .ratio = 5, .range = -9, .attack = 2, .release = 100 } } );
    add ( "Synth Pad Under Vocals", "Keys & Synths", "Send the vocal to the sidechain input: the pad opens up around the words.",
          { { .from = 800, .to = 5000, .threshold = -40, .ratio = 4, .range = -7, .attack = 20, .release = 350, .more = external() } } );
    add ( "Synth Bass Three Layers", "Keys & Synths", "Sub, body and buzz, each on its own leash.",
          { { .from = 20, .to = 100, .threshold = -22, .ratio = 6, .range = -12, .attack = 15, .release = 120, .gain = 1.5f },
            { .from = 100, .to = 800, .threshold = -24, .ratio = 3, .range = -8, .attack = 12, .release = 110 },
            { .from = 800, .to = 20000, .threshold = -30, .ratio = 3, .range = -8, .attack = 4, .release = 80, .gain = 1.5f } } );
    add ( "Synth Filter Sweep Safe", "Keys & Synths", "Wide sweeps stay at one level, from the bottom to the top.",
          { { .from = 20, .to = 300, .threshold = -22, .ratio = 4, .range = -10, .attack = 10, .release = 150 },
            { .from = 300, .to = 3000, .threshold = -22, .ratio = 4, .range = -10, .attack = 5, .release = 120 },
            { .from = 3000, .to = 20000, .threshold = -28, .ratio = 4, .range = -10, .attack = 2, .release = 90 } } );

    //==========================================================================
    // Buses
    add ( "Vocal Bus Smooth", "Buses", "All voices together: even low mids, soft esses.",
          { { .from = 150, .to = 500, .threshold = -24, .ratio = 2.5f, .range = -6, .attack = 15, .release = 180, .knee = 10, .adaptive = true },
            { .from = 5500, .to = 14000, .threshold = -34, .ratio = 4, .range = -6, .attack = 0.8f, .release = 60 } } );
    add ( "Synth Bus Three Synths", "Buses", "Stops several synths from piling up at 200 to 600 Hz.",
          { { .from = 200, .to = 600, .threshold = -26, .ratio = 3, .range = -6, .attack = 25, .release = 250, .knee = 10, .adaptive = true },
            { .from = 2500, .to = 8000, .threshold = -32, .ratio = 2.5f, .range = -5, .attack = 5, .release = 120, .knee = 8, .adaptive = true } } );
    add ( "Band Makes Room For Vocals", "Buses", "On everything but the vocal. Send the vocal to the sidechain input.",
          { { .from = 300, .to = 1200, .threshold = -38, .ratio = 3, .range = -2, .attack = 20, .release = 300, .more = external() + midOnly() },
            { .from = 1200, .to = 5000, .threshold = -40, .ratio = 4, .range = -4, .attack = 15, .release = 250, .more = external() + midOnly() } } );
    add ( "Mix Bus Low Mids", "Buses", "One slow band that keeps a busy mix from getting muddy.",
          { { .from = 150, .to = 500, .threshold = -24, .ratio = 2, .range = -4, .attack = 40, .release = 300, .knee = 12, .adaptive = true } } );

    //==========================================================================
    // Jams: a whole recording at once
    add ( "Jam Rough Mix", "Jams", "First stop for a jam: steady lows, less mud, softer cymbals.",
          { { .from = 20, .to = 120, .threshold = -22, .ratio = 3, .range = -8, .attack = 30, .release = 200, .knee = 8, .gain = 1, .adaptive = true },
            { .from = 120, .to = 600, .threshold = -24, .ratio = 2, .range = -5, .attack = 30, .release = 220, .knee = 10, .adaptive = true },
            { .from = 600, .to = 5000, .threshold = -22, .ratio = 2, .range = -5, .attack = 15, .release = 160, .knee = 10, .gain = 0.5f, .adaptive = true },
            { .from = 5000, .to = 20000, .threshold = -32, .ratio = 3, .range = -7, .attack = 3, .release = 140, .knee = 8, .adaptive = true } } );
    add ( "Jam Cymbal Wash", "Jams", "A loud kit in a small room: only the wash comes down.",
          { { .from = 3500, .to = 20000, .threshold = -36, .ratio = 4, .range = -9, .attack = 2, .release = 200, .knee = 8, .adaptive = true } } );
    add ( "Jam Boomy Room", "Jams", "Holds the note the room likes best. Move the band onto it.",
          { { .from = 80, .to = 200, .threshold = -26, .ratio = 5, .range = -9, .attack = 20, .release = 200, .adaptive = true } } );
    add ( "Jam Hear The Details", "Jams", "Lifts everything quiet in three bands. For finding ideas, not for the final mix.",
          { { .from = 60, .to = 300, .threshold = -26, .ratio = 2, .range = 6, .attack = 20, .release = 250 },
            { .from = 300, .to = 3000, .threshold = -26, .ratio = 2, .range = 9, .attack = 15, .release = 200 },
            { .from = 3000, .to = 16000, .threshold = -36, .ratio = 2, .range = 9, .attack = 10, .release = 180 } }, -4 );
    add ( "Jam Phone Recording", "Jams", "Fuller lows and calmer highs for a phone in the corner.",
          { { .from = 60, .to = 250, .threshold = -28, .ratio = 2, .range = 9, .attack = 25, .release = 250, .gain = 2 },
            { .from = 2000, .to = 6000, .threshold = -28, .ratio = 4, .range = -8, .attack = 3, .release = 120, .adaptive = true } } );

    //==========================================================================
    // Talk and comedy
    add ( "Talk Even", "Talk & Comedy", "Speech that stays clear when people turn their heads.",
          { { .from = 80, .to = 300, .threshold = -26, .ratio = 4, .range = -9, .attack = 10, .release = 150, .adaptive = true },
            { .from = 300, .to = 2500, .threshold = -24, .ratio = 3, .range = -9, .attack = 8, .release = 150, .gain = 1.5f, .adaptive = true },
            { .from = 2500, .to = 5500, .threshold = -34, .ratio = 2, .range = 5, .attack = 10, .release = 150, .adaptive = true },
            { .from = 5500, .to = 12000, .threshold = -34, .ratio = 5, .range = -8, .attack = 0.5f, .release = 60 } } );
    add ( "Comedy Quiet Room", "Talk & Comedy", "Turns the room down between lines, band by band. Raise the thresholds until it is quiet.",
          { { .from = 20, .to = 200, .threshold = -44, .ratio = 3, .range = -12, .attack = 2, .release = 250, .more = expand() },
            { .from = 200, .to = 3000, .threshold = -46, .ratio = 2.5f, .range = -10, .attack = 1, .release = 250, .more = expand() },
            { .from = 3000, .to = 20000, .threshold = -54, .ratio = 2.5f, .range = -12, .attack = 1, .release = 200, .more = expand() } } );
    add ( "Radio Host", "Talk & Comedy", "Dense, close and bright, like late-night radio.",
          { { .from = 60, .to = 220, .threshold = -30, .ratio = 5, .range = -14, .attack = 8, .release = 120, .gain = 5 },
            { .from = 220, .to = 2500, .threshold = -28, .ratio = 4, .range = -14, .attack = 5, .release = 100, .gain = 3 },
            { .from = 2500, .to = 16000, .threshold = -36, .ratio = 4, .range = -14, .attack = 1, .release = 70, .gain = 5 } }, -2 );

    //==========================================================================
    // Mastering
    add ( "Mastering Four Bands Soft", "Mastering", "Low ratios and small ranges: 1 to 2 dB per band.",
          { { .from = 20, .to = 100, .threshold = -22, .ratio = 1.8f, .range = -4, .attack = 40, .release = 250, .knee = 12, .adaptive = true },
            { .from = 100, .to = 800, .threshold = -22, .ratio = 1.5f, .range = -3, .attack = 30, .release = 220, .knee = 12, .adaptive = true },
            { .from = 800, .to = 6000, .threshold = -24, .ratio = 1.5f, .range = -3, .attack = 20, .release = 180, .knee = 12, .adaptive = true },
            { .from = 6000, .to = 20000, .threshold = -34, .ratio = 1.8f, .range = -3, .attack = 8, .release = 140, .knee = 12, .adaptive = true } } );
    add ( "Mastering Narrow Lows", "Mastering", "Turns down the sides of the lows only when they get loud.",
          { { .from = 20, .to = 150, .threshold = -40, .ratio = 4, .range = -12, .attack = 15, .release = 200, .more = sideOnly() } } );
    add ( "Mastering Jam Release", "Mastering", "A live-sounding jam: steady kick and bass, calm cymbals, everything else alive.",
          { { .from = 20, .to = 120, .threshold = -20, .ratio = 2.5f, .range = -6, .attack = 35, .release = 220, .knee = 10, .gain = 0.5f, .adaptive = true },
            { .from = 5000, .to = 20000, .threshold = -32, .ratio = 2, .range = -4, .attack = 4, .release = 150, .knee = 10, .adaptive = true } } );
    add ( "Mastering Wake Up Quiet Parts", "Mastering", "Lifts soft passages by a few dB and leaves the loud ones alone.",
          { { .from = 20, .to = 250, .threshold = -26, .ratio = 1.5f, .range = 3, .attack = 40, .release = 300, .knee = 12 },
            { .from = 250, .to = 4000, .threshold = -26, .ratio = 1.5f, .range = 4, .attack = 30, .release = 300, .knee = 12 },
            { .from = 4000, .to = 20000, .threshold = -36, .ratio = 1.5f, .range = 4, .attack = 20, .release = 250, .knee = 12 } } );

    //==========================================================================
    // Fixes
    add ( "Fix Hiss Between Notes", "Fixes", "The hiss fades when nobody plays. Raise the threshold until it does.",
          { { .from = 5000, .to = 20000, .threshold = -56, .ratio = 3, .range = -15, .attack = 1, .release = 250, .more = expand() } } );
    add ( "Fix Rumble When Quiet", "Fixes", "Turns down stage rumble unless a real low note plays.",
          { { .from = 20, .to = 90, .threshold = -44, .ratio = 3, .range = -18, .attack = 3, .release = 300, .more = expand() } } );
    add ( "Fix Harsh Moments", "Fixes", "Any track that hurts now and then.",
          { { .from = 2500, .to = 6000, .threshold = -30, .ratio = 5, .range = -8, .attack = 1, .release = 90, .adaptive = true } } );
    add ( "Fix Boomy Notes", "Fixes", "A few low notes jump out: this pushes them back.",
          { { .from = 70, .to = 250, .threshold = -26, .ratio = 5, .range = -9, .attack = 12, .release = 150, .adaptive = true } } );

    //==========================================================================
    // Creative
    add ( "Everything Up", "Creative", "The loud, hissing, modern sound: quiet details at full height. Lower Mix to taste.",
          { { .from = 20, .to = 120, .threshold = -20, .ratio = 4, .range = 12, .attack = 5, .release = 80 },
            { .from = 120, .to = 2500, .threshold = -22, .ratio = 4, .range = 15, .attack = 5, .release = 70 },
            { .from = 2500, .to = 20000, .threshold = -30, .ratio = 4, .range = 18, .attack = 2, .release = 60 } }, -8, 70 );
    add ( "Strobe Highs", "Creative", "Send a kick or a click to the sidechain input: the top chops in time.",
          { { .from = 1500, .to = 20000, .threshold = -40, .ratio = 100, .range = -30, .attack = 0.1f, .release = 60, .knee = 0, .more = external() } } );
    add ( "Only The Hits", "Creative", "Everything between the hits drops away in three bands.",
          { { .from = 20, .to = 150, .threshold = -22, .ratio = 4, .range = -24, .attack = 0.5f, .release = 60, .more = expand() },
            { .from = 150, .to = 3000, .threshold = -24, .ratio = 4, .range = -24, .attack = 0.5f, .release = 50, .more = expand() },
            { .from = 3000, .to = 20000, .threshold = -32, .ratio = 4, .range = -24, .attack = 0.3f, .release = 40, .more = expand() } } );

    return presets;
}
