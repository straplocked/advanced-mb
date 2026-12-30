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
      apvts ( *this, nullptr, "AdvancedMBState", ParameterLayout::createLayout() ),
      presetManager ( apvts ),
      midiLearnManager ( apvts )
{
    StateMigration::stampCurrentVersion ( apvts.state );
    paramAttachment.init ( apvts );
    bandManager.init ( apvts );
    paramAttachment.setBandManager ( &bandManager );
    presetManager.setBandManager ( &bandManager );
    presetManager.applyUserDefault();

    parameterUndo = std::make_unique<ParameterUndo> ( *this, undoManager );
    parameterUndo->aroundApply = [this] ( const std::function<void()>& change )
    {
        const BandManager::ScopedLayoutChange lock ( bandManager );
        change();
    };
    const auto asOneStep = [this] ( const std::function<void()>& change ) { parameterUndo->performAsOneStep ( change ); };
    presetManager.setUndoableChangeHandler ( asOneStep );
    bandManager.asOneStep = asOneStep;
    bandManager.writeParameter = [this] ( juce::RangedAudioParameter& param, float value ) { parameterUndo->write ( param, value ); };
    bandManager.onBandAdded = [this] ( int slot ) { presetManager.applyBandPreset ( slot, PresetManager::kDefaultBandPreset ); };

    trackLink.setChangeHandler ( [this] { sessionStateChanged(); } );

    pfs::SettingsPublisher::Plugin plugin;
    plugin.controls = { ParameterIDs::Global::mix, ParameterIDs::Global::globalOutput, ParameterIDs::Global::inputGain,
                        ParameterIDs::Global::processMode, ParameterIDs::Global::oversample,
                        ParameterIDs::Global::lookaheadOn, ParameterIDs::Global::outputPan };
    plugin.shortNames = { "", "Output", "Input", "Phase", "", "Lookahead", "Pan" };
    plugin.units = { " %", " dB", " dB" };
    plugin.bypass = ParameterIDs::Global::bypass;
    plugin.hostTrack = &hostTrack;
    plugin.describe = [this] ( pfs::link::InstanceState& state ) { describeCard ( state ); };
    settingsPublisher = std::make_unique<pfs::SettingsPublisher> ( trackLink, apvts, undoManager, presetManager, plugin );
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
    fftProcessorSidechain.prepare ( sampleRate, samplesPerBlock );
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
    fftProcessorSidechain.reset();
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
    hostBypass.process ( mainBuffer, getLatencySamples(), bypassed || paramAttachment.isBypassed(),
                         [&] ( juce::AudioBuffer<float>& ) { render ( buffer, midiMessages ); } );

    // After the bypass: other tracks see what actually leaves this one
    trackLink.pushOutput ( mainBuffer );
}

void AdvancedMBProcessor::render ( juce::AudioBuffer<float>& buffer, const juce::MidiBuffer& midiMessages )
{
    // Move the parameters that are mapped to MIDI controllers
    midiLearnManager.processMidi ( midiMessages );
    programs.processMidi ( midiMessages );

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

    const int order = view.resolution.load ( std::memory_order_relaxed );
    for ( auto* fft : { &fftProcessorPre, &fftProcessorPost, &fftProcessorSidechain } )
        fft->setOrder ( order );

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
        if ( view.showSidechain.load ( std::memory_order_relaxed ) && isEditorOpen() )
            fftProcessorSidechain.pushSamples ( sidechainBuffer, sidechainBuffer.getNumSamples() );
    }
    multibandEngine.process ( mainBuffer, sidechain );

    // Push per-band gain reduction to meter data using slot mapping
    for ( int pos = 0; pos < Constants::kMaxBands; ++pos )
    {
        const int slot = params.slotOrder[pos];
        levelMeterData.pushBandGainReduction ( pos, slot >= 0 ? multibandEngine.getBandGainReduction ( slot ) : 0.0f );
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
/** The bands as steps, each with a dot for its output gain. */
void AdvancedMBProcessor::describeCard ( pfs::link::InstanceState& state ) const
{
    using namespace ParameterIDs;
    using namespace pfs::link;
    state.hasCurve = state.hasReduction = 1;
    state.curveRangeDb = 18.0f;
    for ( int slot = 0; slot < Constants::kMaxBands; ++slot )
    {
        const auto get = [&] ( const juce::String& suffix ) { return apvts.getRawParameterValue ( bandParam ( slot, suffix ) )->load(); };
        if ( get ( ParameterIDs::Band::used ) < 0.5f )
            continue;
        const float low = hzToBand ( get ( ParameterIDs::Band::loFreq ) ), high = hzToBand ( get ( ParameterIDs::Band::hiFreq ) );
        const bool enabled = get ( ParameterIDs::Band::enabled ) >= 0.5f;
        const float change = enabled ? getBandGainReduction ( slot ) : 0.0f;
        state.reductionDb = juce::jmin ( state.reductionDb, change );

        auto& handle = state.handles[state.numHandles++];
        handle.hz = bandToHz ( 0.5f * ( juce::jmax ( 0.0f, low ) + juce::jmin ( (float) ( kNumBands - 1 ), high ) ) );
        handle.db = get ( ParameterIDs::Band::outputGain );
        handle.colourARGB = MultibandDisplay::bandColours[slot].getARGB();
        handle.bypassed = enabled ? 0u : 1u;
        handle.gain = hashOf ( bandParam ( slot, ParameterIDs::Band::outputGain ) );
        if ( ! enabled )
            continue;
        for ( int i = 0; i < kNumBands; ++i )       // edges about a third of an octave wide
        {
            const float inside = juce::jlimit ( 0.0f, 1.0f, 0.5f + 0.35f * juce::jmin ( (float) i - low, high - (float) i ) );
            state.curveDb[(size_t) i] += inside * ( handle.db + change );
        }
    }
}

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
    presetManager.writeSelection ( state );
    state.appendChild ( trackLink.toValueTree(), nullptr );

    juce::ValueTree viewTree ( "View" );
    viewTree.setProperty ( "width", view.width.load(), nullptr );
    viewTree.setProperty ( "height", view.height.load(), nullptr );
    viewTree.setProperty ( "displayRange", view.displayRange.load(), nullptr );
    viewTree.setProperty ( "resolution", view.resolution.load(), nullptr );
    viewTree.setProperty ( "speed", view.speed.load(), nullptr );
    viewTree.setProperty ( "tilt", view.tilt.load(), nullptr );
    viewTree.setProperty ( "showSidechain", view.showSidechain.load(), nullptr );
    state.appendChild ( viewTree, nullptr );

    {
        const juce::ScopedLock lock ( slotLock );
        juce::ValueTree slots ( "ABState" );
        slots.setProperty ( "current", activeSlotIsA ? "A" : "B", nullptr );
        if ( otherSlot.isValid() )
            slots.appendChild ( otherSlot.createCopy(), nullptr );
        state.appendChild ( slots, nullptr );
    }

    std::unique_ptr<juce::XmlElement> xml ( state.createXml() );
    copyXmlToBinary ( *xml, destData );
}

void AdvancedMBProcessor::setStateInformation ( const void* data, int sizeInBytes )
{
    std::unique_ptr<juce::XmlElement> xml ( getXmlFromBinary ( data, sizeInBytes ) );
    if ( xml == nullptr || ! xml->hasTagName ( apvts.state.getType() ) )
        return;

    auto state = juce::ValueTree::fromXml ( *xml );
    midiLearnManager.loadFromState ( state );

    // Name and priority on the track link (absent in older sessions)
    trackLink.fromValueTree ( state.getChildWithName ( pfs::TrackLink::stateType ) );

    if ( const auto viewTree = state.getChildWithName ( "View" ); viewTree.isValid() )
    {
        view.width = viewTree.getProperty ( "width", 0 );
        view.height = viewTree.getProperty ( "height", 0 );
        view.displayRange = juce::jlimit ( 0, 30, static_cast<int> ( viewTree.getProperty ( "displayRange", 0 ) ) );
        view.resolution = juce::jlimit ( FFTProcessor::kMinOrder, FFTProcessor::kMaxOrder,
                                         static_cast<int> ( viewTree.getProperty ( "resolution", FFTProcessor::kDefaultOrder ) ) );
        view.speed = juce::jlimit ( 0, 2, static_cast<int> ( viewTree.getProperty ( "speed", 1 ) ) );
        view.tilt = juce::jlimit ( 0.0f, 6.0f, static_cast<float> ( viewTree.getProperty ( "tilt", 0.0f ) ) );
        view.showSidechain = viewTree.getProperty ( "showSidechain", false );
    }

    {
        const juce::ScopedLock lock ( slotLock );
        const auto slots = state.getChildWithName ( "ABState" );
        activeSlotIsA = slots.getProperty ( "current", "A" ).toString() != "B";
        otherSlot = slots.getChild ( 0 ).createCopy();
    }

    const auto selected = state.getChildWithName ( "CurrentPreset" ).createCopy();     // replaceParameters() drops it
    replaceParameters ( state );
    if ( selected.isValid() )
        state.appendChild ( selected, nullptr );
    presetManager.readSelection ( state );
}

/** Takes over the parameters of a saved state, and nothing else from it. */
void AdvancedMBProcessor::replaceParameters ( juce::ValueTree state )
{
    StateMigration::migrate ( state );
    for ( int i = state.getNumChildren(); --i >= 0; )
        if ( ! state.getChild ( i ).hasType ( "PARAM" ) )
            state.removeChild ( i, nullptr );

    {
        const BandManager::ScopedLayoutChange lock ( bandManager );
        apvts.replaceState ( state );
    }
    undoManager.clearUndoHistory();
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

void AdvancedMBProcessor::swapAB()
{
    // The first switch seeds the other slot with a copy of the current settings
    // (Pro-MB behaviour), so A/B starts out identical and diverges as the user
    // edits. Mappings, track name and view belong to the instance, not a slot.
    const auto current = apvts.copyState();
    juce::ValueTree next;
    {
        const juce::ScopedLock lock ( slotLock );
        next = otherSlot;
        otherSlot = current;
        activeSlotIsA = ! activeSlotIsA;
    }
    if ( next.isValid() )
        replaceParameters ( next.createCopy() );
}

void AdvancedMBProcessor::copyToOtherSlot()
{
    const juce::ScopedLock lock ( slotLock );
    otherSlot = apvts.copyState();
}

//==============================================================================
// Bands for clashes with other tracks
//==============================================================================

void AdvancedMBProcessor::setBandParameter ( int slot, const juce::String& suffix, float value )
{
    if ( auto* param = apvts.getParameter ( ParameterIDs::bandParam ( slot, suffix ) ) )
        parameterUndo->write ( *param, param->convertTo0to1 ( value ) );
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

    // The user's own default band may be anything
    for ( const auto& suffix : { ParameterIDs::Band::mode, ParameterIDs::Band::autoGain, ParameterIDs::Band::scExternal,
                                 ParameterIDs::Band::scMode, ParameterIDs::Band::msFocus, ParameterIDs::Band::msBalance } )
        setBandParameter ( slot, suffix, 0.0f );
    return slot;
}

int AdvancedMBProcessor::addCut ( const pfs::link::CutRequest& cut )
{
    parameterUndo->beginStep();
    const int slot = addClashBand ( cut );
    if ( slot >= 0 )
    {
        setBandParameter ( slot, ParameterIDs::Band::range, 0.0f );
        setBandParameter ( slot, ParameterIDs::Band::outputGain, cut.gainDb );
    }
    parameterUndo->endStep();
    return slot;
}

int AdvancedMBProcessor::addDuck ( const pfs::link::CutRequest& cut, float keyLevelDb )
{
    parameterUndo->beginStep();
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
    parameterUndo->endStep();
    return slot;
}

//==============================================================================
// Plugin instantiation
//==============================================================================

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new AdvancedMBProcessor();
}
