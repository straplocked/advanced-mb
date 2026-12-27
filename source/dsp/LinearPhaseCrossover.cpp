/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "LinearPhaseCrossover.h"
#include <algorithm>
#include <cmath>

int LinearPhaseCrossover::kernelSizeFor (double sr)
{
    // ~85 ms of kernel: 4096 at 44.1/48 kHz, 8192 at 88.2/96, 16384 at 176.4/192.
    int k = 4096;
    while (k < 16384 && sr > 48000.0 * (double) (k / 4096) * 1.01)
        k *= 2;
    return k;
}

int LinearPhaseCrossover::latencyForSampleRate (double sr)
{
    const int k = kernelSizeFor (sr);
    return k / 4 + k / 2;
}

void LinearPhaseCrossover::prepare (double newSampleRate, int numChannels)
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0;
    channels = std::clamp (numChannels, 1, 2);
    kernelSize = kernelSizeFor (sampleRate);
    hopSize = kernelSize / 4;
    fftSize = kernelSize * 2;
    fftOrder = 0;
    while ((1 << fftOrder) < fftSize)
        ++fftOrder;

    fft = std::make_unique<juce::dsp::FFT> (fftOrder);

    const auto n2 = (size_t) fftSize * 2;
    for (auto& v : spectra)    v.assign (n2, 0.0f);
    for (auto& v : oldSpectra) v.assign (n2, 0.0f);
    for (auto& v : history)    v.assign ((size_t) fftSize, 0.0f);
    for (auto& v : inFifo)     v.assign ((size_t) hopSize, 0.0f);
    for (auto& k : outFifo)
        for (auto& v : k)
            v.assign ((size_t) hopSize, 0.0f);
    work.assign (n2, 0.0f);
    inSpectrum.assign (n2, 0.0f);
    for (auto& m : keyMagnitude)
        m.assign ((size_t) fftSize / 2 + 1, 0.0f);
    cumHP.assign ((size_t) fftSize / 2 + 1, 1.0);
    newOut.assign ((size_t) hopSize, 0.0f);
    oldOut.assign ((size_t) hopSize, 0.0f);

    // Symmetric window over K + 1 taps (Blackman), centre value exactly 1.
    window.assign ((size_t) kernelSize + 1, 0.0f);
    for (int i = 0; i <= kernelSize; ++i)
    {
        const double x = 2.0 * juce::MathConstants<double>::pi * (double) i / (double) kernelSize;
        window[(size_t) i] = (float) (0.42 - 0.5 * std::cos (x) + 0.08 * std::cos (2.0 * x));
    }
    window[(size_t) kernelSize / 2] = 1.0f;

    // Calibrate the inverse transform's scaling: a flat spectrum must give
    // a unit impulse.
    std::fill (work.begin(), work.end(), 0.0f);
    for (int k = 0; k < fftSize; ++k)
        work[(size_t) k * 2] = 1.0f;
    fft->performRealOnlyInverseTransform (work.data());
    inverseScale = std::abs (work[0]) > 1.0e-9f ? 1.0f / work[0] : 1.0f;

    layoutDirty = true;
    reset();
}

void LinearPhaseCrossover::reset()
{
    for (auto& v : history) std::fill (v.begin(), v.end(), 0.0f);
    for (auto& v : inFifo)  std::fill (v.begin(), v.end(), 0.0f);
    for (auto& k : outFifo)
        for (auto& v : k)
            std::fill (v.begin(), v.end(), 0.0f);
    fifoPos = 0;
    hasKernels = false;
    crossfadePending = false;
    layoutDirty = true;
}

void LinearPhaseCrossover::configure (int newNumRegions, const std::array<int, Constants::kMaxRegions>& newMap,
                                      const float* newFreqs, const int* newSlopes) noexcept
{
    newNumRegions = std::clamp (newNumRegions, 0, Constants::kMaxRegions);
    bool changed = newNumRegions != numRegions;
    for (int r = 0; r < newNumRegions && ! changed; ++r)
        changed = newMap[(size_t) r] != slotMap[(size_t) r];
    for (int i = 0; i + 1 < newNumRegions && ! changed; ++i)
        changed = newSlopes[i] != slopes[(size_t) i]
                  || std::abs (newFreqs[i] - freqs[(size_t) i]) > 1.0e-4f * std::max (1.0f, freqs[(size_t) i]);

    if (! changed)
        return;

    numRegions = newNumRegions;
    slotMap = newMap;
    for (int i = 0; i < Constants::kMaxRegionCrossovers; ++i)
    {
        freqs[(size_t) i] = newFreqs[i];
        slopes[(size_t) i] = newSlopes[i];
    }
    layoutDirty = true;
}

void LinearPhaseCrossover::rebuildKernels() noexcept
{
    // Keep the previous kernels for a one-hop crossfade.
    if (hasKernels)
    {
        std::swap (spectra, oldSpectra);
        oldKeyActive = keyActive;
        crossfadePending = true;
    }

    keyActive.fill (false);

    const int nBins = fftSize / 2 + 1;
    static constexpr double exponents[] = { 1.0, 2.0, 3.0, 4.0, 6.0, 8.0 };
    const int regions = std::max (numRegions, 1);

    // Chain the LR-shaped magnitudes like the IIR cascade:
    // region r = HP_0 * ... * HP_(r-1) * LP_r, with HP = 1 - LP, so the
    // regions sum to exactly 1 at every bin.
    for (auto& m : keyMagnitude)
        std::fill (m.begin(), m.end(), 0.0f);
    std::fill (cumHP.begin(), cumHP.end(), 1.0);

    for (int r = 0; r < regions; ++r)
    {
        const int slot = numRegions > 0 ? slotMap[(size_t) r] : -1;
        const int key = (slot >= 0 && slot < Constants::kMaxBands) ? slot : kGapKey;
        keyActive[(size_t) key] = true;
        auto& km = keyMagnitude[(size_t) key];

        if (r < regions - 1)
        {
            const double fc = std::max (1.0, (double) freqs[(size_t) r]);
            const double e = exponents[std::clamp (slopes[(size_t) r], 0, 5)];
            for (int bin = 0; bin < nBins; ++bin)
            {
                const double f = (double) bin * sampleRate / (double) fftSize;
                const double lp = 1.0 / (1.0 + std::pow (f / fc, e));
                km[(size_t) bin] += (float) (cumHP[(size_t) bin] * lp);
                cumHP[(size_t) bin] *= 1.0 - lp;
            }
        }
        else
        {
            for (int bin = 0; bin < nBins; ++bin)
                km[(size_t) bin] += (float) cumHP[(size_t) bin];
        }
    }

    for (int key = 0; key < kNumKeys; ++key)
    {
        const auto& km = keyMagnitude[(size_t) key];
        const bool any = keyActive[(size_t) key];
        auto& S = spectra[(size_t) key];
        if (! any)
        {
            std::fill (S.begin(), S.end(), 0.0f);
            continue;
        }

        // Zero-phase impulse response
        std::fill (work.begin(), work.end(), 0.0f);
        for (int b = 0; b < fftSize; ++b)
        {
            const int mb = b <= fftSize / 2 ? b : fftSize - b;
            work[(size_t) b * 2] = km[(size_t) mb];
        }
        fft->performRealOnlyInverseTransform (work.data());

        // Window to K + 1 taps centred at K/2, then back to the spectrum.
        std::fill (S.begin(), S.end(), 0.0f);
        const int half = kernelSize / 2;
        for (int n = -half; n <= half; ++n)
        {
            const float h = work[(size_t) ((n + fftSize) % fftSize)] * inverseScale;
            S[(size_t) (n + half)] = h * window[(size_t) (n + half)];
        }
        fft->performRealOnlyForwardTransform (S.data());
    }

    hasKernels = true;
    layoutDirty = false;
}

void LinearPhaseCrossover::computeHop() noexcept
{
    if (layoutDirty || ! hasKernels)
        rebuildKernels();

    const int H = hopSize;
    const int N = fftSize;

    for (int ch = 0; ch < channels; ++ch)
    {
        auto& hist = history[(size_t) ch];
        std::copy (hist.begin() + H, hist.end(), hist.begin());
        std::copy (inFifo[(size_t) ch].begin(), inFifo[(size_t) ch].end(), hist.end() - H);

        std::fill (inSpectrum.begin(), inSpectrum.end(), 0.0f);
        std::copy (hist.begin(), hist.end(), inSpectrum.begin());
        fft->performRealOnlyForwardTransform (inSpectrum.data());

        for (auto& k : outFifo)
            std::fill (k[(size_t) ch].begin(), k[(size_t) ch].end(), 0.0f);

        auto filter = [&] (const std::vector<float>& S, std::vector<float>& out)
        {
            for (int b = 0; b <= N / 2; ++b)
            {
                const float xr = inSpectrum[(size_t) b * 2], xi = inSpectrum[(size_t) b * 2 + 1];
                const float sr = S[(size_t) b * 2], si = S[(size_t) b * 2 + 1];
                work[(size_t) b * 2] = xr * sr - xi * si;
                work[(size_t) b * 2 + 1] = xr * si + xi * sr;
            }
            for (int b = N / 2 + 1; b < N; ++b) // Hermitian mirror
            {
                work[(size_t) b * 2] = work[(size_t) (N - b) * 2];
                work[(size_t) b * 2 + 1] = -work[(size_t) (N - b) * 2 + 1];
            }
            fft->performRealOnlyInverseTransform (work.data());
            for (int i = 0; i < H; ++i)
                out[(size_t) i] = work[(size_t) (N - H + i)] * inverseScale;
        };

        for (int key = 0; key < kNumKeys; ++key)
        {
            const bool nowActive = keyActive[(size_t) key];
            const bool wasActive = crossfadePending && oldKeyActive[(size_t) key];
            if (! nowActive && ! wasActive)
                continue;

            if (nowActive)
                filter (spectra[(size_t) key], newOut);
            if (wasActive)
                filter (oldSpectra[(size_t) key], oldOut);

            auto& dst = outFifo[(size_t) (nowActive ? key : kGapKey)][(size_t) ch];
            const float step = 1.0f / (float) H;
            for (int i = 0; i < H; ++i)
            {
                if (! crossfadePending)
                    dst[(size_t) i] += newOut[(size_t) i];
                else
                {
                    const float t = (float) (i + 1) * step;
                    const float nv = nowActive ? newOut[(size_t) i] : 0.0f;
                    const float ov = wasActive ? oldOut[(size_t) i] : 0.0f;
                    dst[(size_t) i] += t * nv + (1.0f - t) * ov;
                }
            }
        }
    }

    crossfadePending = false;
}

void LinearPhaseCrossover::process (const juce::AudioBuffer<float>& input,
                                    std::array<juce::AudioBuffer<float>, kNumKeys>& keyOutputs) noexcept
{
    if (fft == nullptr)
        return;

    const int numSamples = input.getNumSamples();
    const int numChannels = std::min (input.getNumChannels(), channels);

    for (int i = 0; i < numSamples; ++i)
    {
        for (int ch = 0; ch < numChannels; ++ch)
        {
            inFifo[(size_t) ch][(size_t) fifoPos] = input.getSample (ch, i);
            for (int key = 0; key < kNumKeys; ++key)
                keyOutputs[(size_t) key].setSample (ch, i, outFifo[(size_t) key][(size_t) ch][(size_t) fifoPos]);
        }

        if (++fifoPos == hopSize)
        {
            fifoPos = 0;
            computeHop();
        }
    }
}
