/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include "../utils/Constants.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <memory>
#include <vector>

/**
 * Linear-phase crossover (FFT overlap-save, frequency-sampled zero-phase
 * kernels).
 *
 * Every region gets a zero-phase magnitude response built from
 * Linkwitz-Riley-shaped magnitudes |LP| = 1 / (1 + (f/fc)^p), |HP| = 1 - |LP|
 * (p = slope / 6), chained like the IIR cascade, so the magnitudes of all
 * regions add up to exactly 1. The kernels are truncated with one common
 * window, therefore the regions sum to a pure delay of getLatencySamples()
 * (exactly, up to float rounding) whatever the band layout.
 *
 * Gaps are merged into one kernel and one inverse FFT; user bands get one
 * each, so the cost is (bands + 1) inverse FFTs per channel per hop.
 *
 * Kernel changes (crossover moves, bands added/removed) are crossfaded over
 * one hop per band identity (slot); a band that disappears fades out into
 * the gap output, so the sum stays a pure delay even during the change.
 * Allocation happens only in prepare().
 */
class LinearPhaseCrossover
{
public:
    LinearPhaseCrossover() = default;

    void prepare (double sampleRate, int numChannels);
    void reset();

    /** Region layout: slot per region (-1 = gap), region crossover
        frequencies and slope indices (0..5 = 6..48 dB/oct). Cheap if unchanged. */
    void configure (int numRegions, const std::array<int, Constants::kMaxRegions>& slotMap,
                    const float* crossoverFreqs, const int* crossoverSlopes) noexcept;

    static constexpr int kNumKeys = Constants::kMaxBands + 1; // slots 0..5, gaps = 6
    static constexpr int kGapKey = Constants::kMaxBands;

    /** Split input into per-key outputs: keyOutputs[s] is the audio of the
        band in slot s, keyOutputs[kGapKey] all gaps together. Outputs are
        keyed by band identity (not region index) so they stay attached to
        the right compressor while the layout changes. All outputs are
        delayed by getLatencySamples(); their sum is the delayed input.
        keyOutputs must hold at least input.getNumSamples() samples. */
    void process (const juce::AudioBuffer<float>& input,
                  std::array<juce::AudioBuffer<float>, kNumKeys>& keyOutputs) noexcept;

    int getLatencySamples() const noexcept { return hopSize + kernelSize / 2; }

    /** Latency this class will have at the given sample rate. */
    static int latencyForSampleRate (double sampleRate);

private:
    static int kernelSizeFor (double sampleRate);

    void computeHop() noexcept;
    void rebuildKernels() noexcept;

    double sampleRate = 44100.0;
    int channels = 2;
    int kernelSize = 4096; // window length K + 1 taps, centre at K/2
    int hopSize = 1024;
    int fftSize = 8192;
    int fftOrder = 13;

    std::unique_ptr<juce::dsp::FFT> fft;

    // Layout (current and as used by the kernels)
    int numRegions = 0;
    std::array<int, Constants::kMaxRegions> slotMap {};
    std::array<float, Constants::kMaxRegionCrossovers> freqs {};
    std::array<int, Constants::kMaxRegionCrossovers> slopes {};
    bool layoutDirty = true;

    // Kernel spectra per key, 2 * fftSize floats (JUCE real-only layout)
    std::array<std::vector<float>, kNumKeys> spectra, oldSpectra;
    std::array<bool, kNumKeys> keyActive {}, oldKeyActive {};
    bool crossfadePending = false;
    bool hasKernels = false;
    float inverseScale = 1.0f;

    // Streaming state
    std::array<std::vector<float>, 2> history;     // last fftSize input samples
    std::array<std::vector<float>, 2> inFifo;      // hopSize
    std::array<std::array<std::vector<float>, 2>, kNumKeys> outFifo; // per key, hopSize
    int fifoPos = 0;

    std::vector<float> work, inSpectrum, window;
    std::array<std::vector<float>, kNumKeys> keyMagnitude;
    std::vector<double> cumHP;
    std::vector<float> newOut, oldOut;
};
