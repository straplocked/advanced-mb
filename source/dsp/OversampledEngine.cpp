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

    fadeStep = (float) (1.0 / (0.005 * std::max (1.0, sampleRate)));
    finishFade();
    prepared = true;
}

void OversampledEngine::reset()
{
    for (auto& e : engines)
        e.reset();
    oversampler.reset();
    scOversampler.reset();
    finishFade();
}

void OversampledEngine::finishFade()
{
    if (structureOf (pending) != applied)
        apply (pending);

    fade = Fade::none;
    fadeGain = 1.0f;
    fadeHoldSamples = 0;
    processedSinceReset = false;
}

OversampledEngine::Structure OversampledEngine::structureOf (const MultibandParameters& params)
{
    Structure s;
    s.oversampleIndex = std::clamp (params.oversampleIndex, 0, kMaxFactorIndex);
    s.processMode = params.processMode;

    // Only bands that are in use count.
    const int numRegions = std::clamp (params.numRegions, 0, Constants::kMaxRegions);
    for (int r = 0; r < numRegions; ++r)
    {
        const int slot = params.regionSlotMap[(size_t) r];
        if (slot < 0 || slot >= Constants::kMaxBands)
            continue;

        const auto& band = params.bands[(size_t) slot];
        s.stereoMode[(size_t) slot] = band.usesMidSide() ? 1 + band.stereoMode : 0;
        if (r > 0)
            s.slopes[(size_t) slot][0] = params.regionCrossoverSlopes[(size_t) r - 1];
        if (r + 1 < numRegions)
            s.slopes[(size_t) slot][1] = params.regionCrossoverSlopes[(size_t) r];
        s.solo[(size_t) slot] = band.solo;
        s.mute[(size_t) slot] = band.mute;
        if (band.enabled)
        {
            s.lookaheadMs = std::max (s.lookaheadMs, band.lookaheadMs);
            s.audition[(size_t) slot] = band.audition;
        }
    }
    return s;
}

void OversampledEngine::updateParameters (const MultibandParameters& params)
{
    // The band layout was being edited while it was read: pick it up next block.
    if (! params.regionSnapshotValid)
        return;

    pending = params;

    if (! processedSinceReset || structureOf (params) == applied)
        apply (params);
    else if (fade == Fade::none)
        fade = Fade::out;
}

void OversampledEngine::apply (const MultibandParameters& params)
{
    applied = structureOf (params);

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

    // The oversampling stages were sized for maxBlock samples: hosts may send
    // more, so work in chunks of at most maxBlock.
    const int numSamples = buffer.getNumSamples();
    const int numChannels = std::min (buffer.getNumChannels(), channels);
    const int scChannels = (sidechain != nullptr && sidechain->getNumSamples() >= numSamples)
                               ? std::min (sidechain->getNumChannels(), 2) : 0;

    if (numChannels <= 0 || numSamples <= 0)
        return;

    processedSinceReset = true;

    for (int pos = 0; pos < numSamples;)
    {
        int n = std::min (maxBlock, numSamples - pos);
        if (fade == Fade::out)  // end the chunk where the fade-out ends
            n = std::min (n, std::max (1, (int) std::ceil (fadeGain / fadeStep)));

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

        if (fade != Fade::none)
            applyFade (io);
        pos += n;
    }
}

void OversampledEngine::applyFade (juce::AudioBuffer<float>& io)
{
    for (int i = 0; i < io.getNumSamples(); ++i)
    {
        if (fade == Fade::out)
            fadeGain = std::max (0.0f, fadeGain - fadeStep);
        else if (fadeHoldSamples > 0)
            --fadeHoldSamples;
        else
            fadeGain = std::min (1.0f, fadeGain + fadeStep);

        for (int ch = 0; ch < io.getNumChannels(); ++ch)
            io.getWritePointer (ch)[i] *= fadeGain;
    }

    if (fade == Fade::out && fadeGain <= 0.0f)
    {
        const bool restarts = pending.oversampleIndex != applied.oversampleIndex
                           || (pending.processMode == Constants::LinearPhase) != (applied.processMode == Constants::LinearPhase);
        apply (pending);

        // Stay silent until the new path delivers audio. If only the lookahead
        // moved, the jump in delay just has to pass the stages behind it.
        fadeHoldSamples = restarts ? getLatencySamples() : oversampler.getLatencySamples();
        fade = Fade::in;
    }
    else if (fade == Fade::in && fadeGain >= 1.0f)
    {
        fade = Fade::none;
    }
}

void OversampledEngine::processChunk (juce::AudioBuffer<float>& io, const juce::AudioBuffer<float>* sidechain)
{
    if (activeIndex == 0)
    {
        engines[0].process (io, sidechain);
        return;
    }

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
