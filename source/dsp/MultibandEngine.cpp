/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "MultibandEngine.h"
#include "../utils/MathUtils.h"
#include <algorithm>
#include <cmath>

void MultibandEngine::prepare(double sampleRate, int maxBlockSize, int numChannels, int rateMultiplier)
{
    currentRateMultiplier = std::max(rateMultiplier, 1);
    currentSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;
    currentBlockSize = std::max(maxBlockSize, 1);
    currentChannels = std::clamp(numChannels, 1, 2);

    crossoverBank.prepare(currentSampleRate, currentBlockSize, currentChannels);
    fadeBank.prepare(currentSampleRate, currentBlockSize, currentChannels);
    dynamicEQ.prepare(currentSampleRate);
    fadeDynamicEQ.prepare(currentSampleRate);

    for (auto& comp : bandCompressors)
        comp.prepare(currentSampleRate, currentBlockSize, currentRateMultiplier);

    for (auto& buf : regionBuffers)
        buf.setSize(currentChannels, currentBlockSize);
    for (auto& buf : fadeRegionBuffers)
        buf.setSize(currentChannels, currentBlockSize);
    for (auto& buf : lookaheadRegionBuffers)
        buf.setSize(currentChannels, currentBlockSize);
    delayedInput.setSize(currentChannels, currentBlockSize);

    lookaheadBank.prepare(currentSampleRate, currentBlockSize, currentChannels);
    linearPhaseBank.prepare(currentSampleRate, currentChannels);
    for (auto& b : linearPhaseKeyBuffers)
        b.setSize(currentChannels, currentBlockSize);
    maxLookaheadSamples = (int) std::ceil(Constants::kMaxLookahead * 0.001 * currentSampleRate);
    for (auto& d : inputDelay)
        d.prepare(maxLookaheadSamples);
    for (auto& slot : detectorDelay)
        for (auto& d : slot)
            d.prepare(maxLookaheadSamples + LinearPhaseCrossover::latencyForSampleRate(currentSampleRate));
    for (auto& key : keyDelay)
        for (auto& d : key)
            d.prepare(maxLookaheadSamples);

    for (auto* b : { &inputCopy, &dryBuffer, &wetBuffer, &fadeDryBuffer, &fadeWetBuffer, &sidechainCopy, &auditionBuffer })
        b->setSize(currentChannels, currentBlockSize);
    for (auto& b : detectorBuffers)
        b.setSize(currentChannels, currentBlockSize);

    for (auto& slot : detectorFilters)
        for (auto& ch : slot)
            for (auto& f : ch)
            {
                f.setSlope(3);
                f.prepare(currentSampleRate);
            }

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
    dynamicEQ.reset();
    fadeDynamicEQ.reset();
    lookaheadBank.reset();
    linearPhaseBank.reset();
    for (auto& key : keyDelay)
        for (auto& d : key)
            d.reset();
    for (auto& d : inputDelay)
        d.reset();
    for (auto& slot : detectorDelay)
        for (auto& d : slot)
            d.reset();

    for (auto& comp : bandCompressors)
        comp.reset();

    for (auto& buf : regionBuffers)
        buf.clear();
    for (auto& buf : fadeRegionBuffers)
        buf.clear();

    for (auto& slot : detectorFilters)
        for (auto& ch : slot)
            for (auto& f : ch)
                f.reset();

    fadeSamplesRemaining = 0;
    processedSinceReset = false;
    globalOutputGain.setCurrentAndTargetValue(globalOutputGain.getTargetValue());
    mixAmount.setCurrentAndTargetValue(mixAmount.getTargetValue());
}

void MultibandEngine::updateParameters(const MultibandParameters& incoming)
{
    // A torn region snapshot (UI edited the layout mid-read) keeps the current
    // layout for this block; everything else still updates.
    MultibandParameters params = incoming;
    if (! incoming.regionSnapshotValid)
    {
        params.numRegions = numRegions;
        params.regionSlotMap = currentRegionSlotMap;
        params.regionCrossoverFreqs = currentCrossoverFreqs;
    }

    const int newNumRegions = std::clamp(params.numRegions, 0, Constants::kMaxRegions);

    const int newMode = std::clamp(params.processMode, 0, 2);
    if (newMode != processMode)
    {
        // Switching between IIR and linear-phase changes the latency; start
        // the new path from a clean state.
        const bool lpChanged = (newMode == 1) != (processMode == 1);
        processMode = newMode;
        if (lpChanged && prepared)
        {
            linearPhaseBank.reset();
            crossoverBank.reset();
            lookaheadBank.reset();
            fadeSamplesRemaining = 0;
            for (auto& key : keyDelay)
                for (auto& d : key)
                    d.reset();
        }
    }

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
        if (prepared && processedSinceReset && ! (wasThrough && isThrough) && processMode != 1)
        {
            // Keep rendering the outgoing topology for a short crossfade.
            fadeBank = crossoverBank;
            fadeDynamicEQ = dynamicEQ;
            fadeNumRegions = numRegions;
            fadeRegionSlotMap = currentRegionSlotMap;
            fadeSamplesRemaining = fadeLengthSamples;
        }

        // Region indices moved: the dynamic-phase shelves restart (masked by the crossfade).
        dynamicEQ.reset();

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
    lookaheadBank.configure(std::max(numRegions, 1), currentCrossoverFreqs.data(), params.regionCrossoverSlope);
    linearPhaseBank.configure(numRegions, currentRegionSlotMap, currentCrossoverFreqs.data(), params.regionCrossoverSlope);

    // Update band compressors — only those with active user bands
    auditionActive = false;
    for (int r = 0; r < numRegions; ++r)
    {
        const int slot = currentRegionSlotMap[(size_t) r];
        if (slot >= 0 && slot < Constants::kMaxBands)
        {
            auto bp = params.bands[(size_t) slot];
            // Mid/Side exists to give the centre and the sides their own
            // dynamics, so M and S are always detected independently.
            if (bp.stereoMode == 1)
                bp.stereoLink = 0.0f;
            // Feed the band's real centre frequency to the envelope's
            // frequency-dependent timing (it used to be stuck at 1 kHz).
            const float lo = (r > 0) ? currentCrossoverFreqs[(size_t) (r - 1)] : Constants::kMinFrequency;
            const float hi = (r < numRegions - 1) ? currentCrossoverFreqs[(size_t) r] : Constants::kMaxFrequency;
            bp.bandFrequency = std::sqrt(std::max(lo, 1.0f) * std::max(hi, 1.0f));
            bandParams[(size_t) slot] = bp;
            bandCompressors[(size_t) slot].updateParameters(bp);
            auditionActive = auditionActive || (bp.audition && bp.enabled);
        }
    }

    // Global lookahead = the largest lookahead of the active, enabled bands.
    float maxLookaheadMs = 0.0f;
    for (int r = 0; r < numRegions; ++r)
    {
        const int slot = currentRegionSlotMap[(size_t) r];
        if (slot >= 0 && bandParams[(size_t) slot].enabled)
            maxLookaheadMs = std::max(maxLookaheadMs, bandParams[(size_t) slot].lookaheadMs);
    }
    lookaheadSamples = std::clamp((int) std::round(maxLookaheadMs * 0.001 * currentSampleRate), 0, maxLookaheadSamples);
}

void MultibandEngine::process(juce::AudioBuffer<float>& buffer, const juce::AudioBuffer<float>* sidechain)
{
    const int numSamples = buffer.getNumSamples();
    const int numChannels = std::min(buffer.getNumChannels(), currentChannels);

    if (! prepared || numSamples <= 0 || numChannels <= 0)
        return;

    processedSinceReset = true;

    // Hosts may deliver blocks larger than announced in prepareToPlay():
    // process in chunks so no buffer is ever overrun or reallocated.
    const int scChannels = (sidechain != nullptr && sidechain->getNumSamples() >= numSamples)
                               ? std::min(sidechain->getNumChannels(), 2) : 0;

    std::array<float*, 2> ptrs {};
    std::array<const float*, 2> scPtrs {};
    for (int pos = 0; pos < numSamples; pos += currentBlockSize)
    {
        const int n = std::min(currentBlockSize, numSamples - pos);
        for (int ch = 0; ch < numChannels; ++ch)
            ptrs[(size_t) ch] = buffer.getWritePointer(ch, pos);
        for (int ch = 0; ch < scChannels; ++ch)
            scPtrs[(size_t) ch] = sidechain->getReadPointer(ch, pos);
        processChunk(ptrs.data(), numChannels, n, scPtrs.data(), scChannels);
    }
}

const juce::AudioBuffer<float>* MultibandEngine::prepareDetector(int slot, int region,
                                                                 const juce::AudioBuffer<float>& bandAudio,
                                                                 bool midSide, int numChannels, int numSamples) noexcept
{
    const auto& bp = bandParams[(size_t) slot];
    const bool external = bp.scExternal && hasSidechain;
    const bool freeMode = bp.scMode == 1;

    auto& det = detectorBuffers[(size_t) slot];
    const int detDelay = lookaheadSamples - lookaheadSamplesFor(slot);
    // Sources taken straight from the input/sidechain also need the
    // linear-phase crossover's delay to line up with the band audio.
    const int extraDelay = processMode == 1 ? linearPhaseBank.getLatencySamples() : 0;

    if (! external && ! freeMode)
    {
        if (lookaheadSamples <= 0)
            return nullptr; // detector == band audio

        // Lookahead: detect on the undelayed split of the same region.
        const auto& ahead = lookaheadRegionBuffers[(size_t) region];
        for (int ch = 0; ch < numChannels; ++ch)
        {
            det.copyFrom(ch, 0, ahead, ch, 0, numSamples);
            detectorDelay[(size_t) slot][(size_t) ch].process(det.getWritePointer(ch), numSamples, detDelay);
        }
        if (midSide)
            MidSideProcessor::encode(det.getWritePointer(0), det.getWritePointer(1), numSamples);
        return &det;
    }

    const auto& src = external ? sidechainCopy : inputCopy;
    for (int ch = 0; ch < numChannels; ++ch)
        det.copyFrom(ch, 0, src, ch, 0, numSamples);
    if (midSide)
        MidSideProcessor::encode(det.getWritePointer(0), det.getWritePointer(1), numSamples);

    // Band mode with external SC: filter the sidechain to this band's edges.
    // Free mode: filter the (internal or external) detector to scFreqLo..Hi.
    float lo, hi;
    if (freeMode)
    {
        lo = std::min(bp.scFreqLo, bp.scFreqHi);
        hi = std::max(bp.scFreqLo, bp.scFreqHi);
    }
    else
    {
        lo = region > 0 ? currentCrossoverFreqs[(size_t) region - 1] : Constants::kMinFrequency;
        hi = region < numRegions - 1 ? currentCrossoverFreqs[(size_t) region] : Constants::kMaxFrequency;
    }

    const bool useHP = lo > Constants::kMinFrequency + 0.5f;
    const bool useLP = hi < Constants::kMaxFrequency - 0.5f;
    for (int ch = 0; ch < numChannels; ++ch)
    {
        auto& hp = detectorFilters[(size_t) slot][(size_t) ch][0];
        auto& lp = detectorFilters[(size_t) slot][(size_t) ch][1];
        hp.setFrequency(lo);
        lp.setFrequency(hi);
        float* d = det.getWritePointer(ch);
        for (int i = 0; i < numSamples; ++i)
        {
            float l, h;
            if (useHP) { hp.processSample(d[i], l, h); d[i] = h; }
            if (useLP) { lp.processSample(d[i], l, h); d[i] = l; }
        }
        if (detDelay + extraDelay > 0)
            detectorDelay[(size_t) slot][(size_t) ch].process(d, numSamples, detDelay + extraDelay);
    }
    return &det;
}

int MultibandEngine::lookaheadSamplesFor(int slot) const noexcept
{
    const int la = (int) std::round(bandParams[(size_t) slot].lookaheadMs * 0.001 * currentSampleRate);
    return std::clamp(la, 0, lookaheadSamples);
}

void MultibandEngine::renderTopology(CrossoverFilterBank* bank,
                                     std::array<juce::AudioBuffer<float>, Constants::kMaxRegions>& regions,
                                     int nRegions, const std::array<int, Constants::kMaxRegions>& map,
                                     const juce::AudioBuffer<float>& in,
                                     juce::AudioBuffer<float>& dryOut, juce::AudioBuffer<float>& wetOut,
                                     bool useLastGains, int numChannels, int numSamples,
                                     DynamicPhaseEQ* dynamicPhase) noexcept
{
    if (bank == nullptr)
    {
        // Regions were split already (linear-phase mode); 0 regions means a
        // single gap holding the whole (delayed) signal.
        nRegions = std::max(nRegions, 1);
    }
    else if (isPassThrough(nRegions, map))
    {
        for (int ch = 0; ch < numChannels; ++ch)
        {
            dryOut.copyFrom(ch, 0, in, ch, 0, numSamples);
            wetOut.copyFrom(ch, 0, in, ch, 0, numSamples);
        }
        return;
    }
    else
    {
        bank->process(in, regions, numSamples);
    }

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
            const auto& bp = bandParams[(size_t) slot];
            const bool midSide = bp.stereoMode == 1 && numChannels == 2;

            if (midSide)
                MidSideProcessor::encode(reg.getWritePointer(0), reg.getWritePointer(1), numSamples);

            if (! useLastGains)
            {
                juce::AudioBuffer<float> view(reg.getArrayOfWritePointers(), numChannels, numSamples);
                const auto* det = prepareDetector(slot, r, view, midSide, numChannels, numSamples);

                if (auditionActive && bp.audition && bp.enabled)
                {
                    // Monitor what the detector hears (decoded back to L/R).
                    const auto& heard = det != nullptr ? *det : view;
                    if (midSide)
                    {
                        const float* m = heard.getReadPointer(0);
                        const float* sd = heard.getReadPointer(1);
                        float* l = auditionBuffer.getWritePointer(0);
                        float* rr = auditionBuffer.getWritePointer(1);
                        for (int i = 0; i < numSamples; ++i)
                        {
                            l[i] += m[i] + sd[i];
                            rr[i] += m[i] - sd[i];
                        }
                    }
                    else
                    {
                        for (int ch = 0; ch < numChannels; ++ch)
                            auditionBuffer.addFrom(ch, 0, heard, ch, 0, numSamples);
                    }
                }

                comp.process(view, det);
            }
            else if (comp.getLastNumSamples() >= numSamples)
            {
                for (int ch = 0; ch < numChannels; ++ch)
                    juce::FloatVectorOperations::multiply(reg.getWritePointer(ch),
                                                          comp.getLastGains(ch), numSamples);
            }

            if (midSide)
                MidSideProcessor::decode(reg.getWritePointer(0), reg.getWritePointer(1), numSamples);
        }

        for (int ch = 0; ch < numChannels; ++ch)
            wetOut.addFrom(ch, 0, reg, ch, 0, numSamples);
    }

    if (dynamicPhase != nullptr && bank != nullptr)
    {
        // Dynamic Phase: the crossover only fed the detectors above. The audio
        // is the untouched input with each band's gain curve applied as
        // minimum-phase shelves, so idle bands leave it bit-for-bit alone.
        for (int ch = 0; ch < numChannels; ++ch)
        {
            dryOut.copyFrom(ch, 0, in, ch, 0, numSamples);
            wetOut.copyFrom(ch, 0, in, ch, 0, numSamples);
        }

        for (int r = 0; r < nRegions; ++r)
        {
            const int slot = map[(size_t) r];
            if (slot < 0)
                continue;

            const auto& comp = bandCompressors[(size_t) slot];
            const bool midSide = bandParams[(size_t) slot].stereoMode == 1 && numChannels == 2;
            const bool haveGains = comp.getLastNumSamples() >= numSamples;
            const float* gains[2] = { haveGains ? comp.getLastGains(0) : nullptr,
                                      haveGains ? comp.getLastGains(1) : nullptr };
            const float lo = r > 0 ? bank->getCrossoverFrequency(r - 1) : 0.0f;
            const float hi = r < nRegions - 1 ? bank->getCrossoverFrequency(r) : 0.0f;

            float* const* io = wetOut.getArrayOfWritePointers();
            if (midSide)
                MidSideProcessor::encode(io[0], io[1], numSamples);
            dynamicPhase->applyBand(r, io, numChannels, numSamples, haveGains ? gains : nullptr, lo, hi);
            if (midSide)
                MidSideProcessor::decode(io[0], io[1], numSamples);
        }
    }
}

void MultibandEngine::splitLinearPhase(int numChannels, int numSamples) noexcept
{
    juce::AudioBuffer<float> in(inputCopy.getArrayOfWritePointers(), numChannels, numSamples);
    linearPhaseBank.process(in, linearPhaseKeyBuffers);

    // Map band identities onto the current regions. Undelayed copies feed the
    // detectors (lookahead); the audio path gets the lookahead delay per key
    // so the delay lines stay attached to the same band across layout edits.
    const int nR = std::max(numRegions, 1);
    int gapRegion = -1;
    std::array<bool, LinearPhaseCrossover::kNumKeys> keyMapped {};
    for (int r = 0; r < nR; ++r)
    {
        const int slot = currentRegionSlotMap[(size_t) r];
        if (slot < 0 && gapRegion < 0)
            gapRegion = r;
        if (slot >= 0)
            keyMapped[(size_t) slot] = true;
    }
    if (gapRegion >= 0)
        keyMapped[(size_t) LinearPhaseCrossover::kGapKey] = true;
    const int fallback = gapRegion >= 0 ? gapRegion : 0;

    for (int pass = 0; pass < 2; ++pass)
    {
        auto& dst = pass == 0 ? lookaheadRegionBuffers : regionBuffers;
        for (int r = 0; r < nR; ++r)
            for (int ch = 0; ch < numChannels; ++ch)
                dst[(size_t) r].clear(ch, 0, numSamples);

        for (int key = 0; key < LinearPhaseCrossover::kNumKeys; ++key)
        {
            auto& kb = linearPhaseKeyBuffers[(size_t) key];
            if (pass == 1)
                for (int ch = 0; ch < numChannels; ++ch)
                    keyDelay[(size_t) key][(size_t) ch].process(kb.getWritePointer(ch), numSamples, lookaheadSamples);

            int target = fallback;
            if (key == LinearPhaseCrossover::kGapKey)
                target = fallback;
            else if (keyMapped[(size_t) key])
                for (int r = 0; r < nR; ++r)
                    if (currentRegionSlotMap[(size_t) r] == key)
                        target = r;

            for (int ch = 0; ch < numChannels; ++ch)
                dst[(size_t) target].addFrom(ch, 0, kb, ch, 0, numSamples);
        }
    }
}

void MultibandEngine::processChunk(float* const* channels, int numChannels, int numSamples,
                                   const float* const* scChannels, int scNumChannels) noexcept
{
    juce::AudioBuffer<float> io(channels, numChannels, numSamples);

    hasSidechain = scNumChannels > 0;
    for (int ch = 0; ch < numChannels && hasSidechain; ++ch)
        sidechainCopy.copyFrom(ch, 0, scChannels[std::min(ch, scNumChannels - 1)], numSamples);

    const bool linearPhase = processMode == 1;
    const bool through = ! linearPhase && isPassThrough(numRegions, currentRegionSlotMap);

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

    // inputCopy: undelayed input (detectors). delayedInput: audio path, delayed
    // by the lookahead. With no lookahead both are the same signal.
    for (int ch = 0; ch < numChannels; ++ch)
    {
        inputCopy.copyFrom(ch, 0, io, ch, 0, numSamples);
        delayedInput.copyFrom(ch, 0, io, ch, 0, numSamples);
        inputDelay[(size_t) ch].process(delayedInput.getWritePointer(ch), numSamples, lookaheadSamples);
    }

    if (linearPhase)
        splitLinearPhase(numChannels, numSamples);
    else if (lookaheadSamples > 0 && ! isPassThrough(numRegions, currentRegionSlotMap))
        lookaheadBank.process(inputCopy, lookaheadRegionBuffers, numSamples);

    for (auto& comp : bandCompressors)
        comp.clearLastGains();

    if (auditionActive)
        for (int ch = 0; ch < numChannels; ++ch)
            auditionBuffer.clear(ch, 0, numSamples);

    renderTopology(linearPhase ? nullptr : &crossoverBank, regionBuffers, numRegions, currentRegionSlotMap,
                   delayedInput, dryBuffer, wetBuffer, false, numChannels, numSamples,
                   processMode == 0 ? &dynamicEQ : nullptr);

    if (fadeSamplesRemaining > 0 && ! linearPhase)
    {
        renderTopology(&fadeBank, fadeRegionBuffers, fadeNumRegions, fadeRegionSlotMap,
                       delayedInput, fadeDryBuffer, fadeWetBuffer, true, numChannels, numSamples,
                       processMode == 0 ? &fadeDynamicEQ : nullptr);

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

    if (auditionActive)
    {
        // Audition replaces the output with the detector signal(s) of the
        // auditioned band(s); output gain still applies.
        for (int ch = 0; ch < numChannels; ++ch)
        {
            dryBuffer.copyFrom(ch, 0, auditionBuffer, ch, 0, numSamples);
            wetBuffer.copyFrom(ch, 0, auditionBuffer, ch, 0, numSamples);
        }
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
    return lookaheadSamples + (processMode == 1 ? linearPhaseBank.getLatencySamples() : 0);
}

int MultibandEngine::getMaxLatencySamples(double sampleRate)
{
    return (int) std::ceil(Constants::kMaxLookahead * 0.001 * sampleRate)
           + LinearPhaseCrossover::latencyForSampleRate(sampleRate);
}

float MultibandEngine::getBandGainReduction(int bandIndex) const
{
    if (bandIndex < 0 || bandIndex >= Constants::kMaxBands)
        return 0.0f;

    return bandCompressors[(size_t) bandIndex].getCurrentGainReduction();
}

float MultibandEngine::getBandDetectorLevel(int bandIndex) const
{
    if (bandIndex < 0 || bandIndex >= Constants::kMaxBands)
        return -100.0f;

    return bandCompressors[(size_t) bandIndex].getCurrentDetectorLevel();
}
