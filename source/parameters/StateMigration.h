/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_data_structures/juce_data_structures.h>
#include <cmath>

/**
 * Upgrades saved plugin state (sessions and presets) to the current
 * parameter semantics before it is handed to the APVTS.
 *
 * Version 2 (Dec 2026): the band Range sign now picks the direction, like
 * Pro-MB (negative = downward, positive = upward). Before that the DSP always
 * did downward processing, and a negative range in Compress mode turned the
 * band into a fixed boost that ignored the threshold. Old states are mapped
 * to the downward processing their author heard (or meant) by making every
 * band range negative.
 *
 * Version 3 (Dec 2026): Dynamic Phase became a real dynamic-phase mode (the
 * crossover's phase shift is only heard where a band changes the gain).
 * Before that, Dynamic Phase and Minimum Phase were the same plain crossover
 * sum. Old states that used Dynamic Phase are moved to Minimum Phase, which
 * is exactly what their author heard.
 *
 * Version 4 (Dec 2026): the band edges are parameters. Before that they were
 * kept in a "BandSlotMapping" child, and one slope (that of the first
 * crossover) counted for all of them.
 */
namespace StateMigration
{
    inline const juce::Identifier kVersionProperty { "rangeSemantics" };
    constexpr int kCurrentVersion = 4;

    inline void stampCurrentVersion ( juce::ValueTree& state )
    {
        state.setProperty ( kVersionProperty, kCurrentVersion, nullptr );
    }

    inline void migrate ( juce::ValueTree& state )
    {
        if ( ! state.isValid() )
            return;

        const int version = static_cast<int> ( state.getProperty ( kVersionProperty, 1 ) );

        if ( version < 2 )
        {
            for ( int i = 0; i < state.getNumChildren(); ++i )
            {
                auto child = state.getChild ( i );
                auto id = child.getProperty ( "id" ).toString();

                if ( id.startsWith ( "band" ) && id.endsWith ( "_range" ) && child.hasProperty ( "value" ) )
                {
                    const float v = static_cast<float> ( child.getProperty ( "value" ) );
                    child.setProperty ( "value", -std::abs ( v ), nullptr );
                }
            }
        }

        if ( version < 3 )
        {
            bool found = false;
            for ( int i = 0; i < state.getNumChildren(); ++i )
            {
                auto child = state.getChild ( i );
                if ( child.getProperty ( "id" ).toString() == "process_mode" )
                {
                    found = true;
                    if ( static_cast<int> ( child.getProperty ( "value", 0 ) ) == 0 )
                        child.setProperty ( "value", 2, nullptr ); // Dynamic -> Minimum Phase
                }

                // Oversampling did nothing before v3; keep old sessions sounding
                // (and delaying) exactly as they did by loading them at 1x.
                if ( child.getProperty ( "id" ).toString() == "oversample" )
                    child.setProperty ( "value", 0, nullptr );
            }

            if ( ! found )
            {
                // Missing means the old default (Dynamic Phase), i.e. what is now Minimum Phase.
                juce::ValueTree param ( "PARAM" );
                param.setProperty ( "id", "process_mode", nullptr );
                param.setProperty ( "value", 2, nullptr );
                state.appendChild ( param, nullptr );
            }
        }

        if ( version < 4 )
        {
            float slope = 3.0f;
            for ( const auto& child : state )
                if ( child.getProperty ( "id" ).toString() == "xover0_slope" )
                    slope = child.getProperty ( "value", slope );

            const auto set = [&state] ( const juce::String& id, float value )
            {
                auto param = state.getChildWithProperty ( "id", id );
                if ( ! param.isValid() )
                {
                    param = juce::ValueTree ( "PARAM" );
                    param.setProperty ( "id", id, nullptr );
                    state.appendChild ( param, nullptr );
                }
                param.setProperty ( "value", value, nullptr );
            };

            for ( const auto& band : state.getChildWithName ( "BandSlotMapping" ) )
            {
                const int slot = band.getProperty ( "slot", -1 );
                if ( slot < 0 )
                    continue;
                const auto prefix = "band" + juce::String ( slot );
                set ( prefix + "_used", 1.0f );
                set ( prefix + "_lo_freq", band.getProperty ( "leftFreq", 20.0f ) );
                set ( prefix + "_hi_freq", band.getProperty ( "rightFreq", 20000.0f ) );
                set ( prefix + "_lo_slope", slope );
                set ( prefix + "_hi_slope", slope );
            }
        }

        stampCurrentVersion ( state );
    }
}
