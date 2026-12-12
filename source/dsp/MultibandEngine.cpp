/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "MultibandEngine.h"
#include "../utils/MathUtils.h"
#include <algorithm>
#include <cmath>

void MultibandEngine::prepare(double sampleRate, int maxBlockSize, int numChannels)
{
    currentSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;
    currentBlockSize = std::max(maxBlockSize, 1);
    currentChannels = std::clamp(numChannels, 1, 2);

    crossoverBank.prepare(currentSampleRate, currentBlockSize, currentChannels);
    fadeBank.prepare(currentSampleRate, currentBlockSize, currentChannels);

    for (auto& comp : bandCompressors)
        comp.prepare(currentSampleRate, currentBlockSize);

    for (auto& buf : regionBuffers)
        buf.setSize(currentChannels, currentBlockSize);
    for (auto& buf : fadeRegionBuffers)
        buf.setSize(currentChannels, currentBlockSize);

    for (auto* b : { &inputCopy, &dryBuffer, &wetBuffer, &fadeDryBuffer, &fadeWetBuffer })
        b->setSize(currentChannels, currentBlockSize);

    fadeLengthSamples = std::max(1, (int) std::round(kTopologyFadeSeconds * currentSampleRate));

    globalOutputGain.reset(currentSampleRate, 0.02);
    mixAmount.reset(currentSampleRate, 0.02);

    prepared = true;
    reset();
}

void MultibandEngine::reset()
{
    crossoverBank.reset();
    fadeBank.reset();

    for (auto& comp : bandCompressors)
        comp.reset();

    for (auto& buf : regionBuffers)
        buf.clear();
    for (auto& buf : fadeRegionBuffers)
        buf.clear();

    fadeSamplesRemaining = 0;
    processedSinceReset = false;
    globalOutputGain.setCurrentAndTargetValue(globalOutputGain.getTargetValue());
    mixAmount.setCurrentAndTargetValue(mixAmount.getTargetValue());
}

void MultibandEngine::updateParameters(const MultibandParameters& params)
{
    const int newNumRegions = std::clamp(params.numRegions, 0, Constants::kMaxRegions);

    globalOutputGain.setTargetValue(MathUtils::dbToLinear(params.globalOutput));
    mixAmount.setTargetValue(std::clamp(params.mix, 0.0f, 200.0f) * 0.01f);

    std::array<int, Constants::kMaxRegions> newMap;
    newMap.fill(-1);
    for (int i = 0; i < newNumRegions; ++i)
    {
        const int s = params.regionSlotMap[(size_t) i];
        newMap[(size_t) i] = (s >= 0 && s < Constants::kMaxBands) ? s : -1;
    }

    bool topologyChanged = newNumRegions != numRegions;
    for (int i = 0; i < newNumRegions && ! topologyChanged; ++i)
        topologyChanged = newMap[(size_t) i] != currentRegionSlotMap[(size_t) i];

    if (topologyChanged)
    {
        const bool wasThrough = isPassThrough(numRegions, currentRegionSlotMap);
        const bool isThrough = isPassThrough(newNumRegions, newMap);

        // No crossfade before the first block after prepare/reset: there is
        // no previous output to stay continuous with.
        if (prepared && processedSinceReset && ! (wasThrough && isThrough))
        {
            // Keep rendering the outgoing topology for a short crossfade.
            fadeBank = crossoverBank;
            fadeNumRegions = numRegions;
            fadeRegionSlotMap = currentRegionSlotMap;
            fadeSamplesRemaining = fadeLengthSamples;
        }

        // Slots entering the processing chain start from a clean detector.
        for (int i = 0; i < newNumRegions; ++i)
        {
            const int s = newMap[(size_t) i];
            if (s < 0)
                continue;
            bool wasActive = false;
            for (int j = 0; j < numRegions; ++j)
                wasActive = wasActive || currentRegionSlotMap[(size_t) j] == s;
            if (! wasActive)
                bandCompressors[(size_t) s].reset();
        }
    }

    numRegions = newNumRegions;
    currentRegionSlotMap = newMap;

    for (int i = 0; i < Constants::kMaxRegionCrossovers; ++i)
        currentCrossoverFreqs[(size_t) i] = params.regionCrossoverFreqs[(size_t) i];

    crossoverBank.configure(std::max(numRegions, 1), currentCrossoverFreqs.data(), params.regionCrossoverSlope);

    // Update band compressors — only those with active user bands
    for (int r = 0; r < numRegions; ++r)
    {
        const int slot = currentRegionSlotMap[(size_t) r];
        if (slot >= 0)
            bandCompressors[(size_t) slot].updateParameters(params.bands[(size_t) slot]);
    }
}

void MultibandEngine::process(juce::AudioBuffer<float>& buffer)
{
    const int numSamples = buffer.getNumSamples();
    const int numChannels = std::min(buffer.getNumChannels(), currentChannels);

    if (! prepared || numSamples <= 0 || numChannels <= 0)
        return;

    processedSinceReset = true;

    // Hosts may deliver blocks larger than announced in prepareToPlay():
    // process in chunks so no buffer is ever overrun or reallocated.
    std::array<float*, 2> ptrs {};
    for (int pos = 0; pos < numSamples; pos += currentBlockSize)
    {
        const int n = std::min(currentBlockSize, numSamples - pos);
        for (int ch = 0; ch < numChannels; ++ch)
            ptrs[(size_t) ch] = buffer.getWritePointer(ch, pos);
        processChunk(ptrs.data(), numChannels, n);
    }
}

void MultibandEngine::renderTopology(CrossoverFilterBank& bank,
                                     std::array<juce::AudioBuffer<float>, Constants::kMaxRegions>& regions,
                                     int nRegions, const std::array<int, Constants::kMaxRegions>& map,
                                     const juce::AudioBuffer<float>& in,
                                     juce::AudioBuffer<float>& dryOut, juce::AudioBuffer<float>& wetOut,
                                     bool useLastGains, int numChannels, int numSamples) noexcept
{
    if (isPassThrough(nRegions, map))
    {
        for (int ch = 0; ch < numChannels; ++ch)
        {
            dryOut.copyFrom(ch, 0, in, ch, 0, numSamples);
            wetOut.copyFrom(ch, 0, in, ch, 0, numSamples);
        }
        return;
    }

    bank.process(in, regions);

    for (int ch = 0; ch < numChannels; ++ch)
    {
        dryOut.clear(ch, 0, numSamples);
        wetOut.clear(ch, 0, numSamples);
    }

    for (int r = 0; r < nRegions; ++r)
    {
        auto& reg = regions[(size_t) r];

        // Phase-aligned dry signal (= allpass of input) for the mix control,
        // so Mix < 100% never comb-filters against the crossover phase.
        for (int ch = 0; ch < numChannels; ++ch)
            dryOut.addFrom(ch, 0, reg, ch, 0, numSamples);

        const int slot = map[(size_t) r];
        if (slot >= 0)
        {
            auto& comp = bandCompressors[(size_t) slot];
            if (! useLastGains)
            {
                juce::AudioBuffer<float> view(reg.getArrayOfWritePointers(), numChannels, numSamples);
                comp.process(view);
            }
            else if (comp.getLastNumSamples() >= numSamples)
            {
                for (int ch = 0; ch < numChannels; ++ch)
                    juce::FloatVectorOperations::multiply(reg.getWritePointer(ch),
                                                          comp.getLastGains(ch), numSamples);
            }
        }

        for (int ch = 0; ch < numChannels; ++ch)
            wetOut.addFrom(ch, 0, reg, ch, 0, numSamples);
    }
}

void MultibandEngine::processChunk(float* const* channels, int numChannels, int numSamples) noexcept
{
    juce::AudioBuffer<float> io(channels, numChannels, numSamples);

    const bool through = isPassThrough(numRegions, currentRegionSlotMap);

    if (through && fadeSamplesRemaining <= 0)
    {
        // Nothing to process: dry == wet, only the output gain applies.
        if (globalOutputGain.isSmoothing())
        {
            for (int i = 0; i < numSamples; ++i)
            {
                const float g = globalOutputGain.getNextValue();
                for (int ch = 0; ch < numChannels; ++ch)
                    channels[ch][i] *= g;
            }
        }
        else if (std::abs(globalOutputGain.getTargetValue() - 1.0f) > 1.0e-6f)
        {
            io.applyGain(globalOutputGain.getTargetValue());
        }
        mixAmount.skip(numSamples);
        return;
    }

    for (int ch = 0; ch < numChannels; ++ch)
        inputCopy.copyFrom(ch, 0, io, ch, 0, numSamples);

    for (auto& comp : bandCompressors)
        comp.clearLastGains();

    renderTopology(crossoverBank, regionBuffers, numRegions, currentRegionSlotMap,
                   inputCopy, dryBuffer, wetBuffer, false, numChannels, numSamples);

    if (fadeSamplesRemaining > 0)
    {
        renderTopology(fadeBank, fadeRegionBuffers, fadeNumRegions, fadeRegionSlotMap,
                       inputCopy, fadeDryBuffer, fadeWetBuffer, true, numChannels, numSamples);

        const float step = 1.0f / (float) fadeLengthSamples;
        for (int ch = 0; ch < numChannels; ++ch)
        {
            float* d = dryBuffer.getWritePointer(ch);
            float* w = wetBuffer.getWritePointer(ch);
            const float* od = fadeDryBuffer.getReadPointer(ch);
            const float* ow = fadeWetBuffer.getReadPointer(ch);
            int remaining = fadeSamplesRemaining;
            for (int i = 0; i < numSamples; ++i)
            {
                const float t = remaining > 0 ? 1.0f - (float) remaining * step : 1.0f;
                d[i] = od[i] + t * (d[i] - od[i]);
                w[i] = ow[i] + t * (w[i] - ow[i]);
                if (remaining > 0)
                    --remaining;
            }
        }
        fadeSamplesRemaining = std::max(0, fadeSamplesRemaining - numSamples);
    }

    for (int i = 0; i < numSamples; ++i)
    {
        const float m = mixAmount.getNextValue();
        const float g = globalOutputGain.getNextValue();
        for (int ch = 0; ch < numChannels; ++ch)
        {
            const float wet = wetBuffer.getSample(ch, i);
            const float dry = dryBuffer.getSample(ch, i);
            channels[ch][i] = (dry + m * (wet - dry)) * g;
        }
    }
}

int MultibandEngine::getLatencySamples() const
{
    return 0;
}

float MultibandEngine::getBandGainReduction(int bandIndex) const
{
    if (bandIndex < 0 || bandIndex >= Constants::kMaxBands)
        return 0.0f;

    return bandCompressors[(size_t) bandIndex].getCurrentGainReduction();
}
