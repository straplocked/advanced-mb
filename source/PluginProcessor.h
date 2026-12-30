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
#include <juce_dsp/juce_dsp.h>
#include <pfs_core/pfs_core.h>
#include "parameters/ParameterLayout.h"
#include "parameters/MultibandParameterAttachment.h"
#include "parameters/ParameterUndo.h"
#include "dsp/OversampledEngine.h"
#include "dsp/BandManager.h"
#include "midi/MIDILearnManager.h"
#include "analyzer/FFTProcessor.h"
#include "metering/LevelMeterData.h"
#include "presets/PresetManager.h"
#include "utils/Constants.h"
#include <array>

class AdvancedMBProcessor : public juce::AudioProcessor
{
public:
    AdvancedMBProcessor();
    ~AdvancedMBProcessor() override;

    void prepareToPlay ( double sampleRate, int samplesPerBlock ) override;
    void releaseResources() override;
    bool isBusesLayoutSupported ( const BusesLayout& layouts ) const override;
    void processBlock ( juce::AudioBuffer<float>&, juce::MidiBuffer& ) override;
    void processBlockBypassed ( juce::AudioBuffer<float>&, juce::MidiBuffer& ) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override;
    bool acceptsMidi() const override { return true; }     // MIDI learn
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    /** The host's bypass button works this one. */
    juce::AudioProcessorParameter* getBypassParameter() const override { return apvts.getParameter ( ParameterIDs::Global::bypass ); }

    // Programs are for VST3, which has no MIDI program changes: see pfs::ProgramChange
    int getNumPrograms() override                         { return programs.getNumPrograms ( wrapperType ); }
    int getCurrentProgram() override                      { return programs.getCurrent(); }
    void setCurrentProgram ( int index ) override           { programs.receive ( index ); }
    const juce::String getProgramName ( int index ) override { return programs.getName ( index ); }
    void changeProgramName ( int, const juce::String& ) override {}

    void getStateInformation ( juce::MemoryBlock& destData ) override;
    void setStateInformation ( const void* data, int sizeInBytes ) override;
    void updateTrackProperties ( const TrackProperties& properties ) override { trackLink.setTrackProperties ( properties ); }

    //==============================================================================
    // Accessors for the editor and other components
    //==============================================================================

    juce::AudioProcessorValueTreeState& getAPVTS() { return apvts; }
    MultibandEngine& getMultibandEngine() { return multibandEngine.getActiveEngine(); }
    OversampledEngine& getOversampledEngine() { return multibandEngine; }
    MultibandParameterAttachment& getParameterAttachment() { return paramAttachment; }
    juce::UndoManager& getUndoManager() { return undoManager; }
    ParameterUndo& getParameterUndo() { return *parameterUndo; }
    LevelMeterData& getLevelMeterData() { return levelMeterData; }
    PresetManager& getPresetManager() { return presetManager; }
    BandManager& getBandManager() { return bandManager; }
    MIDILearnManager& getMIDILearnManager() { return midiLearnManager; }
    pfs::TrackLink& getTrackLink() { return trackLink; }
    pfs::SettingsPublisher& getSettingsPublisher() { return *settingsPublisher; }
    juce::VST3ClientExtensions* getVST3ClientExtensions() override { return &hostTrack; }

    /** Adds a band around a clash that turns it down by a fixed amount.
        Returns its slot, or -1 if all bands are used or one is already there. */
    int addCut ( const pfs::link::CutRequest& cut );

    /** The same, but it only turns down while the sidechain input is loud there.
        keyLevelDb: how loud the sidechain normally is in that range. */
    int addDuck ( const pfs::link::CutRequest& cut, float keyLevelDb );

    /** Tells the host that something outside the parameters needs saving. */
    void sessionStateChanged() { updateHostDisplay ( ChangeDetails().withNonParameterStateChanged ( true ) ); }

    /** How the editor looks. Saved with the session, but neither automatable
        nor part of presets, A/B or undo. */
    struct ViewSettings
    {
        std::atomic<int> width { 0 }, height { 0 };     // 0: the default size
        std::atomic<int> displayRange { 0 };            // dB up and down; 0: automatic
        std::atomic<int> resolution { FFTProcessor::kDefaultOrder };
        std::atomic<int> speed { 1 };                   // slow, medium, fast
        std::atomic<float> tilt { 0.0f };               // dB per octave
        std::atomic<bool> showSidechain { false };
    };
    ViewSettings& getViewSettings() { return view; }

    // FFT data access for analyzer
    /** Editor lifetime hooks. The spectrum analyzer FFTs only run while at
        least one editor is open, so closed instances cost no analyzer CPU. */
    void editorOpened() noexcept { openEditorCount.fetch_add ( 1, std::memory_order_relaxed ); }
    void editorClosed() noexcept { openEditorCount.fetch_sub ( 1, std::memory_order_relaxed ); }
    bool isEditorOpen() const noexcept { return openEditorCount.load ( std::memory_order_relaxed ) > 0; }

    FFTProcessor& getPreFFT();
    FFTProcessor& getPostFFT();
    FFTProcessor& getSidechainFFT() { return fftProcessorSidechain; }

    // Per-band gain reduction for metering in the editor
    float getBandGainReduction ( int bandIndex ) const;
    float getBandDetectorLevel ( int bandIndex ) const;

    // A/B state comparison
    void swapAB();
    /** Copies the settings you hear to the other slot. */
    void copyToOtherSlot();
    bool isSlotAActive() const { return activeSlotIsA; }

private:
    void process ( juce::AudioBuffer<float>&, const juce::MidiBuffer&, bool bypassed );
    void render ( juce::AudioBuffer<float>&, const juce::MidiBuffer& );

    void describeCard ( pfs::link::InstanceState& state ) const;
    int addClashBand ( const pfs::link::CutRequest& cut );
    void setBandParameter ( int slot, const juce::String& suffix, float value );
    void replaceParameters ( juce::ValueTree state );

    juce::UndoManager undoManager { 30000, 30 };
    juce::AudioProcessorValueTreeState apvts;

    OversampledEngine multibandEngine;   // MultibandEngine at 1x / 2x / 4x
    BandManager bandManager;
    MultibandParameterAttachment paramAttachment;

    std::atomic<int> openEditorCount { 0 };
    FFTProcessor fftProcessorPre;
    FFTProcessor fftProcessorPost;
    FFTProcessor fftProcessorSidechain;
    ViewSettings view;

    LevelMeterData levelMeterData;

    // Latency-compensated bypass (lookahead delays the processed signal)
    pfs::HostBypass hostBypass;

    // Shares this track's spectrum with the other Advanced plugins
    pfs::TrackLink trackLink { pfs::link::PluginKind::multiband };

    PresetManager presetManager;
    pfs::ProgramChange& programs = presetManager.offerProgramChange();
    MIDILearnManager midiLearnManager;

    // The settings of the A/B slot you do not hear
    juce::ValueTree otherSlot;
    juce::CriticalSection slotLock;     // hosts may save from another thread
    std::atomic<bool> activeSlotIsA { true };

    // Undo history of user edits only (gestures, band edits and preset loads),
    // never host automation or MIDI. Created after the parameters.
    std::unique_ptr<ParameterUndo> parameterUndo;

    // Lets the windows of the other Advanced plugins show and change the settings
    // of this one. Goes first, because it uses everything above.
    pfs::HostTrack hostTrack;
    std::unique_ptr<pfs::SettingsPublisher> settingsPublisher;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR ( AdvancedMBProcessor )
};
