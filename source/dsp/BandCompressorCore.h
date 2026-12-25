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
#include <array>
#include <atomic>
#include <vector>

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

    // Routing (handled by MultibandEngine)
    int stereoMode = 0;        // 0 = L/R, 1 = Mid/Side
    int scMode = 0;            // 0 = Band (detector follows the band), 1 = Free (scFreqLo..scFreqHi)
    float scFreqLo = 20.0f;
    float scFreqHi = 20000.0f;
    bool scExternal = false;   // detector fed from the sidechain bus
    bool audition = false;     // monitor this band's detector signal

    bool solo = false, mute = false;
    float msFocus = 0.0f;      // -100 mid only .. 0 both .. +100 side only
    float msBalance = 0.0f;    // dB: < 0 turns the side down, > 0 the mid
    bool adaptive = false;     // program-dependent attack and release

    /** Mid and side are worked on separately, so the band runs on M/S audio. */
    bool usesMidSide() const { return stereoMode == 1 || msFocus != 0.0f; }
};

class BandCompressorCore
{
public:
    BandCompressorCore() = default;

    void prepare(double sampleRate, int maxBlockSize, int rateMultiplier = 1);
    void reset();

    void updateParameters(const BandCompressorParameters& params);

    // Process a band buffer in-place, returns the block's signed gain change in dB.
    // If detector is given, levels are measured on it instead of on buffer.
    float process(juce::AudioBuffer<float>& buffer, const juce::AudioBuffer<float>* detector = nullptr);

    /** Signed gain change of the last block in dB (negative = cut,
        positive = boost). Safe to call from the UI thread. */
    float getCurrentGainReduction() const { return currentGainReductionDB.load (std::memory_order_relaxed); }

    /** Peak detector level of the last block in dBFS (what the threshold is
        compared against). Safe to call from the UI thread. */
    float getCurrentDetectorLevel() const { return currentDetectorDB.load (std::memory_order_relaxed); }

    /** Per-sample linear gain (incl. band output gain) applied by the last
        process() call, or nullptr if the band was bypassed / not processed.
        Used to apply the same gain curve to a crossfade path. */
    const float* getLastGains (int channel) const noexcept;
    int getLastNumSamples() const noexcept { return lastNumSamples; }
    void clearLastGains() noexcept { lastNumSamples = 0; }
    /** For a band that was just removed: its last gains stand still while the
        old layout fades out. */
    void holdLastGains (int numSamples) noexcept;
    float getHeldGain (int channel) const noexcept { return heldGains[(size_t) channel]; }

    /** Gain of the mid (0) or side (1) that still has to be applied after
        getLastGains(), or nullptr if there is none: an L/R band with a
        mid/side balance. (On M/S audio the balance is part of the gains.) */
    const float* getBalanceGains (int channel) const noexcept
    {
        return lastNumSamples > 0 && balanceSeparate ? balanceBuffers[(size_t) channel].data() : nullptr;
    }

private:
    LevelDetector levelDetectorL, levelDetectorR;
    GainComputer gainComputer;
    EnvelopeFollower envelopeL, envelopeR;

    float stereoLink = 100.0f;
    // Ramps in dB: a linear ramp over tens of dB crosses the last ones in a few samples.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> outputGainLinear { 1.0f };
    juce::SmoothedValue<float> enabledMix { 1.0f };     // fades the band's gain in and out when it is switched
    std::atomic<float> currentGainReductionDB { 0.0f };
    std::atomic<float> currentDetectorDB { -100.0f };
    std::array<std::vector<float>, 2> gainBuffers, balanceBuffers;
    bool midSide = false, balanceSeparate = false;
    juce::SmoothedValue<float> focus { 0.0f };
    std::array<juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative>, 2> balance { 1.0f, 1.0f };
    std::array<float, 2> heldGains { 1.0f, 1.0f }, heldBalance { 1.0f, 1.0f };
    int lastNumSamples = 0;
    bool enabled = true;

    double currentSampleRate = 44100.0;
};
