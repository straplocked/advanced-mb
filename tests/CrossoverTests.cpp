/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "TestHelpers.h"
#include "dsp/CrossoverFilterBank.h"
#include "dsp/LinkwitzRileyFilter.h"
#include "dsp/LinearPhaseCrossover.h"

using namespace TestHelpers;

class CrossoverTests : public juce::UnitTest
{
public:
    CrossoverTests() : juce::UnitTest ("Crossover sums flat", "AdvancedMB") {}

    static constexpr double sr = 48000.0;

    // Sum of all band outputs for a unit impulse.
    static std::vector<float> summedImpulse (int numBands, const std::vector<float>& freqs, int slope,
                                             std::vector<std::vector<float>>* bandsOut = nullptr)
    {
        CrossoverFilterBank bank;
        bank.prepare (sr, kFFTSize, 1);
        bank.configure (numBands, freqs.data(), allSlopes (slope).data());

        juce::AudioBuffer<float> in (1, kFFTSize);
        in.clear();
        in.setSample (0, 0, 1.0f);

        std::array<juce::AudioBuffer<float>, Constants::kMaxRegions> outs;
        for (auto& o : outs) { o.setSize (1, kFFTSize); o.clear(); }

        bank.process (in, outs, in.getNumSamples());

        std::vector<float> sum ((size_t) kFFTSize, 0.0f);
        for (int b = 0; b < numBands; ++b)
        {
            if (bandsOut != nullptr)
                bandsOut->emplace_back (outs[(size_t) b].getReadPointer (0), outs[(size_t) b].getReadPointer (0) + kFFTSize);
            for (int i = 0; i < kFFTSize; ++i)
                sum[(size_t) i] += outs[(size_t) b].getSample (0, i);
        }
        return sum;
    }

    // Reference: the impulse through the allpass of every crossover in series.
    static std::vector<float> referenceAllpass (const std::vector<float>& freqs, int numCrossovers, int slope)
    {
        std::vector<float> x ((size_t) kFFTSize, 0.0f);
        x[0] = 1.0f;
        for (int c = 0; c < numCrossovers; ++c)
        {
            LinkwitzRileyFilter f;
            f.prepare (sr);
            f.setSlope (slope);
            f.setFrequency (freqs[(size_t) c]);
            LinkwitzRileyFilter::AllpassState st;
            for (auto& s : x)
                s = f.processAllpass (s, st);
        }
        return x;
    }

    void runTest() override
    {
        const char* slopeNames[] = { "6", "12", "18", "24", "36", "48" };

        beginTest ("Summed bands are magnitude-flat and match the allpass phase (all slopes, 2..13 bands)");
        {
            double worstDB = 0.0, worstPhase = 0.0;
            for (int slope = 0; slope < 6; ++slope)
            {
                for (int bands = 2; bands <= Constants::kMaxRegions; ++bands)
                {
                    auto freqs = logSpaced (bands - 1, 40.0f, 16000.0f);
                    auto sum = summedImpulse (bands, freqs, slope);
                    auto flat = measureFlatness (sum, sr);
                    auto ref = referenceAllpass (freqs, bands - 1, slope);
                    const double cErr = maxComplexError (sum, ref, sr);

                    worstDB = std::max (worstDB, flat.maxDevDB);
                    worstPhase = std::max (worstPhase, cErr);

                    expect (flat.maxDevDB < 0.01,
                            juce::String (slopeNames[slope]) + " dB/oct, " + juce::String (bands)
                            + " bands: summed magnitude deviates " + juce::String (flat.maxDevDB, 4)
                            + " dB at " + juce::String (flat.worstFreq, 1) + " Hz");
                    expect (cErr < 1.0e-3,
                            juce::String (slopeNames[slope]) + " dB/oct, " + juce::String (bands)
                            + " bands: summed response differs from allpass reference by " + juce::String (cErr));
                }
            }
            logMessage ("Worst summed magnitude deviation: " + juce::String (worstDB, 5) + " dB; worst complex error vs allpass reference: "
                        + juce::String (worstPhase, 6));
        }

        beginTest ("Crossover point level per slope (LR: -6 dB, Butterworth 6/18: -3 dB)");
        {
            const double expectedDB[] = { -3.01, -6.02, -3.01, -6.02, -6.02, -6.02 };
            for (int slope = 0; slope < 6; ++slope)
            {
                std::vector<std::vector<float>> bands;
                std::vector<float> freqs { 1000.0f };
                summedImpulse (2, freqs, slope, &bands);
                auto L = spectrum (bands[0]);
                auto H = spectrum (bands[1]);
                const size_t k = (size_t) std::round (1000.0 * kFFTSize / sr);
                const double fBin = (double) k * sr / kFFTSize;
                juce::ignoreUnused (fBin);
                const double lDB = 20.0 * std::log10 (std::abs (L[k]));
                const double hDB = 20.0 * std::log10 (std::abs (H[k]));
                expectWithinAbsoluteError (lDB, expectedDB[slope], 0.1, juce::String ("LP at fc, slope ") + slopeNames[slope]);
                expectWithinAbsoluteError (hDB, expectedDB[slope], 0.1, juce::String ("HP at fc, slope ") + slopeNames[slope]);

                // Two octaves into the stop band the nominal slope must be reached (within 3 dB).
                const double nominal[] = { 6, 12, 18, 24, 36, 48 };
                const size_t k4 = (size_t) std::round (4000.0 * kFFTSize / sr);
                const double stopDB = 20.0 * std::log10 (std::abs (L[k4]));
                expect (stopDB < -2.0 * nominal[slope] + 3.0,
                        juce::String ("LP slope ") + slopeNames[slope] + " dB/oct only reaches " + juce::String (stopDB, 1) + " dB two octaves up");
            }
        }

        beginTest ("Changing crossover frequency does not reset filter state (no click)");
        {
            CrossoverFilterBank bank;
            bank.prepare (sr, 256, 1);
            float f1[] = { 500.0f };
            float f2[] = { 520.0f };
            bank.configure (2, f1, allSlopes (3).data());

            std::array<juce::AudioBuffer<float>, Constants::kMaxRegions> outs;
            for (auto& o : outs) o.setSize (1, 256);
            juce::AudioBuffer<float> in (1, 256);

            float prev = 0.0f, maxJump = 0.0f, steadyJump = 0.0f;
            int n = 0;
            for (int block = 0; block < 200; ++block)
            {
                for (int i = 0; i < 256; ++i, ++n)
                    in.setSample (0, i, std::sin (2.0f * juce::MathConstants<float>::pi * 200.0f * (float) n / (float) sr));
                bank.configure (2, (block > 20 && (block % 2)) ? f2 : f1, allSlopes (3).data());
                bank.process (in, outs, in.getNumSamples());
                for (int i = 0; i < 256; ++i)
                {
                    const float y = outs[0].getSample (0, i) + outs[1].getSample (0, i);
                    const float d = std::abs (y - prev);
                    if (block > 20) maxJump = std::max (maxJump, d);
                    if (block <= 20 && block > 10) steadyJump = std::max (steadyJump, d);
                    prev = y;
                }
            }
            expect (maxJump < steadyJump * 1.05f + 1.0e-4f,
                    "frequency modulation produced a discontinuity: " + juce::String (maxJump) + " vs " + juce::String (steadyJump));
        }
    }
};

class LinearPhaseCrossoverTests : public juce::UnitTest
{
public:
    LinearPhaseCrossoverTests() : juce::UnitTest ("Linear-phase crossover", "AdvancedMB") {}

    static constexpr double sr = 48000.0;
    using Keys = std::array<juce::AudioBuffer<float>, LinearPhaseCrossover::kNumKeys>;

    void runTest() override
    {
        beginTest ("Bands sum to a pure delay equal to the reported latency; bands are linear phase");
        for (int slope = 0; slope < 6; ++slope)
        {
            LinearPhaseCrossover lp;
            lp.prepare (sr, 1);
            std::array<int, Constants::kMaxRegions> map;
            map.fill (-1);
            // gap | band0 | gap | band1 | band2 | gap
            const int layout[] = { -1, 0, -1, 1, 2, -1 };
            for (int i = 0; i < 6; ++i) map[(size_t) i] = layout[i];
            float freqs[Constants::kMaxRegionCrossovers] = { 80.0f, 400.0f, 1500.0f, 4000.0f, 12000.0f };
            lp.configure (6, map, freqs, allSlopes (slope).data());

            const int total = kFFTSize;
            juce::AudioBuffer<float> in (1, 512);
            Keys keys;
            for (auto& k : keys) k.setSize (1, 512);
            std::vector<float> sum ((size_t) total, 0.0f), band0 ((size_t) total, 0.0f);
            for (int pos = 0; pos < total; pos += 512)
            {
                in.clear();
                if (pos == 0) in.setSample (0, 0, 1.0f);
                lp.process (in, keys);
                for (int i = 0; i < 512; ++i)
                {
                    float s = 0.0f;
                    for (auto& k : keys) s += k.getSample (0, i);
                    sum[(size_t) (pos + i)] = s;
                    band0[(size_t) (pos + i)] = keys[0].getSample (0, i);
                }
            }
            const int lat = lp.getLatencySamples();
            float maxErr = 0.0f;
            for (int i = 0; i < total; ++i)
                maxErr = std::max (maxErr, std::abs (sum[(size_t) i] - (i == lat ? 1.0f : 0.0f)));
            expect (maxErr < 1.0e-5f, "slope " + juce::String (slope) + ": sum differs from a delayed impulse by " + juce::String (maxErr));

            float asym = 0.0f, peak = 0.0f;
            for (int n = 0; n < lat; ++n)
            {
                asym = std::max (asym, std::abs (band0[(size_t) (lat + n)] - band0[(size_t) (lat - n)]));
                peak = std::max (peak, std::abs (band0[(size_t) (lat + n)]));
            }
            expect (asym < 1.0e-5f * std::max (1.0f, peak), "band impulse response must be symmetric (linear phase)");

            // Band 0 (80-400 Hz) at its upper crossover: LR-like -6 dB times the
            // lower crossover's high-pass magnitude at 400 Hz.
            auto B = spectrum (band0);
            const size_t k = (size_t) std::round (400.0 * kFFTSize / sr);
            const double db = 20.0 * std::log10 (std::abs (B[k]));
            const double e[] = { 1, 2, 3, 4, 6, 8 };
            const double hp80 = 1.0 - 1.0 / (1.0 + std::pow (400.0 / 80.0, e[slope]));
            expectWithinAbsoluteError (db, 20.0 * std::log10 (0.5 * hp80), 0.5, "band edge level, slope " + juce::String (slope));
        }

        beginTest ("Layout changes crossfade without breaking the delayed-sum identity");
        {
            LinearPhaseCrossover lp;
            lp.prepare (sr, 2);
            std::array<int, Constants::kMaxRegions> one, two;
            one.fill (-1); two.fill (-1);
            one[1] = 0;                 // gap | band0 | gap
            two[1] = 0; two[3] = 1;     // gap | band0 | gap | band1 | gap
            float f1[Constants::kMaxRegionCrossovers] = { 200.0f, 2000.0f };
            float f2[Constants::kMaxRegionCrossovers] = { 200.0f, 2000.0f, 5000.0f, 9000.0f };
            Keys keys;
            for (auto& k : keys) k.setSize (2, 256);
            juce::AudioBuffer<float> in (2, 256);
            std::vector<float> x, y;
            for (int block = 0; block < 400; ++block)
            {
                if (block % 50 == 0)
                {
                    if ((block / 50) % 2) lp.configure (5, two, f2, allSlopes (3).data());
                    else                  lp.configure (3, one, f1, allSlopes (3).data());
                }
                for (int i = 0; i < 256; ++i)
                {
                    const float v = 0.5f * std::sin (0.031f * (float) (block * 256 + i)) + 0.2f * std::sin (0.6f * (float) (block * 256 + i));
                    in.setSample (0, i, v); in.setSample (1, i, v);
                    x.push_back (v);
                }
                lp.process (in, keys);
                for (int i = 0; i < 256; ++i)
                {
                    float s = 0.0f;
                    for (auto& k : keys) s += k.getSample (0, i);
                    y.push_back (s);
                }
            }
            const int lat = lp.getLatencySamples();
            float maxErr = 0.0f;
            for (size_t i = (size_t) lat + 8192; i < y.size(); ++i)
                maxErr = std::max (maxErr, std::abs (y[i] - x[i - (size_t) lat]));
            expect (maxErr < 1.0e-4f, "sum deviates from the delayed input during layout changes by " + juce::String (maxErr));
        }
    }
};

static CrossoverTests crossoverTests;
static LinearPhaseCrossoverTests linearPhaseCrossoverTests;
