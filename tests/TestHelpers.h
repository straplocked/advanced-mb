/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <complex>
#include <vector>
#include <cmath>

namespace TestHelpers
{
    constexpr int kFFTOrder = 16;
    constexpr int kFFTSize = 1 << kFFTOrder;

    /** Complex spectrum (bins 0..N/2) of a real signal of length kFFTSize. */
    inline std::vector<std::complex<float>> spectrum (const std::vector<float>& x)
    {
        juce::dsp::FFT fft (kFFTOrder);
        std::vector<std::complex<float>> in ((size_t) kFFTSize), out ((size_t) kFFTSize);
        for (size_t i = 0; i < (size_t) kFFTSize && i < x.size(); ++i)
            in[i] = { x[i], 0.0f };
        fft.perform (in.data(), out.data(), false);
        out.resize ((size_t) kFFTSize / 2 + 1);
        return out;
    }

    struct FlatnessResult
    {
        double maxDevDB = 0.0;   // max |20log10|H|| over the band of interest
        double worstFreq = 0.0;
    };

    inline FlatnessResult measureFlatness (const std::vector<float>& impulseResponse, double sampleRate,
                                           double loHz = 20.0, double hiHz = 20000.0)
    {
        auto S = spectrum (impulseResponse);
        FlatnessResult r;
        for (size_t k = 1; k < S.size(); ++k)
        {
            const double f = (double) k * sampleRate / kFFTSize;
            if (f < loHz || f > hiHz)
                continue;
            const double db = 20.0 * std::log10 (std::max (1.0e-12, (double) std::abs (S[k])));
            if (std::abs (db) > r.maxDevDB)
            {
                r.maxDevDB = std::abs (db);
                r.worstFreq = f;
            }
        }
        return r;
    }

    /** Max relative complex error |A-B|/|B| over [loHz, hiHz]. */
    inline double maxComplexError (const std::vector<float>& a, const std::vector<float>& b, double sampleRate,
                                   double loHz = 20.0, double hiHz = 20000.0)
    {
        auto A = spectrum (a);
        auto B = spectrum (b);
        double worst = 0.0;
        for (size_t k = 1; k < A.size(); ++k)
        {
            const double f = (double) k * sampleRate / kFFTSize;
            if (f < loHz || f > hiHz)
                continue;
            worst = std::max (worst, (double) (std::abs (A[k] - B[k]) / std::max (1.0e-9f, std::abs (B[k]))));
        }
        return worst;
    }

    /** The same slope for every crossover (enough for all region layouts). */
    inline std::array<int, 12> allSlopes (int slope)
    {
        std::array<int, 12> s;
        s.fill (slope);
        return s;
    }

    inline int argMaxAbs (const std::vector<float>& x)
    {
        int idx = 0;
        for (int i = 1; i < (int) x.size(); ++i)
            if (std::abs (x[(size_t) i]) > std::abs (x[(size_t) idx]))
                idx = i;
        return idx;
    }

    inline bool allFinite (const juce::AudioBuffer<float>& b)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                if (! std::isfinite (b.getSample (ch, i)))
                    return false;
        return true;
    }

    /** Log-spaced crossover frequencies between lo and hi (exclusive). */
    inline std::vector<float> logSpaced (int count, float lo = 60.0f, float hi = 12000.0f)
    {
        std::vector<float> f;
        for (int i = 0; i < count; ++i)
        {
            const float t = count == 1 ? 0.5f : (float) i / (float) (count - 1);
            f.push_back (lo * std::pow (hi / lo, t));
        }
        return f;
    }
}
