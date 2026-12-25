/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <juce_core/juce_core.h>
#include <cmath>
#include <optional>

namespace FrequencyUtils
{
    inline float midiNoteToFrequency (int note)
    {
        return 440.0f * std::pow (2.0f, (note - 69) / 12.0f);
    }

    inline int frequencyToMidiNote (float freq)
    {
        return juce::roundToInt (69.0f + 12.0f * std::log2 (freq / 440.0f));
    }

    inline juce::String midiNoteToName (int note)
    {
        static const char* noteNames[] = {
            "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
        };
        int octave = (note / 12) - 1;
        int nameIndex = note % 12;
        return juce::String (noteNames[nameIndex]) + juce::String (octave);
    }

    inline juce::String frequencyToNoteName (float freq)
    {
        int note = frequencyToMidiNote (freq);
        return midiNoteToName (note);
    }

    /** What someone may type for a frequency: "250", "1.2k", "3 kHz", or a note
        with optional cents ("A4", "C#3+13"). Relative: "2x", "50%". */
    inline std::optional<float> parseFrequency (const juce::String& input, float current)
    {
        const auto text = input.trim().toLowerCase().removeCharacters (" ");
        if (text.isEmpty())
            return {};

        if (juce::String ("abcdefg").containsChar (text[0]))
        {
            constexpr int semitones[] = { 9, 11, 0, 2, 4, 5, 7 };   // a..g
            int note = semitones[text[0] - 'a'], at = 1;
            if (text[at] == '#')      { ++note; ++at; }
            else if (text[at] == 'b') { --note; ++at; }

            const auto rest = text.substring (at);
            const int sign = rest.indexOfAnyOf ("+-", 1);
            const auto octave = sign > 0 ? rest.substring (0, sign) : rest;
            if (octave.isEmpty() || ! octave.containsOnly ("-0123456789"))
                return {};
            const float cents = sign > 0 ? rest.substring (sign).getFloatValue() : 0.0f;
            return midiNoteToFrequency (note + 12 * (octave.getIntValue() + 1)) * std::exp2 (cents / 1200.0f);
        }

        if (! text.containsAnyOf ("0123456789"))
            return {};
        const float number = text.getFloatValue();
        if (text.endsWithChar ('x'))  return current * number;
        if (text.endsWithChar ('%'))  return current * number * 0.01f;
        return text.containsChar ('k') ? number * 1000.0f : number;
    }

    inline juce::String formatFrequency (float freq)
    {
        if (freq < 100.0f)
            return juce::String (freq, 1) + " Hz";
        if (freq < 999.5f)
            return juce::String (juce::roundToInt (freq)) + " Hz";
        if (freq < 10000.0f)
            return juce::String (freq / 1000.0f, 2) + " kHz";
        return juce::String (freq / 1000.0f, 1) + " kHz";
    }
}
