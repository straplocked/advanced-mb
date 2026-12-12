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
 */
namespace StateMigration
{
    inline const juce::Identifier kVersionProperty { "rangeSemantics" };
    constexpr int kCurrentVersion = 2;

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

        stampCurrentVersion ( state );
    }
}
