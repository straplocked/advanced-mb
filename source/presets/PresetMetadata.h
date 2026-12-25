/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <pfs_core/pfs_core.h>

using PresetMetadataEntry = pfs::PresetMetadataEntry;

/** Preset favourites for this plugin (shared pfs::PresetMetadataStore, this plugin's file). */
class PresetMetadataStore : public pfs::PresetMetadataStore
{
public:
    PresetMetadataStore() : pfs::PresetMetadataStore (metadataFileForThisPlugin())
    {
        load();
    }

private:
    static juce::File metadataFileForThisPlugin()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
#if JUCE_MAC
                   .getChildFile ("Application Support")
#endif
                   .getChildFile ("AdvancedMB")
                   .getChildFile ("metadata.json");
    }
};
