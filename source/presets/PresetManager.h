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

#include <pfs_core/pfs_core.h>
#include "../dsp/BandManager.h"

/** The presets of this plugin. Everything about files and lists is in pfs::PresetLibrary. */
class PresetManager : public pfs::PresetLibrary
{
public:
    explicit PresetManager ( juce::AudioProcessorValueTreeState& );

    void setBandManager ( BandManager* bm ) { bandManager = bm; }

    //==============================================================================
    // Presets for one band: everything but its place in the spectrum. The one
    // called "Default" is what new bands start with.

    static constexpr const char* kDefaultBandPreset = "Default";

    juce::StringArray getBandPresets() const;
    bool saveBandPreset ( int slot, const juce::String& name ) const;
    bool applyBandPreset ( int slot, const juce::String& name );
    void deleteBandPreset ( const juce::String& name ) const;

    /** Copies the settings of one band to another. */
    void copyBand ( int fromSlot, int toSlot );

protected:
    bool isGlobal ( const juce::String& id ) const override;
    bool isMonitoring ( const juce::String& id ) const override;
    void upgrade ( juce::ValueTree& ) const override;
    void asOneStep ( const std::function<void()>& change ) override;

private:
    void setParameter ( const juce::String& id, float value );
    juce::File getBandPresetFile ( const juce::String& name ) const;

    BandManager* bandManager = nullptr;
};
