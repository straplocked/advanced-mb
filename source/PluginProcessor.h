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

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram ( int ) override {}
    const juce::String getProgramName ( int ) override { return {}; }
    void changeProgramName ( int, const juce::String& ) override {}

    void getStateInformation ( juce::MemoryBlock& destData ) override;
    void setStateInformation ( const void* data, int sizeInBytes ) override;

    //==============================================================================
    // Accessors for the editor and other components
    //==============================================================================

    juce::AudioProcessorValueTreeState& getAPVTS() { return apvts; }
    MultibandEngine& getMultibandEngine() { return multibandEngine.getActiveEngine(); }
    OversampledEngine& getOversampledEngine() { return multibandEngine; }
    MultibandParameterAttachment& getParameterAttachment() { return paramAttachment; }
    juce::UndoManager& getUndoManager() { return undoManager; }
    LevelMeterData& getLevelMeterData() { return levelMeterData; }
    PresetManager& getPresetManager() { return presetManager; }
    BandManager& getBandManager() { return bandManager; }
    MIDILearnManager& getMIDILearnManager() { return midiLearnManager; }

    // FFT data access for analyzer
    /** Editor lifetime hooks. The spectrum analyzer FFTs only run while at
        least one editor is open, so closed instances cost no analyzer CPU. */
    void editorOpened() noexcept { openEditorCount.fetch_add ( 1, std::memory_order_relaxed ); }
    void editorClosed() noexcept { openEditorCount.fetch_sub ( 1, std::memory_order_relaxed ); }
    bool isEditorOpen() const noexcept { return openEditorCount.load ( std::memory_order_relaxed ) > 0; }

    FFTProcessor& getPreFFT();
    FFTProcessor& getPostFFT();

    // Per-band gain reduction for metering in the editor
    float getBandGainReduction ( int bandIndex ) const;
    float getBandDetectorLevel ( int bandIndex ) const;

    // A/B state comparison
    void copyToA();
    void copyToB();
    void swapAB();
    bool isSlotAActive() const { return activeSlotIsA; }

private:
    void process ( juce::AudioBuffer<float>&, const juce::MidiBuffer&, bool bypassed );
    void render ( juce::AudioBuffer<float>&, const juce::MidiBuffer& );

    juce::UndoManager undoManager { 30000, 30 };
    juce::AudioProcessorValueTreeState apvts;

    OversampledEngine multibandEngine;   // MultibandEngine at 1x / 2x / 4x
    BandManager bandManager;
    MultibandParameterAttachment paramAttachment;

    std::atomic<int> openEditorCount { 0 };
    FFTProcessor fftProcessorPre;
    FFTProcessor fftProcessorPost;

    LevelMeterData levelMeterData;

    // Latency-compensated bypass (lookahead delays the processed signal)
    pfs::HostBypass hostBypass;

    PresetManager presetManager;
    MIDILearnManager midiLearnManager;

    // A/B state storage
    juce::MemoryBlock stateSlotA;
    juce::MemoryBlock stateSlotB;
    bool activeSlotIsA = true;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR ( AdvancedMBProcessor )
};
