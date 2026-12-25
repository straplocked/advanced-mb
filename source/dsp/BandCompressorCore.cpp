/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "BandCompressorCore.h"
#include "../utils/Constants.h"
#include <cmath>
#include <algorithm>

void BandCompressorCore::prepare(double sampleRate, int maxBlockSize, int rateMultiplier)
{
    currentSampleRate = sampleRate;

    levelDetectorL.prepare(sampleRate, rateMultiplier);
    levelDetectorR.prepare(sampleRate, rateMultiplier);
    envelopeL.prepare(sampleRate);
    envelopeR.prepare(sampleRate);

    for (auto& g : gainBuffers)
        g.assign((size_t) std::max(maxBlockSize, 1), 1.0f);
    for (auto& g : balanceBuffers)
        g.assign((size_t) std::max(maxBlockSize, 1), 1.0f);
    focus.reset(sampleRate, 0.02);
    for (auto& b : balance)
        b.reset(sampleRate, 0.02);

    outputGainLinear.reset(sampleRate, 0.02);
    enabledMix.reset(sampleRate, 0.02);

    reset();
}

void BandCompressorCore::reset()
{
    levelDetectorL.reset();
    levelDetectorR.reset();
    envelopeL.reset();
    envelopeR.reset();
    currentGainReductionDB.store(0.0f);
    currentDetectorDB.store(-100.0f);
    outputGainLinear.setCurrentAndTargetValue(outputGainLinear.getTargetValue());
    enabledMix.setCurrentAndTargetValue(enabled ? 1.0f : 0.0f);
    focus.setCurrentAndTargetValue(focus.getTargetValue());
    for (auto& b : balance)
        b.setCurrentAndTargetValue(b.getTargetValue());
    lastNumSamples = 0;
}

void BandCompressorCore::holdLastGains(int numSamples) noexcept
{
    lastNumSamples = std::min(numSamples, (int) gainBuffers[0].size());
    for (size_t ch = 0; ch < 2; ++ch)
    {
        std::fill_n(gainBuffers[ch].begin(), lastNumSamples, heldGains[ch]);
        std::fill_n(balanceBuffers[ch].begin(), lastNumSamples, heldBalance[ch]);
    }
}

const float* BandCompressorCore::getLastGains(int channel) const noexcept
{
    if (lastNumSamples <= 0)
        return nullptr;
    return gainBuffers[(size_t) std::clamp(channel, 0, 1)].data();
}

void BandCompressorCore::updateParameters(const BandCompressorParameters& params)
{
    enabled = params.enabled;
    enabledMix.setTargetValue(enabled ? 1.0f : 0.0f);
    stereoLink = params.stereoLink;

    gainComputer.setParameters(params.threshold, params.ratio, params.knee, params.range);
    gainComputer.setExpandMode(params.expandMode);
    envelopeL.setGainRisesWithLevel(gainComputer.gainRisesWithLevel());
    envelopeR.setGainRisesWithLevel(gainComputer.gainRisesWithLevel());

    envelopeL.setAdaptive(params.adaptive);
    envelopeR.setAdaptive(params.adaptive);

    midSide = params.usesMidSide();
    focus.setTargetValue(params.msFocus * 0.01f);
    const auto balanceGain = [] (float cut)
    {
        return cut <= 0.0f ? 1.0f : cut >= Constants::kMaxMsBalance ? 0.01f : MathUtils::dbToLinear(-cut);
    };
    balance[0].setTargetValue(balanceGain(params.msBalance));
    balance[1].setTargetValue(balanceGain(-params.msBalance));

    float totalOutputDB = params.outputGain;
    if (params.autoGain)
        totalOutputDB += gainComputer.computeAutoMakeupGain();
    outputGainLinear.setTargetValue(MathUtils::dbToLinear(totalOutputDB));

    envelopeL.setAttackMs(params.attackMs);
    envelopeL.setReleaseMs(params.releaseMs);
    envelopeL.setBandFrequency(params.bandFrequency);

    envelopeR.setAttackMs(params.attackMs);
    envelopeR.setReleaseMs(params.releaseMs);
    envelopeR.setBandFrequency(params.bandFrequency);
}

float BandCompressorCore::process(juce::AudioBuffer<float>& buffer, const juce::AudioBuffer<float>* detector)
{
    lastNumSamples = 0;

    if (!enabled && !enabledMix.isSmoothing())
    {
        currentGainReductionDB.store(0.0f, std::memory_order_relaxed);
        currentDetectorDB.store(-100.0f, std::memory_order_relaxed);
        heldGains = heldBalance = { 1.0f, 1.0f };
        balanceSeparate = false;
        return 0.0f;
    }

    const int numSamples = std::min(buffer.getNumSamples(), (int) gainBuffers[0].size());
    if (numSamples <= 0 || buffer.getNumChannels() <= 0)
        return 0.0f;

    float* gainsL = gainBuffers[0].data();
    float* gainsR = gainBuffers[1].data();
    const int numChannels = buffer.getNumChannels();
    const bool isStereo = numChannels >= 2;

    float peakGR = 0.0f;      // signed gain change with the largest magnitude
    float peakLevelDB = -100.0f;

    float* leftData = buffer.getWritePointer(0);
    float* rightData = isStereo ? buffer.getWritePointer(1) : nullptr;

    const float* detL = leftData;
    const float* detR = rightData;
    if (detector != nullptr && detector->getNumChannels() > 0 && detector->getNumSamples() >= numSamples)
    {
        detL = detector->getReadPointer(0);
        detR = isStereo ? detector->getReadPointer(std::min(1, detector->getNumChannels() - 1)) : nullptr;
    }

    const bool useFocus = isStereo && (focus.isSmoothing() || focus.getTargetValue() != 0.0f);
    const bool useBalance = isStereo && (balance[0].isSmoothing() || balance[1].isSmoothing()
                                         || balance[0].getTargetValue() != 1.0f || balance[1].getTargetValue() != 1.0f);
    balanceSeparate = useBalance && ! midSide;

    for (int i = 0; i < numSamples; ++i)
    {
        // 1. Detect level (L and R separately) -- returns dB already
        float levelDBL = levelDetectorL.processSample(detL[i]);
        float levelDBR = isStereo ? levelDetectorR.processSample(detR[i]) : levelDBL;

        // 2. Apply stereo linking (blend L/R levels based on stereoLink %)
        float linkFactor = stereoLink * 0.01f; // 0.0 to 1.0
        float linkedDBL, linkedDBR;

        if (linkFactor >= 1.0f)
        {
            // Full link: use max of both channels
            float maxDB = std::max(levelDBL, levelDBR);
            linkedDBL = maxDB;
            linkedDBR = maxDB;
        }
        else if (linkFactor <= 0.0f)
        {
            // No link: independent channels
            linkedDBL = levelDBL;
            linkedDBR = levelDBR;
        }
        else
        {
            // Partial link: blend between independent and max
            float maxDB = std::max(levelDBL, levelDBR);
            linkedDBL = levelDBL + linkFactor * (maxDB - levelDBL);
            linkedDBR = levelDBR + linkFactor * (maxDB - levelDBR);
        }

        // Mid only / side only: fade from "both, linked" to triggering from, and
        // working on, one of the two.
        const float f = useFocus ? focus.getNextValue() : 0.0f;
        if (f != 0.0f)
        {
            const float amount = std::abs(f);
            const float own = f < 0.0f ? levelDBL : levelDBR;
            linkedDBL += amount * (own - linkedDBL);
            linkedDBR += amount * (own - linkedDBR);
        }

        peakLevelDB = std::max(peakLevelDB, std::max(linkedDBL, linkedDBR));

        // 3. Compute the signed gain change via GainComputer
        float grL = gainComputer.computeGainChange(linkedDBL);
        float grR = gainComputer.computeGainChange(linkedDBR);

        // 4. Smooth via EnvelopeFollower
        float smoothedGRL = envelopeL.processSample(grL);
        float smoothedGRR = isStereo ? envelopeR.processSample(grR) : smoothedGRL;

        if (f < 0.0f)
            smoothedGRR *= 1.0f + f;
        else if (f > 0.0f)
            smoothedGRL *= 1.0f - f;

        // 5. Apply gain reduction to the buffer samples
        float gainL = MathUtils::dbToLinear(smoothedGRL);
        float gainR = MathUtils::dbToLinear(smoothedGRR);

        // 6. Combine with (smoothed) band output gain and apply
        const float out = outputGainLinear.getNextValue();
        gainL *= out;
        gainR *= out;
        if (enabledMix.isSmoothing() || !enabled)
        {
            // Switched on or off: fade the gain in dB, starting and ending gently.
            const float x = enabledMix.getNextValue();
            const float mix = x * x * (3.0f - 2.0f * x);
            gainL = std::pow(gainL, mix);
            gainR = std::pow(gainR, mix);
        }
        if (useBalance)
        {
            const float mid = balance[0].getNextValue(), side = balance[1].getNextValue();
            if (balanceSeparate)
            {
                balanceBuffers[0][(size_t) i] = mid;
                balanceBuffers[1][(size_t) i] = side;
            }
            else
            {
                gainL *= mid;
                gainR *= side;
            }
        }
        if (!isStereo)
            gainR = gainL;
        gainsL[i] = gainL;
        gainsR[i] = gainR;

        leftData[i] *= gainL;
        if (isStereo)
            rightData[i] *= gainR;
        if (balanceSeparate)
        {
            const float m = 0.5f * (leftData[i] + rightData[i]) * balanceBuffers[0][(size_t) i];
            const float s = 0.5f * (leftData[i] - rightData[i]) * balanceBuffers[1][(size_t) i];
            leftData[i] = m + s;
            rightData[i] = m - s;
        }

        // 7. Track the gain change for metering (largest magnitude wins)
        float sampleGR = smoothedGRL;
        if (isStereo && std::abs(smoothedGRR) > std::abs(sampleGR))
            sampleGR = smoothedGRR;
        if (std::abs(sampleGR) > std::abs(peakGR))
            peakGR = sampleGR;
    }

    lastNumSamples = numSamples;
    heldGains = { gainsL[numSamples - 1], gainsR[numSamples - 1] };
    if (balanceSeparate)
        heldBalance = { balanceBuffers[0][(size_t) numSamples - 1], balanceBuffers[1][(size_t) numSamples - 1] };
    currentGainReductionDB.store(peakGR, std::memory_order_relaxed);
    currentDetectorDB.store(std::max(peakLevelDB, -100.0f), std::memory_order_relaxed);
    return peakGR;
}
