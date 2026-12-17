/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "../utils/Constants.h"
#include <algorithm>
#include <array>
#include <cmath>

/**
 * @brief Applies each band's gain curve to the untouched input with
 *        minimum-phase shelving filters (Dynamic Phase mode).
 *
 * The crossover still splits the signal for the band detectors, but the
 * audio itself is never summed from crossover bands. Instead every band
 * becomes a "gain region" on the full-band signal:
 *
 *   lowest band  : low shelf at its upper edge, gain G
 *   middle band  : high shelf at its lower edge (G), then high shelf at its
 *                  upper edge (1/G), so only the band's range changes
 *   highest band : high shelf at its lower edge, gain G
 *
 * A shelf with gain 1 is an exact identity, so with no gain change the output
 * is the input (no crossover phase shift at all), and phase shift appears
 * only where and while a band changes the gain. The shelves are Cytomic TPT
 * state-variable filters, which stay clean under per-sample gain modulation.
 */
class DynamicPhaseEQ
{
public:
    void prepare (double sampleRate) noexcept
    {
        fs = sampleRate > 0.0 ? sampleRate : 44100.0;
        reset();
    }

    void reset() noexcept
    {
        for (auto& r : states)
            for (auto& s : r)
                for (auto& c : s)
                    c = {};
    }

    /** Process one band in place. gains[ch] holds the band's per-sample linear
        gain (nullptr = unity, filters still run so their state stays current).
        lo / hi <= 0 mean the band reaches DC / Nyquist. */
    void applyBand (int region, float* const* channels, int numChannels, int numSamples,
                    const float* const* gains, float lo, float hi) noexcept
    {
        region = std::clamp (region, 0, Constants::kMaxRegions - 1);
        const bool hasLo = lo > 0.0f;
        const bool hasHi = hi > 0.0f;

        const double tLo = hasLo ? prewarp (lo) : 0.0;
        const double tHi = hasHi ? prewarp (hi) : 0.0;

        for (int ch = 0; ch < std::min (numChannels, 2); ++ch)
        {
            float* x = channels[ch];
            const float* g = gains != nullptr ? gains[ch] : nullptr;
            auto& s0 = states[(size_t) region][0][(size_t) ch];
            auto& s1 = states[(size_t) region][1][(size_t) ch];

            for (int i = 0; i < numSamples; ++i)
            {
                const double G = g != nullptr ? std::clamp ((double) g[i], 1.0e-4, 1.0e4) : 1.0;
                double y = x[i];

                if (hasLo && hasHi)
                {
                    y = highShelf (s0, y, tLo, G);
                    y = highShelf (s1, y, tHi, 1.0 / G);
                }
                else if (hasLo)
                {
                    y = highShelf (s0, y, tLo, G);
                }
                else if (hasHi)
                {
                    y = lowShelf (s0, y, tHi, G);
                }
                else
                {
                    y *= G;
                }

                x[i] = (float) y;
            }
        }
    }

private:
    struct State { double ic1 = 0.0, ic2 = 0.0; };

    static constexpr double kK = 1.4142135623730951; // 1/Q, Q = 0.7071 (Butterworth-like transition)

    double prewarp (float hz) const noexcept
    {
        const double f = std::clamp ((double) hz, 10.0, 0.49 * fs);
        return std::tan (3.141592653589793 * f / fs);
    }

    static double tick (State& s, double v0, double g, double& v1, double& v2) noexcept
    {
        const double a1 = 1.0 / (1.0 + g * (g + kK));
        const double a2 = g * a1;
        const double a3 = g * a2;
        const double v3 = v0 - s.ic2;
        v1 = a1 * s.ic1 + a2 * v3;
        v2 = s.ic2 + a2 * s.ic1 + a3 * v3;
        s.ic1 = 2.0 * v1 - s.ic1;
        s.ic2 = 2.0 * v2 - s.ic2;
        return v0;
    }

    /** Linear gain G above the corner (A = sqrt (G), Cytomic high shelf). */
    static double highShelf (State& s, double x, double t, double G) noexcept
    {
        const double A = std::sqrt (G);
        double v1, v2;
        tick (s, x, t * std::sqrt (A), v1, v2);
        return A * A * x + kK * (1.0 - A) * A * v1 + (1.0 - A * A) * v2;
    }

    /** Linear gain G below the corner (A = sqrt (G), Cytomic low shelf). */
    static double lowShelf (State& s, double x, double t, double G) noexcept
    {
        const double A = std::sqrt (G);
        double v1, v2;
        tick (s, x, t / std::sqrt (A), v1, v2);
        return x + kK * (A - 1.0) * v1 + (A * A - 1.0) * v2;
    }

    double fs = 44100.0;
    std::array<std::array<std::array<State, 2>, 2>, Constants::kMaxRegions> states {};
};
