/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include "CrossoverFilterBank.h"
#include "BandCompressorCore.h"
#include "MidSideProcessor.h"
#include "DelayLine.h"
#include "LinearPhaseCrossover.h"
#include "DynamicPhaseEQ.h"
#include "../utils/Constants.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>

struct MultibandParameters
{
    static constexpr std::array<int, Constants::kMaxRegionCrossovers> filled(int value)
    {
        std::array<int, Constants::kMaxRegionCrossovers> a {};
        for (auto& v : a)
            v = value;
        return a;
    }

    int numBands = 0;
    int processMode = 0; // 0=dynamic, 1=linear, 2=minimum (see processChunk)
    int oversampleIndex = 0;
    int analyzerMode = 0;
    float globalOutput = 0.0f;
    float mix = 100.0f;
    float inputGain = 0.0f;   // dB
    float inputPan = 0.0f;    // -100 left .. +100 right
    float outputPan = 0.0f;
    std::array<int, Constants::kMaxBands> slotOrder = {0, 1, 2, 3, 4, 5};

    struct CrossoverParams {
        float frequency = 1000.0f;
        int slope = 3; // 24 dB/oct
    };
    // Legacy crossover params (kept for preset compat)
    std::array<CrossoverParams, Constants::kMaxCrossovers> crossovers;

    std::array<BandCompressorParameters, Constants::kMaxBands> bands;

    // Region-based processing data
    int numRegions = 0;
    std::array<int, Constants::kMaxRegions> regionSlotMap {};       // -1 = gap
    std::array<float, Constants::kMaxRegionCrossovers> regionCrossoverFreqs {};
    std::array<int, Constants::kMaxRegionCrossovers> regionCrossoverSlopes = filled(3); // 24 dB/oct
    bool regionSnapshotValid = true; // false: region fields may be torn, keep the previous layout
};

class MultibandEngine
{
public:
    MultibandEngine() = default;

    /** @param rateMultiplier  oversampling factor this engine runs at (1 = host rate). */
    void prepare(double sampleRate, int maxBlockSize, int numChannels, int rateMultiplier = 1);
    void reset();

    void updateParameters(const MultibandParameters& params);
    /** Process in place. sidechain (optional) is the external sidechain bus
        with the same number of samples; used by bands with SC External on. */
    void process(juce::AudioBuffer<float>& buffer, const juce::AudioBuffer<float>* sidechain = nullptr);

    /** Latency actually introduced by process(): the band lookahead (largest
        lookahead of the active bands) plus, in Linear Phase mode, the FFT
        crossover's delay. Dynamic/Minimum Phase are zero latency. */
    int getLatencySamples() const;

    /** Upper bound of getLatencySamples() at a sample rate (for bypass delay sizing). */
    static int getMaxLatencySamples(double sampleRate);

    /** Length of the crossfade used when bands are added/removed. */
    static constexpr double kTopologyFadeSeconds = 0.03;

    // Per-band gain reduction for metering
    float getBandGainReduction(int bandIndex) const;

    // Per-band detector level (dBFS) for the threshold display
    float getBandDetectorLevel(int bandIndex) const;

private:
    static bool isPassThrough(int nRegions, const std::array<int, Constants::kMaxRegions>& map) noexcept
    {
        return nRegions <= 0 || (nRegions == 1 && map[0] < 0);
    }

    void processChunk(float* const* channels, int numChannels, int numSamples,
                      const float* const* scChannels, int scNumChannels) noexcept;

    /** Build the detector signal for a band (external sidechain and/or the
        Free-mode filter). Returns nullptr when the band's own audio is used. */
    const juce::AudioBuffer<float>* prepareDetector(int slot, int region, const juce::AudioBuffer<float>& bandAudio,
                                                    bool midSide, int numChannels, int numSamples) noexcept;

    int lookaheadSamplesFor(int slot) const noexcept;

    /** Linear-phase mode: split inputCopy into regionBuffers (audio path,
        lookahead-delayed) and lookaheadRegionBuffers (detectors). */
    bool isActive(int slot) const noexcept;
    void fadeRemovedBand(int slot, juce::AudioBuffer<float>& audio, int numChannels, int numSamples) noexcept;
    void splitLinearPhase(int numChannels, int numSamples) noexcept;

    /** Splits `in` with `bank`, writes the phase-aligned unprocessed sum to
        `dryOut` and the processed sum to `wetOut`. When useLastGains is true
        the band compressors are not run; their last gain curves are applied
        instead (used for the outgoing path of a topology crossfade). */
    void renderTopology(CrossoverFilterBank* bank,
                        std::array<juce::AudioBuffer<float>, Constants::kMaxRegions>& regions,
                        int nRegions, const std::array<int, Constants::kMaxRegions>& map,
                        const juce::AudioBuffer<float>& in,
                        juce::AudioBuffer<float>& dryOut, juce::AudioBuffer<float>& wetOut,
                        bool useLastGains, int numChannels, int numSamples,
                        DynamicPhaseEQ* dynamicPhase) noexcept;

    CrossoverFilterBank crossoverBank;
    CrossoverFilterBank fadeBank;
    // Dynamic Phase (process_mode == 0): band gains applied as shelves to the input.
    DynamicPhaseEQ dynamicEQ, fadeDynamicEQ;
    std::array<BandCompressorCore, Constants::kMaxBands> bandCompressors;
    std::array<BandCompressorParameters, Constants::kMaxBands> bandParams {};

    // Sidechain / detector filtering per slot: [slot][channel][0 = HP, 1 = LP]
    std::array<std::array<std::array<LinkwitzRileyFilter, 2>, 2>, Constants::kMaxBands> detectorFilters;
    std::array<juce::AudioBuffer<float>, Constants::kMaxBands> detectorBuffers;
    juce::AudioBuffer<float> sidechainCopy, auditionBuffer;
    bool hasSidechain = false;
    bool auditionActive = false;

    // Solo and mute: while one is on, the output is the plain sum of the bands
    // that should be heard (in Dynamic Phase too).
    bool soloActive = false, monitoring = false;
    bool isHeard(int slot) const noexcept
    {
        if (slot < 0)
            return ! soloActive;
        const auto& b = bandParams[(size_t) slot];
        return ! b.mute && (b.solo || ! soloActive);
    }

    // Lookahead: the audio path is delayed by lookaheadSamples while the
    // detectors see the undelayed signal (split by lookaheadBank), delayed by
    // (lookaheadSamples - band lookahead).
    int lookaheadSamples = 0;
    int maxLookaheadSamples = 0;
    CrossoverFilterBank lookaheadBank;
    std::array<juce::AudioBuffer<float>, Constants::kMaxRegions> lookaheadRegionBuffers;
    std::array<DelayLine, 2> inputDelay;
    std::array<std::array<DelayLine, 2>, Constants::kMaxBands> detectorDelay;
    juce::AudioBuffer<float> delayedInput;

    // Linear-phase mode (process_mode == 1)
    int processMode = 0;
    LinearPhaseCrossover linearPhaseBank;
    std::array<juce::AudioBuffer<float>, LinearPhaseCrossover::kNumKeys> linearPhaseKeyBuffers;
    std::array<std::array<DelayLine, 2>, LinearPhaseCrossover::kNumKeys> keyDelay;

    std::array<juce::AudioBuffer<float>, Constants::kMaxRegions> regionBuffers;
    std::array<juce::AudioBuffer<float>, Constants::kMaxRegions> fadeRegionBuffers;
    juce::AudioBuffer<float> inputCopy, dryBuffer, wetBuffer, fadeDryBuffer, fadeWetBuffer;

    int numRegions = 0;
    std::array<int, Constants::kMaxRegions> currentRegionSlotMap {};
    std::array<float, Constants::kMaxRegionCrossovers> currentCrossoverFreqs {};
    std::array<int, Constants::kMaxRegionCrossovers> currentCrossoverSlopes {};

    // Outgoing topology during a crossfade
    int fadeNumRegions = 0;
    std::array<int, Constants::kMaxRegions> fadeRegionSlotMap {};
    int fadeSamplesRemaining = 0;
    std::array<int, Constants::kMaxBands> releaseSamples {};    // linear phase: fading a removed band's gain
    int fadeLengthSamples = 1;

    bool prepared = false;
    int currentRateMultiplier = 1;
    bool processedSinceReset = false;
    juce::SmoothedValue<float> globalOutputGain { 1.0f };
    juce::SmoothedValue<float> mixAmount { 1.0f };
    /** Gain and balance of the left and right channel. */
    using StereoGain = std::array<juce::SmoothedValue<float>, 2>;
    StereoGain inputGains { 1.0f, 1.0f }, outputPans { 1.0f, 1.0f };
    static void applyStereoGain(StereoGain& gains, float* const* channels, int numChannels, int numSamples) noexcept;

    double currentSampleRate = 44100.0;
    int currentBlockSize = 512;
    int currentChannels = 2;
};
