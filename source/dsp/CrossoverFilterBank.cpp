/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "CrossoverFilterBank.h"
#include <algorithm>
#include <cmath>

void CrossoverFilterBank::prepare(double newSampleRate, int maxBlockSize, int numChannels)
{
    sampleRate = newSampleRate;
    maxBlock = maxBlockSize;
    channels = std::min(numChannels, 2);

    // Prepare all crossover filters for both channels
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < Constants::kMaxRegionCrossovers; ++i)
            crossovers[ch][i].prepare(sampleRate);

    reset();
}

void CrossoverFilterBank::reset()
{
    hasProcessed = false;

    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < Constants::kMaxRegionCrossovers; ++i)
            crossovers[ch][i].reset();

    for (auto& perChannel : allpassStates)
        for (auto& perBand : perChannel)
            for (auto& st : perBand)
                st.reset();
}

void CrossoverFilterBank::setNumBands(int n)
{
    numBands = std::clamp(n, 0, Constants::kMaxRegions);
}

void CrossoverFilterBank::configure(int newNumBands, const float* frequencies, const int* slopes) noexcept
{
    newNumBands = std::clamp(newNumBands, 1, Constants::kMaxRegions);
    const int newNX = newNumBands - 1;
    const int oldNX = std::max(numBands - 1, 0);

    if (newNumBands != numBands)
    {
        // Map each new crossover onto an old one at (nearly) the same frequency.
        std::array<int, Constants::kMaxRegionCrossovers> oldIndex;
        oldIndex.fill(-1);

        for (int j = 0; j < newNX; ++j)
        {
            for (int i = 0; i < oldNX; ++i)
            {
                const float fo = crossovers[0][(size_t) i].getFrequency();
                if (fo > 0.0f && frequencies[j] > 0.0f
                    && std::abs(std::log(frequencies[j] / fo)) < 0.01f)
                {
                    oldIndex[(size_t) j] = i;
                    break;
                }
            }
        }

        scratchCrossovers = crossovers;
        scratchAllpass = allpassStates;

        for (int ch = 0; ch < 2; ++ch)
        {
            for (int j = 0; j < newNX; ++j)
            {
                const int i = oldIndex[(size_t) j];
                if (i >= 0)
                    crossovers[(size_t) ch][(size_t) j] = scratchCrossovers[(size_t) ch][(size_t) i];
                else
                {
                    // Only prime from the running signal; after a reset the
                    // stream starts from silence and zero state is exact.
                    if (hasProcessed)
                        crossovers[(size_t) ch][(size_t) j].requestPrime();
                    else
                        crossovers[(size_t) ch][(size_t) j].reset();
                }
            }

            for (int b = 0; b < newNX; ++b)
            {
                for (int x = b + 1; x < newNX; ++x)
                {
                    const int ob = oldIndex[(size_t) b];
                    const int ox = oldIndex[(size_t) x];
                    auto& st = allpassStates[(size_t) ch][(size_t) b][(size_t) x];
                    if (ob >= 0 && ox > ob)
                        st = scratchAllpass[(size_t) ch][(size_t) ob][(size_t) ox];
                    else if (hasProcessed)
                        st.requestPrime();
                    else
                        st.reset();
                }
            }
        }

        numBands = newNumBands;
    }

    for (int j = 0; j < newNX; ++j)
    {
        setCrossoverSlope(j, slopes[j]);
        setCrossoverFrequency(j, frequencies[j]);
    }
}

void CrossoverFilterBank::setCrossoverFrequency(int index, float hz)
{
    if (index < 0 || index >= Constants::kMaxRegionCrossovers)
        return;

    for (int ch = 0; ch < 2; ++ch)
        crossovers[ch][index].setFrequency(hz);
}

void CrossoverFilterBank::setCrossoverSlope(int index, int slopeIndex)
{
    if (index < 0 || index >= Constants::kMaxRegionCrossovers)
        return;

    for (int ch = 0; ch < 2; ++ch)
        crossovers[ch][index].setSlope(slopeIndex);
}

int CrossoverFilterBank::getCrossoverSlope(int index) const
{
    return crossovers[0][(size_t) std::clamp(index, 0, Constants::kMaxRegionCrossovers - 1)].getSlopeIndex();
}

float CrossoverFilterBank::getCrossoverFrequency(int index) const
{
    if (index < 0 || index >= Constants::kMaxRegionCrossovers)
        return 1000.0f;

    return crossovers[0][index].getFrequency();
}

void CrossoverFilterBank::process(const juce::AudioBuffer<float>& input,
                                  std::array<juce::AudioBuffer<float>, Constants::kMaxRegions>& bandOutputs,
                                  int numSamples) noexcept
{
    const int numChannels = std::min(input.getNumChannels(), channels);

    if (numBands <= 0)
        return;

    hasProcessed = true;

    // If only 1 band, pass through directly
    if (numBands == 1)
    {
        for (int ch = 0; ch < numChannels; ++ch)
            bandOutputs[0].copyFrom(ch, 0, input, ch, 0, numSamples);
        return;
    }

    // Cascaded crossover splitting:
    //   input --> crossover[0] --> LP = band[0], HP = remainder
    //   remainder --> crossover[1] --> LP = band[1], HP = remainder
    //   ...
    //   remainder --> crossover[N-2] --> LP = band[N-2], HP = band[N-1]
    // then every band b < N-2 is passed through the allpass of crossovers
    // b+1 .. N-2 so that sum(bands) == AP0 * AP1 * ... * AP(N-2) * input.
    const int numCrossovers = numBands - 1;

    for (int ch = 0; ch < numChannels; ++ch)
    {
        const float* in = input.getReadPointer(ch);
        auto& xo = crossovers[(size_t) ch];

        std::array<float*, Constants::kMaxRegions> out {};
        for (int b = 0; b < numBands; ++b)
            out[(size_t) b] = bandOutputs[(size_t) b].getWritePointer(ch);

        for (int i = 0; i < numSamples; ++i)
        {
            float rem = in[i];
            for (int x = 0; x < numCrossovers; ++x)
            {
                float lp, hp;
                xo[(size_t) x].processSample(rem, lp, hp);
                out[(size_t) x][i] = lp;
                rem = hp;
            }
            out[(size_t) numCrossovers][i] = rem;
        }

        for (int b = 0; b + 1 < numCrossovers; ++b)
        {
            float* d = out[(size_t) b];
            for (int x = b + 1; x < numCrossovers; ++x)
            {
                auto& st = allpassStates[(size_t) ch][(size_t) b][(size_t) x];
                const auto& f = xo[(size_t) x];
                for (int i = 0; i < numSamples; ++i)
                    d[i] = f.processAllpass(d[i], st);
            }
        }
    }
}
