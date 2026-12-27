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
#include "../parameters/ParameterIDs.h"
#include "../parameters/StateMigration.h"

static pfs::PresetLibrary::Info makeInfo()
{
    auto folder = juce::File::getSpecialLocation ( juce::File::userApplicationDataDirectory );
   #if JUCE_MAC
    folder = folder.getChildFile ( "Application Support" );
   #endif
    return { "Advanced MB", "AdvancedMB", folder.getChildFile ( "AdvancedMB" ).getChildFile ( "User Presets" ),
             StateMigration::kVersionProperty, StateMigration::kCurrentVersion };
}

PresetManager::PresetManager ( juce::AudioProcessorValueTreeState& state )
    : pfs::PresetLibrary ( state, makeInfo(), FactoryPresets::getAll() )
{
}

void PresetManager::upgrade ( juce::ValueTree& state ) const { StateMigration::migrate ( state ); }

void PresetManager::asOneStep ( const std::function<void()>& change )
{
    // The audio thread gets the new band layout at the end, not piece by piece
    pfs::PresetLibrary::asOneStep ( [&]
    {
        if ( bandManager == nullptr )
            return change();
        const BandManager::ScopedLayoutChange lock ( *bandManager );
        change();
    } );
}

bool PresetManager::isGlobal ( const juce::String& id ) const
{
    namespace Global = ParameterIDs::Global;
    return id == Global::oversample || id == Global::analyzerMode || id == Global::midiLearn || id == Global::bypass;
}

bool PresetManager::isMonitoring ( const juce::String& id ) const
{
    namespace Band = ParameterIDs::Band;
    return id == ParameterIDs::Global::midiLearn || id == ParameterIDs::Global::bypass || id.endsWith ( "_" + Band::solo )
           || id.endsWith ( "_" + Band::mute ) || id.endsWith ( "_" + Band::audition );
}

//==============================================================================
// Band presets
//==============================================================================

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
