/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <pfs_core/pfs_core.h>
#include "../../presets/PresetManager.h"
#include "../../presets/PresetMetadata.h"
#include "../LookAndFeel/ColourPalette.h"

namespace detail
{
    /** Constructed before the shared panel, which keeps a reference to it. */
    struct PresetBrowserStore
    {
        PresetMetadataStore ownedMetadataStore;
    };
}

/** Preset browser: the shared pfs::PresetBrowserPanel with this plugin's colours. */
class PresetBrowserPanel : private detail::PresetBrowserStore,
                           public pfs::PresetBrowserPanel<PresetManager>
{
public:
    explicit PresetBrowserPanel (PresetManager& pm)
        : pfs::PresetBrowserPanel<PresetManager> (pm, ownedMetadataStore, makeStyle())
    {
    }

private:
    static Style makeStyle()
    {
        Style s;
        s.background   = ColourPalette::background;
        s.bevelLight   = ColourPalette::bevelLight;
        s.textBright   = ColourPalette::textBright;
        s.textDim      = ColourPalette::textDim;
        s.selection    = ColourPalette::band1;
        s.favouriteOn  = juce::Colour (0xffff4466);
        s.favouriteOff = ColourPalette::textDim;
        s.outlinedHeart = true;
        return s;
    }
};
