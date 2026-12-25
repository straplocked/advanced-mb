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

#include "PresetManager.h"
#include "FactoryPresets.h"
#include "../parameters/StateMigration.h"
#include <juce_gui_basics/juce_gui_basics.h>

//==============================================================================
PresetManager::PresetManager ( juce::AudioProcessorValueTreeState& vts )
    : apvts ( vts )
{
    rebuildPresetList();
}

//==============================================================================
// Directory helpers
//==============================================================================

juce::File PresetManager::getUserPresetsDirectory() const
{
    auto appData = juce::File::getSpecialLocation (
        juce::File::userApplicationDataDirectory );

#if JUCE_MAC
    auto dir = appData.getChildFile ( "Application Support" )
                      .getChildFile ( "AdvancedMB" )
                      .getChildFile ( "User Presets" );
#else
    auto dir = appData.getChildFile ( "AdvancedMB" )
                      .getChildFile ( "User Presets" );
#endif
    return dir;
}

//==============================================================================
// Preset list management
//==============================================================================

void PresetManager::rebuildPresetList()
{
    presets.clear();

    // Factory presets
    for ( auto& fp : FactoryPresets::getAll() )
    {
        Preset p;
        p.name = fp.name;
        p.category = fp.category;
        p.isFactory = true;
        presets.push_back ( p );
    }

    // User presets from disk
    auto dir = getUserPresetsDirectory();
    if ( dir.isDirectory() )
    {
        for ( auto& file : dir.findChildFiles ( juce::File::findFiles, false, "*.xml" ) )
        {
            auto name = file.getFileNameWithoutExtension();

            // Don't duplicate factory preset names
            bool duplicate = false;
            for ( auto& existing : presets )
                if ( existing.name == name ) { duplicate = true; break; }

            if ( ! duplicate )
            {
                Preset p;
                p.name = name;
                p.category = "User";
                p.isFactory = false;
                p.file = file;
                presets.push_back ( p );
            }
        }
    }
}

juce::StringArray PresetManager::getPresetList() const
{
    juce::StringArray list;
    for ( auto& p : presets )
        list.add ( p.name );
    return list;
}

juce::String PresetManager::getCurrentPresetName() const
{
    return currentPresetName;
}

//==============================================================================
// Save / Load / Delete (string-based legacy API)
//==============================================================================

void PresetManager::savePreset ( const juce::String& name )
{
    if ( name.isEmpty() )
        return;

    auto dir = getUserPresetsDirectory();
    dir.createDirectory();

    auto safeName = juce::File::createLegalFileName ( name );
    auto file = dir.getChildFile ( safeName + ".xml" );

    saveStateToFile ( file );

    currentPresetName = name;
    rebuildPresetList();
    notifyListeners();
}

void PresetManager::loadPreset ( const juce::String& name )
{
    if ( name.isEmpty() )
        return;

    // Check factory presets first
    for ( auto& fp : FactoryPresets::getAll() )
    {
        if ( fp.name == name )
        {
            applyFactoryPresetValues ( name );
            currentPresetName = name;
            notifyListeners();
            return;
        }
    }

    // Try user preset file
    auto dir = getUserPresetsDirectory();
    auto safeName = juce::File::createLegalFileName ( name );
    auto file = dir.getChildFile ( safeName + ".xml" );

    if ( file.existsAsFile() && loadStateFromFile ( file ) )
    {
        currentPresetName = name;
        notifyListeners();
    }
}

void PresetManager::deletePreset ( const juce::String& name )
{
    if ( name.isEmpty() )
        return;

    // Only allow deleting user presets (not factory ones)
    for ( auto& fp : FactoryPresets::getAll() )
        if ( fp.name == name )
            return;

    auto dir = getUserPresetsDirectory();
    auto safeName = juce::File::createLegalFileName ( name );
    auto file = dir.getChildFile ( safeName + ".xml" );

    if ( file.existsAsFile() )
        file.deleteFile();

    if ( currentPresetName == name )
        currentPresetName = "Init";

    rebuildPresetList();
    notifyListeners();
}

//==============================================================================
// Navigation
//==============================================================================

void PresetManager::loadNextPreset()
{
    if ( presets.empty() )
        return;

    int idx = getCurrentPresetIndex();
    int next = ( idx + 1 ) % static_cast<int> ( presets.size() );
    applyPreset ( next );
}

void PresetManager::loadPreviousPreset()
{
    if ( presets.empty() )
        return;

    int idx = getCurrentPresetIndex();
    int prev = idx - 1;
    if ( prev < 0 )
        prev = static_cast<int> ( presets.size() ) - 1;
    applyPreset ( prev );
}

//==============================================================================
// Index-based API
//==============================================================================

std::vector<juce::String> PresetManager::getCategories() const
{
    std::vector<juce::String> cats;
    for ( auto& p : presets )
    {
        bool found = false;
        for ( auto& c : cats )
            if ( c == p.category ) { found = true; break; }
        if ( ! found )
            cats.push_back ( p.category );
    }
    return cats;
}

void PresetManager::applyPreset ( int presetIndex )
{
    if ( presetIndex < 0 || presetIndex >= static_cast<int> ( presets.size() ) )
        return;

    auto& preset = presets[static_cast<size_t> ( presetIndex )];
    loadPreset ( preset.name );
}

bool PresetManager::saveCurrentAsPreset ( const juce::String& name, const juce::String& )
{
    if ( name.isEmpty() )
        return false;

    savePreset ( name );
    return true;
}

bool PresetManager::deleteUserPreset ( int presetIndex )
{
    if ( presetIndex < 0 || presetIndex >= static_cast<int> ( presets.size() ) )
        return false;

    auto& preset = presets[static_cast<size_t> ( presetIndex )];
    if ( preset.isFactory )
        return false;

    deletePreset ( preset.name );
    return true;
}

bool PresetManager::exportPresetToJSON ( int presetIndex, const juce::File& file )
{
    if ( presetIndex < 0 || presetIndex >= static_cast<int> ( presets.size() ) )
        return false;

    // Apply preset first so state is current
    applyPreset ( presetIndex );

    auto xml = currentState().createXml();
    if ( xml == nullptr )
        return false;

    juce::DynamicObject::Ptr obj = new juce::DynamicObject();
    obj->setProperty ( "name", presets[static_cast<size_t> ( presetIndex )].name );
    obj->setProperty ( "category", presets[static_cast<size_t> ( presetIndex )].category );
    obj->setProperty ( "state", xml->toString() );

    file.replaceWithText ( juce::JSON::toString ( juce::var ( obj.get() ) ) );
    return true;
}

bool PresetManager::importPresetFromJSON ( const juce::File& file )
{
    auto json = juce::JSON::parse ( file.loadFileAsString() );
    if ( ! json.isObject() )
        return false;

    auto* obj = json.getDynamicObject();
    if ( obj == nullptr )
        return false;

    auto name = obj->getProperty ( "name" ).toString();
    auto stateStr = obj->getProperty ( "state" ).toString();

    if ( name.isEmpty() || stateStr.isEmpty() )
        return false;

    auto xml = juce::XmlDocument::parse ( stateStr );
    if ( xml == nullptr )
        return false;

    auto newState = juce::ValueTree::fromXml ( *xml );
    if ( ! newState.isValid() )
        return false;

    // Save as a user preset file
    auto dir = getUserPresetsDirectory();
    dir.createDirectory();

    auto safeName = juce::File::createLegalFileName ( name );
    auto presetFile = dir.getChildFile ( safeName + ".xml" );

    juce::XmlElement wrapper ( "AdvancedMBPreset" );
    wrapper.setAttribute ( "name", name );
    wrapper.addChildElement ( new juce::XmlElement ( *xml ) );
    wrapper.getChildElement ( 0 )->setTagName ( "ParameterState" );
    wrapper.writeTo ( presetFile );

    rebuildPresetList();
    notifyListeners();
    return true;
}

int PresetManager::getCurrentPresetIndex() const
{
    for ( int i = 0; i < static_cast<int> ( presets.size() ); ++i )
        if ( presets[static_cast<size_t> ( i )].name == currentPresetName )
            return i;
    return 0;
}

//==============================================================================
// Factory preset helpers
//==============================================================================

juce::StringArray PresetManager::getFactoryCategories() const
{
    juce::StringArray cats;
    for ( auto& fp : FactoryPresets::getAll() )
        if ( ! cats.contains ( fp.category ) )
            cats.add ( fp.category );
    return cats;
}

juce::StringArray PresetManager::getFactoryPresetsInCategory ( const juce::String& category ) const
{
    juce::StringArray result;
    for ( auto& fp : FactoryPresets::getAll() )
        if ( fp.category == category )
            result.add ( fp.name );
    return result;
}

void PresetManager::loadFactoryPreset ( const juce::String& name )
{
    loadPreset ( name );
}

//==============================================================================
// State serialisation
//==============================================================================

void PresetManager::saveStateToFile ( const juce::File& file )
{
    auto paramXml = currentState().createXml();
    if ( paramXml == nullptr )
        return;

    juce::XmlElement wrapper ( "AdvancedMBPreset" );
    wrapper.setAttribute ( "name", currentPresetName );
    wrapper.addChildElement ( new juce::XmlElement ( *paramXml ) );
    wrapper.getChildElement ( 0 )->setTagName ( "ParameterState" );

    wrapper.writeTo ( file );
}

bool PresetManager::loadStateFromFile ( const juce::File& file )
{
    auto xml = juce::XmlDocument::parse ( file );
    if ( xml == nullptr )
        return false;

    // "ParameterState" in a wrapper, or the bare state (older files)
    const auto* settings = xml->hasTagName ( "AdvancedMBPreset" ) ? xml->getChildByName ( "ParameterState" ) : xml.get();
    bool applied = false;
    if ( settings != nullptr )
        asOneStep ( [&] { applied = applyState ( juce::ValueTree::fromXml ( *settings ), false ); } );
    return applied;
}

void PresetManager::applyFactoryPresetValues ( const juce::String& name )
{
    for ( auto& fp : FactoryPresets::getAll() )
    {
        if ( fp.name != name )
            continue;

        asOneStep ( [&]
        {
            // Factory presets only list the values they care about: start from
            // defaults so nothing leaks in from the previous state (e.g. an
            // auditioned band, sidechain routing or lookahead).
            resetToDefaults ( false );
            for ( auto& [paramID, value] : fp.values )
                setParameter ( paramID, value );

            // They describe their layout with the band count and the crossover
            // frequencies; turn that into adjacent bands in slots 0..n-1.
            if ( bandManager != nullptr )
            {
                const auto value = [this] ( const juce::String& id ) { return apvts.getRawParameterValue ( id )->load(); };
                std::array<float, Constants::kMaxCrossovers> freqs {};
                for ( int i = 0; i < Constants::kMaxCrossovers; ++i )
                    freqs[static_cast<size_t> ( i )] = value ( ParameterIDs::crossoverParam ( i, ParameterIDs::Crossover::frequency ) );
                bandManager->setAdjacentBands ( juce::roundToInt ( value ( ParameterIDs::Global::numBands ) ), freqs.data() );
            }
        } );
        return;
    }
}

//==============================================================================
// Applying settings
//==============================================================================

void PresetManager::asOneStep ( const std::function<void()>& change )
{
    // The audio thread gets the new band layout at the end, not piece by piece
    const auto guarded = [&]
    {
        if ( bandManager == nullptr )
            return change();
        const BandManager::ScopedLayoutChange lock ( *bandManager );
        change();
    };
    if ( undoableChange )
        undoableChange ( guarded );
    else
        guarded();
}

bool PresetManager::isGlobal ( const juce::String& id )
{
    for ( const auto& global : { ParameterIDs::Global::oversample, ParameterIDs::Global::analyzerMode,
                                 ParameterIDs::Global::midiLearn, ParameterIDs::Global::bypass } )
        if ( id == global )
            return true;
    return false;
}

// What you listen with; no preset or default setting turns these on.
static bool isMonitoring ( const juce::String& id )
{
    return id == ParameterIDs::Global::midiLearn || id == ParameterIDs::Global::bypass || id.endsWith ( "_" + ParameterIDs::Band::solo )
           || id.endsWith ( "_" + ParameterIDs::Band::mute ) || id.endsWith ( "_" + ParameterIDs::Band::audition );
}

void PresetManager::setParameter ( const juce::String& id, float value )
{
    auto* p = apvts.getParameter ( id );
    if ( p == nullptr )
        return;
    const float normalised = p->convertTo0to1 ( value );
    if ( p->getValue() == normalised )
        return;
    // Gesture so hosts in automation-write/touch mode record the change
    p->beginChangeGesture();
    p->setValueNotifyingHost ( normalised );
    p->endChangeGesture();
}

void PresetManager::resetToDefaults ( bool withGlobals )
{
    for ( auto* param : apvts.processor.getParameters() )
        if ( auto* p = dynamic_cast<juce::RangedAudioParameter*> ( param ) )
            if ( withGlobals || ! isGlobal ( p->getParameterID() ) )
                setParameter ( p->getParameterID(), p->convertFrom0to1 ( p->getDefaultValue() ) );
}

juce::ValueTree PresetManager::currentState() const
{
    auto state = apvts.copyState();
    if ( bandManager != nullptr )
        bandManager->writeToState ( state );
    return state;
}

bool PresetManager::applyState ( const juce::ValueTree& source, bool withGlobals )
{
    if ( ! source.getChildWithName ( "PARAM" ).isValid() )
        return false;

    auto state = source.createCopy();
    StateMigration::migrate ( state );
    resetToDefaults ( withGlobals );
    for ( const auto& child : state )
    {
        const auto id = child.getProperty ( "id" ).toString();
        if ( child.hasType ( "PARAM" ) && ! isMonitoring ( id ) && ( withGlobals || ! isGlobal ( id ) ) )
            if ( child.hasProperty ( "value" ) )
                setParameter ( id, child.getProperty ( "value" ) );
    }
    return true;
}

void PresetManager::copySettings() const
{
    if ( auto xml = currentState().createXml() )
        juce::SystemClipboard::copyTextToClipboard ( xml->toString() );
}

bool PresetManager::pasteSettings()
{
    const auto xml = juce::XmlDocument::parse ( juce::SystemClipboard::getTextFromClipboard() );
    if ( xml == nullptr || ! xml->hasTagName ( apvts.state.getType() ) )
        return false;
    bool applied = false;
    asOneStep ( [&] { applied = applyState ( juce::ValueTree::fromXml ( *xml ), false ); } );
    return applied;
}

//==============================================================================
// Settings of new instances
//==============================================================================

juce::File PresetManager::getUserDefaultFile() const
{
    return getUserPresetsDirectory().getSiblingFile ( "Default Settings.xml" );
}

bool PresetManager::saveUserDefault() const
{
    const auto file = getUserDefaultFile();
    file.getParentDirectory().createDirectory();
    const auto xml = currentState().createXml();
    return xml != nullptr && xml->writeTo ( file );
}

void PresetManager::clearUserDefault() const { getUserDefaultFile().deleteFile(); }
bool PresetManager::hasUserDefault() const   { return getUserDefaultFile().existsAsFile(); }

void PresetManager::applyUserDefault()
{
    if ( hasUserDefault() )
        if ( const auto xml = juce::XmlDocument::parse ( getUserDefaultFile() ) )
            asOneStep ( [&] { applyState ( juce::ValueTree::fromXml ( *xml ), true ); } );
}

//==============================================================================
// Band presets
//==============================================================================

static const juce::StringArray& bandPresetParameters()
{
    using namespace ParameterIDs::Band;
    static const juce::StringArray list { enabled, mode, threshold, range, ratio, attack, release, adaptive, outputGain, msBalance,
                                          knee, lookahead, stereoLink, stereoMode, msFocus, scMode, scFreqLo, scFreqHi, scExternal, autoGain };
    return list;
}

juce::File PresetManager::getBandPresetFile ( const juce::String& name ) const
{
    return getUserPresetsDirectory().getSiblingFile ( "Band Presets" ).getChildFile ( juce::File::createLegalFileName ( name ) + ".xml" );
}

juce::StringArray PresetManager::getBandPresets() const
{
    juce::StringArray names;
    for ( const auto& file : getBandPresetFile ( "x" ).getParentDirectory().findChildFiles ( juce::File::findFiles, false, "*.xml" ) )
        if ( const auto name = file.getFileNameWithoutExtension(); name != kDefaultBandPreset )
            names.add ( name );
    names.sortNatural();
    return names;
}

bool PresetManager::saveBandPreset ( int slot, const juce::String& name ) const
{
    juce::XmlElement xml ( "AdvancedMBBand" );
    for ( const auto& suffix : bandPresetParameters() )
        xml.setAttribute ( suffix, apvts.getRawParameterValue ( ParameterIDs::bandParam ( slot, suffix ) )->load() );
    const auto file = getBandPresetFile ( name );
    file.getParentDirectory().createDirectory();
    return xml.writeTo ( file );
}

bool PresetManager::applyBandPreset ( int slot, const juce::String& name )
{
    const auto xml = juce::XmlDocument::parse ( getBandPresetFile ( name ) );
    if ( xml == nullptr || ! xml->hasTagName ( "AdvancedMBBand" ) )
        return false;
    asOneStep ( [&]
    {
        for ( const auto& suffix : bandPresetParameters() )
            if ( xml->hasAttribute ( suffix ) )
                setParameter ( ParameterIDs::bandParam ( slot, suffix ), static_cast<float> ( xml->getDoubleAttribute ( suffix ) ) );
    } );
    return true;
}

void PresetManager::deleteBandPreset ( const juce::String& name ) const { getBandPresetFile ( name ).deleteFile(); }

void PresetManager::copyBand ( int fromSlot, int toSlot )
{
    asOneStep ( [&]
    {
        for ( const auto& suffix : bandPresetParameters() )
            setParameter ( ParameterIDs::bandParam ( toSlot, suffix ),
                           apvts.getRawParameterValue ( ParameterIDs::bandParam ( fromSlot, suffix ) )->load() );
    } );
}

//==============================================================================
void PresetManager::notifyListeners()
{
    listeners.call ( [] ( Listener& l ) { l.presetChanged(); } );
}
