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
 * only where and while a band changes the gain.
 *
 * The slope of an edge sets the order N of its shelf: N = slope / 12, which
 * follows the edge of a Linkwitz-Riley band of that slope. With gain G in
 * total, the shelf is a Butterworth cascade whose poles and zeros sit on
 * circles of radius G^(1/2N) and G^(-1/2N) around the edge, so the edge itself
 * always gets half the gain in dB. 6 and 18 dB/oct are in between two orders
 * and made of two shelves with half the gain each. Magnitude: see shelfDb().
 * The sections are TPT filters, which stay clean under per-sample gain
 * modulation.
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
        states = {};
    }

    static constexpr int kNumSlopes = 6;

    struct Edge
    {
        int numShelves;             // that share the gain in dB
        int order[2];
        float octaves[2];           // from the edge
    };

    /** The shelves for a slope index (6, 12, 18, 24, 36, 48 dB/oct). */
    static const Edge& edgeFor (int slope) noexcept
    {
        static constexpr Edge edges[kNumSlopes] = { { 2, { 1, 1 }, { -1.3f, 1.3f } }, { 1, { 1 }, {} }, { 2, { 1, 2 }, {} },
                                                    { 1, { 2 }, {} }, { 1, { 3 }, {} }, { 1, { 4 }, {} } };
        return edges[std::clamp (slope, 0, kNumSlopes - 1)];
    }

    /** Gain in dB of a high shelf of gainDb at a frequency `octaves` above its edge. */
    static float shelfDb (float gainDb, float octaves, int slope) noexcept
    {
        const auto& edge = edgeFor (slope);
        const float g = std::pow (10.0f, gainDb * 0.05f / (float) edge.numShelves);
        float db = 0.0f;
        for (int i = 0; i < edge.numShelves; ++i)
        {
            const float x = std::exp2 (std::clamp (2.0f * (float) edge.order[i] * (octaves - edge.octaves[i]), -60.0f, 60.0f));
            db += 10.0f * std::log10 ((g * x + 1.0f) / (x / g + 1.0f));
        }
        return db;
    }

    /** Process one band in place. gains[ch] holds the band's per-sample linear
        gain (nullptr = unity, filters still run so their state stays current).
        lo / hi <= 0 mean the band reaches DC / Nyquist. `stage` keeps apart the
        filters of two passes over the same band. */
    void applyBand (int region, float* const* channels, int numChannels, int numSamples,
                    const float* const* gains, float lo, float hi, int loSlope, int hiSlope, int stage = 0) noexcept
    {
        region = std::clamp (region, 0, Constants::kMaxRegions - 1);
        const bool hasLo = lo > 0.0f;
        const bool hasHi = hi > 0.0f;


        for (int ch = 0; ch < std::min (numChannels, 2); ++ch)
        {
            float* x = channels[ch];
            const float* g = gains != nullptr ? gains[ch] : nullptr;
            auto& bandStates = states[(size_t) stage][(size_t) region];
            EdgeFilter low (edgeFor (loSlope), hasLo ? lo : 1000.0f, fs, true, bandStates[0][(size_t) ch]);
            EdgeFilter high (edgeFor (hiSlope), hasHi ? hi : 1000.0f, fs, hasLo, bandStates[1][(size_t) ch]);

            for (int i = 0; i < numSamples; ++i)
            {
                const double G = g != nullptr ? std::clamp ((double) g[i], 1.0e-4, 1.0e4) : 1.0;
                double y = x[i];

                if (hasLo && hasHi)
                    y = high.process (low.process (y, G), 1.0 / G);
                else if (hasLo)
                    y = low.process (y, G);
                else if (hasHi)
                    y = high.process (y, G);
                else
                    y *= G;

                x[i] = (float) y;
            }
        }
    }

private:
    static constexpr int kMaxSections = 2;
    struct State { double ic1 = 0.0, ic2 = 0.0; };
    using ShelfState = std::array<State, kMaxSections>;
    using EdgeState = std::array<ShelfState, 2>;

    /** One shelf. isHigh: the gain applies above the edge, otherwise below. */
    class Shelf
    {
    public:
        Shelf (int orderToUse, double edge, bool isHigh, ShelfState& stateToUse) noexcept
            : order (orderToUse), t (edge), above (isHigh), state (stateToUse)
        {
            for (int s = 0; s < order / 2; ++s)
                k[(size_t) s] = 2.0 * std::sin (3.141592653589793 * (2.0 * s + 1.0) / (2.0 * order));
        }

        double process (double x, double G) noexcept
        {
            if (G != gain)
                setGain (G);

            for (int s = 0; s < order / 2; ++s)
            {
                auto& st = state[(size_t) s];
                const auto sec = (size_t) s;
                const double v3 = x - st.ic2;
                const double v1 = a1[sec] * st.ic1 + a2[sec] * v3;
                const double v2 = st.ic2 + a2[sec] * st.ic1 + a3[sec] * v3;
                st.ic1 = 2.0 * v1 - st.ic1;
                st.ic2 = 2.0 * v2 - st.ic2;
                x = m0 * x + k[sec] * m1 * v1 + m2 * v2;
            }

            if (order % 2 != 0)
            {
                auto& st = state[kMaxSections - 1];
                const double v = (x - st.ic1) * b1;
                const double lp = v + st.ic1;
                st.ic1 = lp + v;
                x = above ? A * (x - lp) + lp : A * lp + (x - lp);
            }
            return x;
        }

    private:
        void setGain (double G) noexcept
        {
            gain = G;
            A = order == 1 ? G : order == 2 ? std::sqrt (G) : order == 4 ? std::sqrt (std::sqrt (G)) : std::pow (G, 1.0 / order);
            const double root = std::sqrt (A);
            const double w = above ? t * root : t / root;
            for (int s = 0; s < order / 2; ++s)
            {
                const auto sec = (size_t) s;
                a1[sec] = 1.0 / (1.0 + w * (w + k[sec]));
                a2[sec] = w * a1[sec];
                a3[sec] = w * a2[sec];
            }
            b1 = w / (1.0 + w);

            // Mix of input, band-pass and low-pass: A * A above the edge and 1 below, or the reverse
            m0 = above ? A * A : 1.0;
            m1 = above ? (1.0 - A) * A : A - 1.0;
            m2 = above ? 1.0 - A * A : A * A - 1.0;
        }

        int order;
        double t;
        bool above;
        ShelfState& state;
        std::array<double, kMaxSections> k {}, a1 {}, a2 {}, a3 {};
        double gain = -1.0, A = 1.0, b1 = 0.0, m0 = 1.0, m1 = 0.0, m2 = 0.0;
    };

    /** One band edge: one shelf, or two that share the gain. */
    class EdgeFilter
    {
    public:
        EdgeFilter (const Edge& edge, float hz, double sampleRate, bool isHigh, EdgeState& state) noexcept
            : first (edge.order[0], prewarp (hz, edge.octaves[0], sampleRate), isHigh, state[0]),
              second (std::max (1, edge.order[1]), prewarp (hz, edge.octaves[1], sampleRate), isHigh, state[1]),
              two (edge.numShelves == 2)
        {
        }

        double process (double x, double G) noexcept
        {
            if (! two)
                return first.process (x, G);
            const double half = std::sqrt (G);
            return second.process (first.process (x, half), half);
        }

    private:
        static double prewarp (float hz, float octaves, double sampleRate) noexcept
        {
            const double f = std::clamp ((double) hz * (octaves == 0.0f ? 1.0 : std::exp2 ((double) octaves)), 10.0, 0.49 * sampleRate);
            return std::tan (3.141592653589793 * f / sampleRate);
        }

        Shelf first, second;
        bool two;
    };

    double fs = 44100.0;
    // [stage][region][low or high edge][channel]
    std::array<std::array<std::array<std::array<EdgeState, 2>, 2>, Constants::kMaxRegions>, 2> states {};
};
