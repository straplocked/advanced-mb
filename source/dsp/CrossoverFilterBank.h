/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include "LinkwitzRileyFilter.h"
#include "../utils/Constants.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>

class CrossoverFilterBank
{
public:
    CrossoverFilterBank() = default;

    void prepare(double sampleRate, int maxBlockSize, int numChannels);
    void reset();

    void setNumBands(int n);

    /** Set band count, crossover frequencies and slopes in one go. When the band
        count changes, filter/allpass states are carried over for crossovers
        whose frequency is unchanged so the untouched parts of the spectrum stay
        continuous (no reset click). Allocation free. */
    void configure(int newNumBands, const float* frequencies, const int* slopes) noexcept;
    void setCrossoverFrequency(int index, float hz);
    void setCrossoverSlope(int index, int slopeIndex);

    // Split input into region outputs (up to kMaxRegions).
    // The band outputs are phase-compensated so their plain sum is a
    // magnitude-flat allpass of the input. bandOutputs must already hold at
    // least numSamples samples (no allocation happens here). numSamples is
    // passed separately because the input is usually a work buffer sized for
    // the largest block, not for the current one.
    void process(const juce::AudioBuffer<float>& input,
                 std::array<juce::AudioBuffer<float>, Constants::kMaxRegions>& bandOutputs,
                 int numSamples) noexcept;

    int getNumBands() const { return numBands; }
    float getCrossoverFrequency(int index) const;
    int getCrossoverSlope(int index) const;

private:
    int numBands = 1;
    bool hasProcessed = false; // false right after prepare()/reset()
    int maxBlock = 512;
    int channels = 2;
    double sampleRate = 44100.0;

    // Per-channel crossover filters (sized for region crossovers)
    std::array<std::array<LinkwitzRileyFilter, Constants::kMaxRegionCrossovers>, 2> crossovers;

    // Scratch copies used by configure() to remap states (kept as members so
    // the audio thread does not need large stack frames).
    std::array<std::array<LinkwitzRileyFilter, Constants::kMaxRegionCrossovers>, 2> scratchCrossovers;

    // Phase compensation: band b passes through the allpass of every crossover
    // above it (b+1 .. N-2) so all bands share the same phase response.
    std::array<std::array<std::array<LinkwitzRileyFilter::AllpassState, Constants::kMaxRegionCrossovers>,
                          Constants::kMaxRegions>, 2> allpassStates, scratchAllpass;
};
