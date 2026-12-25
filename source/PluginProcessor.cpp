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

#include "PluginProcessor.h"
#include "parameters/StateMigration.h"
#include "PluginEditor.h"

//==============================================================================
AdvancedMBProcessor::AdvancedMBProcessor()
    : AudioProcessor ( BusesProperties()
                       .withInput  ( "Input",    juce::AudioChannelSet::stereo(), true )
                       .withOutput ( "Output",   juce::AudioChannelSet::stereo(), true )
                       .withInput  ( "Sidechain", juce::AudioChannelSet::stereo(), false ) ),
      apvts ( *this, &undoManager, "AdvancedMBState", ParameterLayout::createLayout() ),
      presetManager ( apvts ),
      midiLearnManager ( apvts )
{
    StateMigration::stampCurrentVersion ( apvts.state );
    paramAttachment.init ( apvts );
    bandManager.init ( apvts );
    paramAttachment.setBandManager ( &bandManager );
    presetManager.setBandManager ( &bandManager );
    trackLink.setChangeHandler ( [this] { sessionStateChanged(); } );
}

AdvancedMBProcessor::~AdvancedMBProcessor() = default;

//==============================================================================
const juce::String AdvancedMBProcessor::getName() const
{
    return JucePlugin_Name;
}

//==============================================================================
void AdvancedMBProcessor::prepareToPlay ( double sampleRate, int samplesPerBlock )
{
    multibandEngine.prepare ( sampleRate, samplesPerBlock, getTotalNumOutputChannels() );
    multibandEngine.updateParameters ( paramAttachment.getCurrentParameters() );
    setLatencySamples ( multibandEngine.getLatencySamples() );
    fftProcessorPre.prepare ( sampleRate, samplesPerBlock );
    fftProcessorPost.prepare ( sampleRate, samplesPerBlock );
    levelMeterData.prepare ( sampleRate );
    trackLink.prepare ( sampleRate );

    hostBypass.prepare ( sampleRate, samplesPerBlock, getMainBusNumOutputChannels(),
                         multibandEngine.getMaxLatencySamples() );
}

void AdvancedMBProcessor::releaseResources()
{
    multibandEngine.reset();
    fftProcessorPre.reset();
    fftProcessorPost.reset();
    levelMeterData.reset();
}

//==============================================================================
bool AdvancedMBProcessor::isBusesLayoutSupported ( const BusesLayout& layouts ) const
{
    auto mainOutput = layouts.getMainOutputChannelSet();
    auto mainInput  = layouts.getMainInputChannelSet();

    // Only support mono or stereo main buses
    if ( mainOutput != juce::AudioChannelSet::mono()
         && mainOutput != juce::AudioChannelSet::stereo() )
        return false;

    // Input and output must match
    if ( mainOutput != mainInput )
        return false;

    // Sidechain can be disabled, mono, or stereo
    if ( layouts.inputBuses.size() > 1 )
    {
        auto sc = layouts.getChannelSet ( true, 1 );

        if ( ! sc.isDisabled()
             && sc != juce::AudioChannelSet::mono()
             && sc != juce::AudioChannelSet::stereo() )
            return false;
    }

    return true;
}

//==============================================================================
void AdvancedMBProcessor::processBlock ( juce::AudioBuffer<float>& buffer,
                                         juce::MidiBuffer& midiMessages )
{
    process ( buffer, midiMessages, false );
}

void AdvancedMBProcessor::processBlockBypassed ( juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages )
{
    process ( buffer, midiMessages, true );
}

void AdvancedMBProcessor::process ( juce::AudioBuffer<float>& buffer, const juce::MidiBuffer& midiMessages, bool bypassed )
{
    juce::ScopedNoDenormals noDenormals;
    pfs::removeInvalidSamples ( buffer );

    // Bypassed audio is delayed by the reported latency and crossfaded, so
    // switching bypass keeps the track in time and does not click.
    auto mainBuffer = getBusBuffer ( buffer, true, 0 );
    hostBypass.process ( mainBuffer, getLatencySamples(), bypassed,
                         [&] ( juce::AudioBuffer<float>& ) { render ( buffer, midiMessages ); } );

    // After the bypass: other tracks see what actually leaves this one
    trackLink.pushOutput ( mainBuffer );
}

void AdvancedMBProcessor::render ( juce::AudioBuffer<float>& buffer, const juce::MidiBuffer& midiMessages )
{
    // Move the parameters that are mapped to MIDI controllers
    midiLearnManager.processMidi ( midiMessages );

    auto totalNumInputChannels  = getTotalNumInputChannels();
    auto totalNumOutputChannels = getTotalNumOutputChannels();

    // Clear unused output channels
    for ( auto i = totalNumInputChannels; i < totalNumOutputChannels; ++i )
        buffer.clear ( i, 0, buffer.getNumSamples() );

    // Read parameters from the APVTS via the attachment
    auto params = paramAttachment.getCurrentParameters();
    multibandEngine.updateParameters ( params );

    // Determine analyzer state
    bool analyzerPre  = ( params.analyzerMode == Constants::AnalyzerPre
                          || params.analyzerMode == Constants::AnalyzerPrePost );
    bool analyzerPost = ( params.analyzerMode == Constants::AnalyzerPost
                          || params.analyzerMode == Constants::AnalyzerPrePost );

    // The analyser only looks at the main bus. When the host enables the
    // sidechain, `buffer` also carries the sidechain channels, which would
    // otherwise be mixed into the displayed spectrum.
    auto mainBuffer = getBusBuffer ( buffer, true, 0 );

    // Push pre-compression spectrum data
    if ( analyzerPre && isEditorOpen() )
        fftProcessorPre.pushSamples ( mainBuffer, mainBuffer.getNumSamples() );

    // Push input metering
    levelMeterData.pushInputLevel ( buffer );

    // Run the multiband compression engine on the main bus, with the external
    // sidechain bus (if the host enabled it) available to the band detectors.
    const juce::AudioBuffer<float>* sidechain = nullptr;
    juce::AudioBuffer<float> sidechainBuffer;
    if ( getBusCount ( true ) > 1 && getChannelCountOfBus ( true, 1 ) > 0 )
    {
        sidechainBuffer = getBusBuffer ( buffer, true, 1 );
        sidechain = &sidechainBuffer;
    }
    multibandEngine.process ( mainBuffer, sidechain );

    // Push per-band gain reduction to meter data using slot mapping
    for ( int pos = 0; pos < params.numBands; ++pos )
    {
        int slot = params.slotOrder[pos];
        levelMeterData.pushBandGainReduction ( pos, multibandEngine.getBandGainReduction ( slot ) );
    }

    // Push output metering
    levelMeterData.pushOutputLevel ( buffer );

    // Push post-compression spectrum data
    if ( analyzerPost && isEditorOpen() )
        fftProcessorPost.pushSamples ( mainBuffer, mainBuffer.getNumSamples() );

    // Report latency from the oversampler / linear-phase crossover
    setLatencySamples ( multibandEngine.getLatencySamples() );
}

//==============================================================================
juce::AudioProcessorEditor* AdvancedMBProcessor::createEditor()
{
    return new AdvancedMBEditor ( *this );
}

//==============================================================================
void AdvancedMBProcessor::getStateInformation ( juce::MemoryBlock& destData )
{
    auto state = apvts.copyState();
    bandManager.writeToState ( state );
    midiLearnManager.saveToState ( state );
    state.appendChild ( trackLink.toValueTree(), nullptr );
    std::unique_ptr<juce::XmlElement> xml ( state.createXml() );
    copyXmlToBinary ( *xml, destData );
}

void AdvancedMBProcessor::setStateInformation ( const void* data, int sizeInBytes )
{
    std::unique_ptr<juce::XmlElement> xml ( getXmlFromBinary ( data, sizeInBytes ) );

    if ( xml != nullptr && xml->hasTagName ( apvts.state.getType() ) )
    {
        auto state = juce::ValueTree::fromXml ( *xml );
        StateMigration::migrate ( state );
        bandManager.readFromState ( state );
        midiLearnManager.loadFromState ( state );

        // Name and priority on the track link (absent in older sessions)
        auto linkTree = state.getChildWithName ( pfs::TrackLink::stateType );
        trackLink.fromValueTree ( linkTree );
        if ( linkTree.isValid() )
            state.removeChild ( linkTree, nullptr );
        apvts.replaceState ( state );
    }
}

//==============================================================================
// FFT access
//==============================================================================

FFTProcessor& AdvancedMBProcessor::getPreFFT()
{
    return fftProcessorPre;
}

FFTProcessor& AdvancedMBProcessor::getPostFFT()
{
    return fftProcessorPost;
}

//==============================================================================
// Per-band gain reduction
//==============================================================================

float AdvancedMBProcessor::getBandGainReduction ( int bandIndex ) const
{
    return multibandEngine.getBandGainReduction ( bandIndex );
}

float AdvancedMBProcessor::getBandDetectorLevel ( int bandIndex ) const
{
    return multibandEngine.getBandDetectorLevel ( bandIndex );
}

//==============================================================================
// A/B state comparison
//==============================================================================

void AdvancedMBProcessor::copyToA()
{
    stateSlotA.reset();
    getStateInformation ( stateSlotA );
}

void AdvancedMBProcessor::copyToB()
{
    stateSlotB.reset();
    getStateInformation ( stateSlotB );
}

void AdvancedMBProcessor::swapAB()
{
    // The live state always belongs to the active slot. Store it there, switch
    // slots and load the other one. The first switch seeds the other slot
    // with a copy of the current settings (Pro-MB behaviour), so A/B starts
    // out identical and diverges as the user edits.
    auto& active = activeSlotIsA ? stateSlotA : stateSlotB;
    auto& other  = activeSlotIsA ? stateSlotB : stateSlotA;

    active.reset();
    getStateInformation ( active );

    if ( other.getSize() == 0 )
        other = active;
    else
    {
        // A and B are two sounds: the controller mappings and the track stay as they are
        const auto linkTree = trackLink.toValueTree();
        juce::ValueTree mappings ( "Mappings" );
        midiLearnManager.saveToState ( mappings );
        setStateInformation ( other.getData(), static_cast<int> ( other.getSize() ) );
        midiLearnManager.loadFromState ( mappings );
        trackLink.fromValueTree ( linkTree );
    }

    activeSlotIsA = ! activeSlotIsA;
}

//==============================================================================
// Bands for clashes with other tracks
//==============================================================================

void AdvancedMBProcessor::setBandParameter ( int slot, const juce::String& suffix, float value )
{
    if ( auto* param = apvts.getParameter ( ParameterIDs::bandParam ( slot, suffix ) ) )
    {
        param->beginChangeGesture();
        param->setValueNotifyingHost ( param->convertTo0to1 ( value ) );
        param->endChangeGesture();
    }
}

int AdvancedMBProcessor::addClashBand ( const pfs::link::CutRequest& cut )
{
    const int slot = bandManager.addBand ( cut.hz );
    if ( slot < 0 )
        return -1;

    // The bell's width and half as much again, because a band's gain fades out
    // inside its edges. Never wider than the free space.
    const float halfWidth = std::pow ( 2.0f, 1.5f * std::asinh ( 0.5f / cut.q ) / std::log ( 2.0f ) );
    const auto& bands = bandManager.getActiveBands();
    for ( int i = 0; i < static_cast<int> ( bands.size() ); ++i )
    {
        const auto band = bands[static_cast<size_t> ( i )];
        if ( band.slotIndex != slot )
            continue;
        bandManager.setBandEdge ( i, true,  juce::jmax ( band.leftFreqHz,  cut.hz / halfWidth ) );
        bandManager.setBandEdge ( i, false, juce::jmin ( band.rightFreqHz, cut.hz * halfWidth ) );
        break;
    }

    // A reused slot keeps some settings of the band that had it before
    setBandParameter ( slot, ParameterIDs::Band::mode, 0.0f );
    setBandParameter ( slot, ParameterIDs::Band::autoGain, 0.0f );
    setBandParameter ( slot, ParameterIDs::Band::scExternal, 0.0f );
    return slot;
}

int AdvancedMBProcessor::addCut ( const pfs::link::CutRequest& cut )
{
    const int slot = addClashBand ( cut );
    if ( slot >= 0 )
    {
        setBandParameter ( slot, ParameterIDs::Band::range, 0.0f );
        setBandParameter ( slot, ParameterIDs::Band::outputGain, cut.gainDb );
    }
    return slot;
}

int AdvancedMBProcessor::addDuck ( const pfs::link::CutRequest& cut, float keyLevelDb )
{
    const int slot = addClashBand ( cut );
    if ( slot >= 0 )
    {
        // 10 dB over the threshold at 4:1 is more than the range, so the band
        // is fully down while the other track plays at its usual level.
        setBandParameter ( slot, ParameterIDs::Band::scExternal, 1.0f );
        setBandParameter ( slot, ParameterIDs::Band::range, cut.gainDb );
        setBandParameter ( slot, ParameterIDs::Band::threshold,
                           juce::jlimit ( Constants::kMinThreshold, Constants::kMaxThreshold, keyLevelDb - 10.0f ) );
    }
    return slot;
}

//==============================================================================
// Plugin instantiation
//==============================================================================

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new AdvancedMBProcessor();
}
