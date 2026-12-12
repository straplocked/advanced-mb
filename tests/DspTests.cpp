/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Regression tests for band threshold / range behaviour.
 */
#include "dsp/BandCompressorCore.h"
#include "parameters/StateMigration.h"
#include <cmath>
#include <cstdio>

namespace
{
    int failures = 0;

    void check ( bool ok, const char* what, float value )
    {
        std::printf ( "%s  %-62s (%.2f dB)\n", ok ? "PASS" : "FAIL", what, value );
        if ( ! ok )
            ++failures;
    }

    // Steady-state level change (dB) of a 1 kHz stereo sine through one band.
    float levelChange ( float sineDB, float threshold, float range, bool expand, bool autoGain = false )
    {
        constexpr double sr = 48000.0;
        constexpr int block = 512;

        BandCompressorCore core;
        core.prepare ( sr, block );

        BandCompressorParameters p;
        p.threshold = threshold;
        p.range = range;
        p.ratio = 4.0f;
        p.knee = 6.0f;
        p.attackMs = 5.0f;
        p.releaseMs = 100.0f;
        p.expandMode = expand;
        p.autoGain = autoGain;
        core.updateParameters ( p );

        const float amp = std::pow ( 10.0f, sineDB / 20.0f );
        juce::AudioBuffer<float> buf ( 2, block );
        double in = 0.0, out = 0.0;
        long n = 0;

        for ( int b = 0; b < 200; ++b )
        {
            for ( int i = 0; i < block; ++i )
            {
                float x = amp * (float) std::sin ( 2.0 * juce::MathConstants<double>::pi * 1000.0 * (double) n / sr );
                buf.setSample ( 0, i, x );
                buf.setSample ( 1, i, x );
                if ( b >= 100 )
                    in += (double) x * x;
                ++n;
            }

            core.process ( buf );

            if ( b >= 100 )
                for ( int i = 0; i < block; ++i )
                    out += (double) buf.getSample ( 0, i ) * buf.getSample ( 0, i );
        }

        return (float) ( 10.0 * std::log10 ( out / in ) );
    }
}

int main()
{
    // Downward compression: threshold must change the result.
    float t0  = levelChange ( -6.0f,   0.0f, -30.0f, false );
    float t20 = levelChange ( -6.0f, -20.0f, -30.0f, false );
    float t40 = levelChange ( -6.0f, -40.0f, -30.0f, false );
    check ( std::abs ( t0 ) < 1.0f, "comp, range -30, threshold above signal: ~no change", t0 );
    check ( t20 < -8.0f, "comp, range -30, threshold -20: clear gain reduction", t20 );
    check ( t40 < t20 - 8.0f, "comp, lower threshold => more reduction", t40 );

    // The original bug: negative range in Compress gave a fixed boost.
    float bug = levelChange ( -6.0f, -40.0f, -10.0f, false );
    check ( bug < -9.0f && bug > -10.5f, "comp, range -10: reduction capped at 10 dB (was +10 boost)", bug );

    // Auto gain must not cancel the threshold out.
    float ag20 = levelChange ( -6.0f, -20.0f, -30.0f, false, true );
    float ag40 = levelChange ( -6.0f, -40.0f, -30.0f, false, true );
    check ( ag40 < ag20 - 3.0f, "auto gain on: threshold still audible", ag40 - ag20 );

    // Upward compression (positive range).
    float up = levelChange ( -40.0f, -20.0f, 12.0f, false );
    check ( up > 11.0f && up < 12.5f, "comp, range +12: quiet signal lifted, capped at 12 dB", up );
    float upAbove = levelChange ( -6.0f, -20.0f, 12.0f, false );
    check ( std::abs ( upAbove ) < 0.5f, "comp, range +12: loud signal untouched", upAbove );

    // Expansion.
    float gate = levelChange ( -40.0f, -20.0f, -30.0f, true );
    check ( gate < -25.0f, "expand, range -30: signal below threshold gated", gate );
    float upExp = levelChange ( -10.0f, -20.0f, 6.0f, true );
    check ( upExp > 5.0f && upExp < 6.5f, "expand, range +6: signal above threshold boosted", upExp );

    // Range 0 = off.
    float off = levelChange ( -6.0f, -40.0f, 0.0f, false );
    check ( std::abs ( off ) < 0.1f, "range 0: band does nothing", off );

    // Old saved state migrates to downward processing.
    juce::ValueTree state ( "AdvancedMBState" );
    juce::ValueTree param ( "PARAM" );
    param.setProperty ( "id", "band0_range", nullptr );
    param.setProperty ( "value", 30.0f, nullptr );
    state.appendChild ( param, nullptr );
    StateMigration::migrate ( state );
    float migrated = (float) state.getChild ( 0 ).getProperty ( "value" );
    check ( migrated == -30.0f, "v1 state: range +30 migrates to -30", migrated );
    StateMigration::migrate ( state );
    migrated = (float) state.getChild ( 0 ).getProperty ( "value" );
    check ( migrated == -30.0f, "v2 state: migration is not applied twice", migrated );

    std::printf ( "\n%d failure(s)\n", failures );
    return failures == 0 ? 0 : 1;
}
