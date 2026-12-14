/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "OversampledEngine.h"
#include <algorithm>
#include <cmath>

void OversampledEngine::prepare (double sampleRate, int maxBlockSize, int numChannels)
{
    maxBlock = std::max (1, maxBlockSize);
    channels = std::clamp (numChannels, 1, 2);

    for (int i = 0; i <= kMaxFactorIndex; ++i)
        engines[(size_t) i].prepare (sampleRate * (1 << i), maxBlock * (1 << i), channels, 1 << i);

    oversampler.prepare (sampleRate, maxBlock, channels);
    scOversampler.prepare (sampleRate, maxBlock, 2);
    oversampler.setFactor (activeIndex);
    scOversampler.setFactor (activeIndex);

    maxLatency = 0;
    for (int i = 0; i <= kMaxFactorIndex; ++i)
    {
        const int f = 1 << i;
        const int engineMax = (MultibandEngine::getMaxLatencySamples (sampleRate * f) + f - 1) / f;
        maxLatency = std::max (maxLatency, engineMax);
    }
    maxLatency += oversampler.getMaxLatencySamples();

    prepared = true;
}

void OversampledEngine::reset()
{
    for (auto& e : engines)
        e.reset();
    oversampler.reset();
    scOversampler.reset();
}

void OversampledEngine::updateParameters (const MultibandParameters& params)
{
    const int idx = std::clamp (params.oversampleIndex, 0, kMaxFactorIndex);
    if (idx != activeIndex)
    {
        activeIndex = idx;
        engines[(size_t) idx].reset();
        oversampler.setFactor (idx);
        scOversampler.setFactor (idx);
    }
    engines[(size_t) activeIndex].updateParameters (params);
}

int OversampledEngine::getLatencySamples() const
{
    const int f = 1 << activeIndex;
    const int engineLatency = getActiveEngine().getLatencySamples();
    return (int) std::lround ((double) engineLatency / f) + oversampler.getLatencySamples();
}

void OversampledEngine::process (juce::AudioBuffer<float>& buffer, const juce::AudioBuffer<float>* sidechain)
{
    if (! prepared)
        return;

    if (activeIndex == 0)
    {
        engines[0].process (buffer, sidechain);
        return;
    }

    // The oversampling stages were sized for maxBlock samples: hosts may send
    // more, so work in chunks of at most maxBlock.
    const int numSamples = buffer.getNumSamples();
    const int numChannels = std::min (buffer.getNumChannels(), channels);
    const int scChannels = (sidechain != nullptr && sidechain->getNumSamples() >= numSamples)
                               ? std::min (sidechain->getNumChannels(), 2) : 0;

    for (int pos = 0; pos < numSamples; pos += maxBlock)
    {
        const int n = std::min (maxBlock, numSamples - pos);
        juce::AudioBuffer<float> io (buffer.getArrayOfWritePointers(), numChannels, pos, n);

        if (scChannels > 0)
        {
            juce::AudioBuffer<float> sc (const_cast<float* const*> (sidechain->getArrayOfReadPointers()), scChannels, pos, n);
            processChunk (io, &sc);
        }
        else
        {
            processChunk (io, nullptr);
        }
    }
}

void OversampledEngine::processChunk (juce::AudioBuffer<float>& io, const juce::AudioBuffer<float>* sidechain)
{
    auto up = oversampler.upsample (io);

    std::array<float*, 2> upPtrs {};
    for (size_t ch = 0; ch < up.getNumChannels() && ch < upPtrs.size(); ++ch)
        upPtrs[ch] = up.getChannelPointer (ch);
    juce::AudioBuffer<float> upBuffer (upPtrs.data(), (int) up.getNumChannels(), (int) up.getNumSamples());

    if (sidechain != nullptr)
    {
        auto scUp = scOversampler.upsample (juce::dsp::AudioBlock<float> (
            const_cast<float* const*> (sidechain->getArrayOfReadPointers()),
            (size_t) sidechain->getNumChannels(), (size_t) sidechain->getNumSamples()));

        std::array<float*, 2> scPtrs {};
        for (size_t ch = 0; ch < scUp.getNumChannels() && ch < scPtrs.size(); ++ch)
            scPtrs[ch] = scUp.getChannelPointer (ch);
        juce::AudioBuffer<float> scBuffer (scPtrs.data(), (int) scUp.getNumChannels(), (int) scUp.getNumSamples());

        engines[(size_t) activeIndex].process (upBuffer, &scBuffer);
    }
    else
    {
        engines[(size_t) activeIndex].process (upBuffer, nullptr);
    }

    oversampler.downsample (io);
}
