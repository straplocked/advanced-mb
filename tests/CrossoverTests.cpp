/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "TestHelpers.h"
#include "dsp/CrossoverFilterBank.h"
#include "dsp/LinkwitzRileyFilter.h"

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
        bank.configure (numBands, freqs.data(), slope);

        juce::AudioBuffer<float> in (1, kFFTSize);
        in.clear();
        in.setSample (0, 0, 1.0f);

        std::array<juce::AudioBuffer<float>, Constants::kMaxRegions> outs;
        for (auto& o : outs) { o.setSize (1, kFFTSize); o.clear(); }

        bank.process (in, outs);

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
            bank.configure (2, f1, 3);

            std::array<juce::AudioBuffer<float>, Constants::kMaxRegions> outs;
            for (auto& o : outs) o.setSize (1, 256);
            juce::AudioBuffer<float> in (1, 256);

            float prev = 0.0f, maxJump = 0.0f, steadyJump = 0.0f;
            int n = 0;
            for (int block = 0; block < 200; ++block)
            {
                for (int i = 0; i < 256; ++i, ++n)
                    in.setSample (0, i, std::sin (2.0f * juce::MathConstants<float>::pi * 200.0f * (float) n / (float) sr));
                bank.configure (2, (block > 20 && (block % 2)) ? f2 : f1, 3);
                bank.process (in, outs);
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

static CrossoverTests crossoverTests;
