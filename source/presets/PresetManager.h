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

#include <juce_audio_processors/juce_audio_processors.h>
#include "../dsp/BandManager.h"
#include "../parameters/ParameterIDs.h"
#include "../utils/Constants.h"
#include <functional>
#include <vector>

/**
 * @brief Manages factory and user presets for the multiband compressor.
 *
 * Presets are stored as XML files under a platform-specific "AdvancedMB"
 * application data directory.  Factory presets are compiled-in; user
 * presets live on disk and are rescanned on construction and after
 * save / delete operations.
 */
class PresetManager
{
public:
    struct Preset
    {
        juce::String name;
        juce::String category;
        bool isFactory = false;
        juce::File file;  // empty for factory presets
    };

    explicit PresetManager ( juce::AudioProcessorValueTreeState& apvts );

    void setBandManager ( BandManager* bm ) { bandManager = bm; }

    /** Runs changes so that they are one undo step (set by the processor). */
    void setUndoableChangeHandler ( std::function<void ( const std::function<void()>& )> h ) { undoableChange = std::move ( h ); }

    //==============================================================================
    // String-based navigation (legacy API)

    void savePreset ( const juce::String& name );
    void loadPreset ( const juce::String& name );
    void deletePreset ( const juce::String& name );

    juce::StringArray getPresetList() const;
    juce::String getCurrentPresetName() const;

    void loadNextPreset();
    void loadPreviousPreset();

    //==============================================================================
    // Index-based API (for PresetBrowserPanel)

    const std::vector<Preset>& getAllPresets() const { return presets; }
    std::vector<juce::String> getCategories() const;
    void applyPreset ( int presetIndex );
    bool saveCurrentAsPreset ( const juce::String& name, const juce::String& category = "User" );
    bool deleteUserPreset ( int presetIndex );
    bool exportPresetToJSON ( int presetIndex, const juce::File& file );
    bool importPresetFromJSON ( const juce::File& file );
    int getCurrentPresetIndex() const;

    //==============================================================================
    // Factory preset helpers

    juce::StringArray getFactoryCategories() const;
    juce::StringArray getFactoryPresetsInCategory ( const juce::String& category ) const;
    void loadFactoryPreset ( const juce::String& name );

    //==============================================================================
    // Listener interface

    struct Listener
    {
        virtual ~Listener() = default;
        virtual void presetChanged() = 0;
    };

    void addListener ( Listener* l )    { listeners.add ( l ); }
    void removeListener ( Listener* l ) { listeners.remove ( l ); }

    //==============================================================================
    // Directory access

    juce::File getUserPresetsDirectory() const;

    // Exposed for tests / host-independent preset files.
    void saveStateToFile ( const juce::File& file );
    bool loadStateFromFile ( const juce::File& file );

    //==============================================================================
    // Settings of the session or the screen (oversampling, analyzer, solo, bypass
    // and so on) are not part of a sound: presets and pasted settings leave them.

    static bool isGlobal ( const juce::String& parameterID );

    void copySettings() const;
    bool pasteSettings();

    /** Settings that new instances start with. */
    bool saveUserDefault() const;
    void clearUserDefault() const;
    bool hasUserDefault() const;
    void applyUserDefault();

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

private:
    juce::AudioProcessorValueTreeState& apvts;
    BandManager* bandManager = nullptr;

    std::vector<Preset> presets;
    juce::String currentPresetName { "Init" };

    juce::ListenerList<Listener> listeners;

    void rebuildPresetList();
    void applyFactoryPresetValues ( const juce::String& name );
    void notifyListeners();

    void asOneStep ( const std::function<void()>& change );
    void setParameter ( const juce::String& id, float value );
    void resetToDefaults ( bool withGlobals );
    juce::ValueTree currentState() const;
    bool applyState ( const juce::ValueTree& state, bool withGlobals );
    juce::File getUserDefaultFile() const;
    juce::File getBandPresetFile ( const juce::String& name ) const;

    std::function<void ( const std::function<void()>& )> undoableChange;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR ( PresetManager )
};
