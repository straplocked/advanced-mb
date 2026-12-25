/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "MultibandEngine.h"
#include <pfs_core/pfs_core.h>
#include <array>

/**
 * @brief MultibandEngine run at 1x, 2x or 4x the host sample rate.
 *
 * One engine is prepared per factor in prepare(), so the Oversampling
 * setting can change at run time without allocating. Up/down sampling uses
 * the shared linear-phase pfs::Oversampler (integer latency, so host delay
 * compensation stays exact). Oversampling lets the band gain changes and the
 * crossover run above the audio band, which cuts the aliasing that fast
 * attack/release settings add to bright material.
 *
 * Switching factor restarts the newly selected engine from silence.
 */
class OversampledEngine
{
public:
    static constexpr int kMaxFactorIndex = 2; // 4x

    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset();

    /** Audio thread. Picks the engine for params.oversampleIndex and passes the parameters on.

        Changes that would make the output jump (processing mode, oversampling,
        lookahead, slopes, a band's stereo mode, audition, solo or mute) wait until the output has
        been faded out for 5 ms, and are faded in again once the new path
        delivers audio. */
    void updateParameters (const MultibandParameters& params);

    void process (juce::AudioBuffer<float>& buffer, const juce::AudioBuffer<float>* sidechain = nullptr);

    /** Total latency at the host rate: engine (lookahead / linear phase) plus oversampling filters. */
    int getLatencySamples() const;

    /** Upper bound of getLatencySamples() over every setting (valid after prepare()). */
    int getMaxLatencySamples() const { return maxLatency; }

    int getFactorIndex() const noexcept { return activeIndex; }

    MultibandEngine& getActiveEngine() noexcept { return engines[(size_t) activeIndex]; }
    const MultibandEngine& getActiveEngine() const noexcept { return engines[(size_t) activeIndex]; }

    float getBandGainReduction (int band) const { return getActiveEngine().getBandGainReduction (band); }
    float getBandDetectorLevel (int band) const { return getActiveEngine().getBandDetectorLevel (band); }

private:
    /** The settings that can't be changed without a jump in the output. */
    struct Structure
    {
        int oversampleIndex = 0, processMode = 0;
        float lookaheadMs = 0.0f;
        std::array<int, Constants::kMaxBands> stereoMode {};
        std::array<bool, Constants::kMaxBands> audition {}, solo {}, mute {};
        /** Slopes of a band's edges. Unused bands count as 24 dB/oct, so adding
            a band with the usual slopes needs no fade. */
        std::array<std::array<int, 2>, Constants::kMaxBands> slopes { { { 3, 3 }, { 3, 3 }, { 3, 3 }, { 3, 3 }, { 3, 3 }, { 3, 3 } } };
        bool operator== (const Structure&) const = default;
    };

    enum class Fade { none, out, in };

    static Structure structureOf (const MultibandParameters& params);
    void apply (const MultibandParameters& params);
    void finishFade();
    void applyFade (juce::AudioBuffer<float>& io);
    void processChunk (juce::AudioBuffer<float>& io, const juce::AudioBuffer<float>* sidechain);

    std::array<MultibandEngine, kMaxFactorIndex + 1> engines;
    pfs::Oversampler<kMaxFactorIndex> oversampler, scOversampler;

    MultibandParameters pending;
    Structure applied;
    Fade fade = Fade::none;
    float fadeGain = 1.0f;
    float fadeStep = 0.004f;
    int fadeHoldSamples = 0;
    bool processedSinceReset = false;

    int activeIndex = 0;
    int maxBlock = 512;
    int channels = 2;
    int maxLatency = 0;
    bool prepared = false;
};
