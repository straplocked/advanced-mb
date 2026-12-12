/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <array>

/**
 * Phase-matched crossover pair built from TPT (topology-preserving) one- and
 * two-pole sections.
 *
 * For every slope the low-pass and high-pass outputs satisfy
 *
 *     lp + hp == allpass(x)
 *
 * exactly (the polarity of the high-pass is folded in where the topology
 * needs it, e.g. LR2 / LR6). The matching allpass can be run on other signals
 * via processAllpass() so a multi-way cascade can phase-compensate the lower
 * bands and the summed output stays magnitude-flat.
 *
 * Slopes:
 *   0 =  6 dB/oct  first-order complementary pair (sum == input)
 *   1 = 12 dB/oct  Linkwitz-Riley 2  (BW1^2, HP inverted)
 *   2 = 18 dB/oct  Butterworth 3     (sum is a 2nd-order allpass)
 *   3 = 24 dB/oct  Linkwitz-Riley 4  (BW2^2)
 *   4 = 36 dB/oct  Linkwitz-Riley 6  (BW3^2, HP inverted)
 *   5 = 48 dB/oct  Linkwitz-Riley 8  (BW4^2)
 *
 * No allocation and no state reset happens when frequency or slope change, so
 * the filter can be modulated from the audio thread.
 */
class LinkwitzRileyFilter
{
public:
    static constexpr int kMaxSections = 4;

    /** Per-instance state of the matching allpass (used for phase compensation). */
    struct AllpassState
    {
        std::array<double, kMaxSections> s1 {};
        std::array<double, kMaxSections> s2 {};
        bool needsPrime = false;
        void reset() { s1.fill (0.0); s2.fill (0.0); needsPrime = false; }
        /** Lazily initialise to the DC steady state of the next input sample
            (used when a filter enters a running signal path). */
        void requestPrime() { reset(); needsPrime = true; }
    };

    LinkwitzRileyFilter();

    void prepare (double sampleRate);
    void reset();
    /** Clear state and initialise it to the DC steady state of the next input
        sample, so a filter inserted into a running signal does not start from
        zero (which would click on low-frequency material). */
    void requestPrime() { reset(); needsPrime = true; }
    void setFrequency (float freq);
    void setSlope (int slopeIndex); // 0=6, 1=12, 2=18, 3=24, 4=36, 5=48 dB/oct

    // Process and return both LP and HP outputs (lp + hp == allpass(input))
    void processSample (float input, float& lpOut, float& hpOut) noexcept;
    void process (const float* input, float* lpOutput, float* hpOutput, int numSamples) noexcept;

    /** Run the allpass that equals (lp + hp) of this crossover on another signal. */
    float processAllpass (float input, AllpassState& state) const noexcept;

    float getFrequency() const { return frequency; }
    int getSlopeIndex() const { return slopeIndex; }

private:
    struct Section
    {
        bool firstOrder = false;
        double q = 0.7071067811865476;
        // coefficients
        double g = 0.0, k = 0.0, a1 = 0.0, a2 = 0.0, a3 = 0.0, G = 0.0;
    };

    void configureTopology();
    void updateCoefficients();

    static void computeSection (Section& s, double g) noexcept;

    // Butterworth prototype sections (one copy); LP and HP each run them
    // `repeats` times (2 for LR, 1 for 6 / 18 dB).
    std::array<Section, kMaxSections> proto {};
    int numProto = 0;
    int repeats = 2;
    double hpSign = 1.0;

    // Allpass = product over these prototype sections (indices into proto)
    std::array<int, kMaxSections> apSections {};
    int numAp = 0;

    // States: [repeat][section]
    std::array<std::array<double, kMaxSections>, 2> lpS1 {}, lpS2 {}, hpS1 {}, hpS2 {};

    void primeDC (double x) noexcept;
    bool needsPrime = false;

    float frequency = 1000.0f;
    int slopeIndex = 3; // 24 dB/oct default
    double currentSampleRate = 44100.0;
};
