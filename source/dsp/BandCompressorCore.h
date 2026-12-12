/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include "LevelDetector.h"
#include "GainComputer.h"
#include "EnvelopeFollower.h"
#include "../utils/MathUtils.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>

struct BandCompressorParameters
{
    float threshold = -20.0f;
    float ratio = 4.0f;
    float knee = 6.0f;
    float range = -30.0f;            // sign = direction (Pro-MB style)
    float attackMs = 5.0f;
    float releaseMs = 100.0f;
    float outputGain = 0.0f;
    float stereoLink = 100.0f;
    float lookaheadMs = 0.0f;
    float bandFrequency = 1000.0f; // center freq for envelope scaling
    bool expandMode = false;
    bool enabled = true;
    bool autoGain = false;
};

class BandCompressorCore
{
public:
    BandCompressorCore() = default;

    void prepare(double sampleRate, int maxBlockSize);
    void reset();

    void updateParameters(const BandCompressorParameters& params);

    // Process a band buffer in-place, returns the block's gain change in dB
    float process(juce::AudioBuffer<float>& buffer);

    /** Signed gain change of the last block in dB (negative = cut,
        positive = boost). Safe to call from the UI thread. */
    float getCurrentGainReduction() const { return currentGainReductionDB.load(std::memory_order_relaxed); }

    /** Peak detector level of the last block in dBFS (what the threshold is
        compared against). Safe to call from the UI thread. */
    float getCurrentDetectorLevel() const { return currentDetectorDB.load(std::memory_order_relaxed); }

private:
    LevelDetector levelDetectorL, levelDetectorR;
    GainComputer gainComputer;
    EnvelopeFollower envelopeL, envelopeR;

    float stereoLink = 100.0f;
    float outputGainLinear = 1.0f;
    std::atomic<float> currentGainReductionDB { 0.0f };
    std::atomic<float> currentDetectorDB { -100.0f };
    bool enabled = true;

    double currentSampleRate = 44100.0;
};
