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

#pragma once

#include <juce_core/juce_core.h>
#include <unordered_map>

/**
 * @brief Static database of help text strings for every control in the
 *        multiband compressor UI.
 *
 * Look-up is by component ID (the string set via setComponentID()).
 * The text is returned as a juce::String; an empty string means
 * no help entry exists for that ID.
 */
namespace HelpText
{

inline juce::String getHelpText ( const juce::String& componentID )
{
    static const std::unordered_map<std::string, const char*> database = {

        // =================================================================
        // Header / Toolbar
        // =================================================================
        { "header.prevPreset",   "Previous Preset \xe2\x80\x94 cycles backward through the preset list." },
        { "header.nextPreset",   "Next Preset \xe2\x80\x94 cycles forward through the preset list." },
        { "header.presetName",   "Current Preset \xe2\x80\x94 click to browse and select factory or user presets." },
        { "header.undo",         "Undo \xe2\x80\x94 reverses the last parameter change (Cmd/Ctrl+Z)." },
        { "header.redo",         "Redo \xe2\x80\x94 re-applies the last undone change (Cmd/Ctrl+Shift+Z)." },
        { "header.abToggle", "A/B Compare \xe2\x80\x94 switches between two sets of settings. Both are saved with the session." },
        { "header.abCopy", "Copy \xe2\x80\x94 copies what you hear to the other set of A/B." },
        { "header.savePreset", "Presets \xe2\x80\x94 save, rename, import and export presets, copy and paste settings, or choose what new instances start with. It can also let MIDI program changes load presets. You can also drop preset files on the window." },
        { "header.bypass", "Bypass \xe2\x80\x94 passes the input through, at the same delay. The host's own bypass works it, too." },
        { "header.view", "View \xe2\x80\x94 window sizes, and bigger text and controls." },
        { "header.all", "All plugins \xe2\x80\x94 the Advanced plugins of every track in one window. Change, bypass and copy any of them from here." },
        { "all.track", "Track \xe2\x80\x94 click to keep it at the top." },
        { "all.card", "Plugin \xe2\x80\x94 drag or click a value to change it, double-click for its default. Click the name to select it, with Shift or Cmd for several: the same control then moves on all of them. Double-click the name for a large view. The arrow has presets, copy, paste and undo." },
        { "all.filter", "Filter \xe2\x80\x94 only shows the tracks with this in their name." },
        { "all.kind", "Type \xe2\x80\x94 only shows one kind of plugin." },
        { "all.size", "Size \xe2\x80\x94 larger cards with more controls, or more of them at once. Pinching does the same." },
        { "all.close", "Close \xe2\x80\x94 back to this plugin. Esc does the same." },
        { "header.midiLearn",    "MIDI Learn \xe2\x80\x94 maps a MIDI controller to a control. Click, pick the control, then move the controller." },
        { "header.help",         "Help Overlay \xe2\x80\x94 toggles this contextual help layer. Hover over any control to see a description." },

        // =================================================================
        // Band controls (per-band, generic descriptions)
        // =================================================================
        { "band.threshold",      "Threshold \xe2\x80\x94 the band level where processing starts (-90 to 0 dBFS). It is the dashed line in the display (read it on the right-hand dBFS scale) and the solid bar is the band's level. Drag the line (Shift for fine control). The area between them lights up while the band is working." },
        { "band.ratio",          "Ratio \xe2\x80\x94 how aggressively the signal is compressed above the threshold. 2:1 halves the excess, \xe2\x88\x9e:1 is hard limiting (1:1 to 100:1)." },
        { "band.attack", "Attack \xe2\x80\x94 how quickly the gain follows once the signal crosses the threshold (0.01 to 500 ms). Low bands get longer times on their own." },
        { "band.release", "Release \xe2\x80\x94 how quickly the gain returns once the signal is back (1 to 5000 ms). Low bands get longer times on their own." },
        { "band.knee",           "Knee \xe2\x80\x94 how gradually compression transitions around the threshold. 0 dB = hard knee (abrupt), higher = softer transition (0 to 36 dB)." },
        { "band.range",          "Range \xe2\x80\x94 the most gain change this band may apply, and its direction. Negative = downward (normal compression, or gating in Expand). Positive = upward (lifts quiet parts in Compress, boosts peaks in Expand). 0 dB = off (-30 to +30 dB)." },
        { "band.outputGain", "Output \xe2\x80\x94 the level of this band after compression (-30 to +30 dB). Alt-drag also turns Mid / Side the other way." },
        { "band.msBalance", "Mid / Side \xe2\x80\x94 how much mid and side this band has at its output. To the left there is less side, to the right less mid. In the middle both stay." },
        { "band.lookahead", "Lookahead \xe2\x80\x94 lets this band react before a peak arrives (0 to 20 ms). The delay of the plugin is the same for all values; the Lookahead button at the bottom turns it off." },
        { "band.stereoLink", "Stereo Link \xe2\x80\x94 0% works on both channels separately, 100% turns both down together. Past 100%, only the mid or only the side is processed, up to M 100% or S 100%." },
        { "band.msFocus", "Mid or Side \xe2\x80\x94 which of the two is processed when Stereo Link goes past 100%." },
        { "band.stereoMode", "Stereo Mode \xe2\x80\x94 the two channels this band works on: left and right, or mid and side." },
        { "band.enabled", "On / Off \xe2\x80\x94 bypasses this band." },
        { "band.autoGain", "Auto \xe2\x80\x94 makes up for the level that compression takes away." },
        { "band.adaptive", "Adaptive \xe2\x80\x94 attack and release follow the music: quick for short peaks, slower for long ones." },
        { "band.preset", "Band presets \xe2\x80\x94 settings for one band, without its place in the spectrum. New bands can start with your own." },
        { "band.delete", "Delete \xe2\x80\x94 removes all selected bands (Delete key)." },
        { "band.mode",           "Band Mode \xe2\x80\x94 switches between Compress (downward compression) and Expand (upward expansion) for this band." },
        { "band.audition", "Listen \xe2\x80\x94 plays what this band reacts to. Hold it to listen only for a moment." },
        { "band.scMode", "Trigger \xe2\x80\x94 Band reacts to the band itself. Free reacts to a range of the spectrum that you pick with the bar next to it." },
        { "band.scRange", "Trigger range \xe2\x80\x94 what the band listens to in Free mode. Drag a handle, or between them to move both. The graph shows it at the bottom." },
        { "band.scExternal", "External \xe2\x80\x94 reacts to the sidechain input of the plugin instead of this track." },

        // =================================================================
        // Global controls
        // =================================================================
        { "bottom.processMode",  "Processing Mode \xe2\x80\x94 selects the crossover filter topology. Dynamic Phase only shifts phase where a band is working (transparent when idle), Linear Phase never shifts phase but adds latency, Minimum Phase is the classic zero-latency crossover." },
        { "bottom.oversample",   "Oversampling \xe2\x80\x94 processes at a higher sample rate for cleaner compression. Cuts aliasing from fast gain changes; costs CPU and a little latency (Off, 2x, 4x)." },
        { "bottom.analyzerMode", "Analyzer Mode \xe2\x80\x94 toggles the real-time FFT spectrum display. Off, Pre (input only), Post (output only), or Pre+Post (both overlaid)." },
        { "bottom.clashes",      "Track Clashes \xe2\x80\x94 shows where this track and others with an Advanced plugin get in each other's way, and offers bands and cuts that fix it." },
        { "bottom.globalOutput", "Output \xe2\x80\x94 the level after everything else (-30 to +30 dB)." },
        { "bottom.lookahead", "Lookahead \xe2\x80\x94 allows the bands to look ahead. Off removes that delay." },
        { "bottom.analyzerSettings", "Analyzer settings \xe2\x80\x94 resolution, speed, tilt, sidechain spectrum, freeze." },
        { "bottom.levels", "Levels \xe2\x80\x94 level and balance of the input and the output." },
        { "bottom.inputGain", "Input \xe2\x80\x94 the level before the bands (-30 to +30 dB)." },
        { "bottom.inputPan", "Input balance \xe2\x80\x94 turns down the left or the right input." },
        { "bottom.outputPan", "Output balance \xe2\x80\x94 turns down the left or the right output." },
        { "bottom.mix",          "Mix \xe2\x80\x94 blends the dry (unprocessed) and wet (compressed) signals for parallel compression. 100% = fully compressed, 0% = bypass (0 to 200%)." },

        // =================================================================
        // Metering / Display
        // =================================================================
        { "meter.input",         "Input Meter \xe2\x80\x94 shows the signal level entering the multiband compressor." },
        { "meter.output",        "Output Meter \xe2\x80\x94 shows the signal level after all processing and the global output gain." },
        { "meter.gr",            "Gain Reduction Meter \xe2\x80\x94 shows the amount of gain reduction applied by each band in real time." },
        { "display.spectrum", "Graph \xe2\x80\x94 click an empty place for a new band. Drag its dot up and down for level or sideways for frequency (Alt: both, Cmd/Ctrl: width), its edges, its threshold line or the edge of its range. Hover an edge for split, unsnap and slope. S and M are solo and mute (hold: only for a moment, Cmd/Ctrl: only this one). Drag over an empty place, or click with Cmd/Ctrl or Shift, to select several bands. Double-click a value to type it. The wheel changes the width. Drag the frequency scale to zoom. Right-click for more." },
    };

    auto it = database.find ( componentID.toStdString() );
    if ( it != database.end() )
        return juce::String::fromUTF8 ( it->second );

    return {};
}

} // namespace HelpText
