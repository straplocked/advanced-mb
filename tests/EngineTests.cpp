/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "TestHelpers.h"
#include "dsp/MultibandEngine.h"

using namespace TestHelpers;

class EngineTests : public juce::UnitTest
{
public:
    EngineTests() : juce::UnitTest ("Multiband engine", "AdvancedMB") {}

    static constexpr double sr = 48000.0;

    /** Regions: gap | band(slot0) | gap ... built from a list of slots (-1 = gap). */
    static MultibandParameters makeParams (const std::vector<int>& regionSlots, const std::vector<float>& freqs,
                                           int slope = 3, int mode = 0)
    {
        MultibandParameters p;
        p.processMode = mode;
        p.numRegions = (int) regionSlots.size();
        p.regionSlotMap.fill (-1);
        for (size_t i = 0; i < regionSlots.size(); ++i)
            p.regionSlotMap[i] = regionSlots[i];
        for (size_t i = 0; i < freqs.size(); ++i)
            p.regionCrossoverFreqs[i] = freqs[i];
        p.regionCrossoverSlope = slope;
        p.mix = 100.0f;
        p.globalOutput = 0.0f;
        int nb = 0;
        for (auto s : regionSlots) if (s >= 0) ++nb;
        p.numBands = nb;
        for (auto& b : p.bands)
        {
            // Neutral band: threshold at 0 dBFS, ratio 1 => no gain change.
            b.threshold = 0.0f;
            b.ratio = 1.0f;
            b.knee = 0.0f;
            b.range = 30.0f;
            b.outputGain = 0.0f;
        }
        return p;
    }

    static std::vector<float> impulseThrough (MultibandEngine& e, int block = 512)
    {
        juce::AudioBuffer<float> buf (2, kFFTSize);
        buf.clear();
        buf.setSample (0, 0, 1.0f);
        buf.setSample (1, 0, 1.0f);
        for (int pos = 0; pos < kFFTSize; pos += block)
        {
            const int n = std::min (block, kFFTSize - pos);
            juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), 2, pos, n);
            e.process (view);
        }
        return std::vector<float> (buf.getReadPointer (0), buf.getReadPointer (0) + kFFTSize);
    }

    static float sine (float f, int n, float amp = 0.5f)
    {
        return amp * std::sin (2.0f * juce::MathConstants<float>::pi * f * (float) n / (float) sr);
    }

    /** Process a sine and return its steady-state output RMS in dB. */
    static double sineGainDB (MultibandEngine& e, float freq, float ampDB)
    {
        const float amp = juce::Decibels::decibelsToGain (ampDB);
        const int total = (int) sr * 2;
        juce::AudioBuffer<float> buf (2, 512);
        double sumIn = 0.0, sumOut = 0.0;
        for (int pos = 0; pos < total; pos += 512)
        {
            for (int i = 0; i < 512; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    buf.setSample (ch, i, sine (freq, pos + i, amp));
            juce::AudioBuffer<float> in; in.makeCopyOf (buf);
            e.process (buf);
            if (pos > total / 2)
                for (int i = 0; i < 512; ++i)
                {
                    sumIn += (double) in.getSample (0, i) * in.getSample (0, i);
                    sumOut += (double) buf.getSample (0, i) * buf.getSample (0, i);
                }
        }
        return 10.0 * std::log10 (sumOut / sumIn);
    }

    void runTest() override
    {
        beginTest ("Idle bands sum flat in every processing mode; reported latency equals measured delay");
        {
            const std::vector<std::vector<int>> layouts {
                { -1, 0, -1 },                    // one band with gaps (default after first click)
                { 0, 1, 2, 3, 4, 5 },             // six adjacent bands
                { -1, 0, -1, 1, -1, 2, -1, 3, -1, 4, -1, 5, -1 } // 13 regions
            };
            for (int mode = 0; mode < 3; ++mode)
            {
                for (auto& layout : layouts)
                {
                    MultibandEngine e;
                    e.prepare (sr, 512, 2);
                    auto freqs = logSpaced ((int) layout.size() - 1, 50.0f, 15000.0f);
                    e.updateParameters (makeParams (layout, freqs, 3, mode));
                    auto h = impulseThrough (e);
                    auto flat = measureFlatness (h, sr);
                    expect (flat.maxDevDB < 0.02, "mode " + juce::String (mode) + ", " + juce::String ((int) layout.size())
                            + " regions: deviation " + juce::String (flat.maxDevDB, 4) + " dB at " + juce::String (flat.worstFreq, 1) + " Hz");
                    // Onset of the impulse response (first non-zero sample) is the
                    // true bulk delay: a delay line outputs exact zeros before it.
                    // (The IIR allpass phase moves the peak a few samples but
                    // adds no bulk delay.)
                    int onset = 0;
                    while (onset < (int) h.size() && std::abs (h[(size_t) onset]) < 1.0e-6f)
                        ++onset;
                    expectEquals (onset, e.getLatencySamples(),
                                  "mode " + juce::String (mode) + ": impulse onset must equal reported latency");
                }
            }
        }

        beginTest ("Mix below 100% stays flat (dry path is phase-aligned)");
        {
            MultibandEngine e;
            e.prepare (sr, 512, 2);
            auto p = makeParams ({ -1, 0, -1, 1, -1 }, { 100.0f, 400.0f, 2000.0f, 8000.0f });
            p.mix = 50.0f;
            e.updateParameters (p);
            e.reset(); // jump smoothers to target
            auto h = impulseThrough (e);
            auto flat = measureFlatness (h, sr);
            expect (flat.maxDevDB < 0.02, "Mix 50%: deviation " + juce::String (flat.maxDevDB, 4) + " dB at " + juce::String (flat.worstFreq, 1) + " Hz");
        }

        beginTest ("Blocks larger than prepared size are processed in chunks with identical output");
        {
            MultibandEngine a, b;
            a.prepare (sr, 64, 2);
            b.prepare (sr, 64, 2);
            auto p = makeParams ({ -1, 0, -1 }, { 200.0f, 3000.0f });
            p.bands[0].threshold = -30.0f; p.bands[0].ratio = 4.0f;
            a.updateParameters (p);
            b.updateParameters (p);

            juce::Random rng (42);
            juce::AudioBuffer<float> big (2, 4096);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 4096; ++i)
                    big.setSample (ch, i, rng.nextFloat() * 2.0f - 1.0f);
            juce::AudioBuffer<float> small; small.makeCopyOf (big);

            a.process (big); // 4096 > 64
            for (int pos = 0; pos < 4096; pos += 64)
            {
                juce::AudioBuffer<float> view (small.getArrayOfWritePointers(), 2, pos, 64);
                b.process (view);
            }
            float maxDiff = 0.0f;
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 4096; ++i)
                    maxDiff = std::max (maxDiff, std::abs (big.getSample (ch, i) - small.getSample (ch, i)));
            expect (TestHelpers::allFinite (big));
            expectLessThan (maxDiff, 1.0e-5f);
        }

        beginTest ("Adding and removing a band does not click");
        {
            for (float freq : { 80.0f, 1000.0f, 6000.0f })
            {
                MultibandEngine e;
                e.prepare (sr, 256, 2);
                auto through = makeParams ({}, {});
                auto oneBand = makeParams ({ -1, 0, -1 }, { 500.0f, 2000.0f });
                auto twoBands = makeParams ({ -1, 0, -1, 1, -1 }, { 500.0f, 2000.0f, 3000.0f, 9000.0f });
                // An actively compressing band so that the removal changes gain.
                for (auto* p : { &oneBand, &twoBands })
                {
                    p->bands[0].threshold = -30.0f; p->bands[0].ratio = 4.0f;
                }

                const float w = 2.0f * juce::MathConstants<float>::pi * freq / (float) sr;
                const float steadyD2 = 0.5f * w * w;  // max |2nd difference| of a 0.5-amplitude sine

                juce::AudioBuffer<float> buf (2, 256);
                float y1 = 0.0f, y2 = 0.0f, worstD2 = 0.0f;
                int worstAt = 0;
                int n = 0;
                for (int block = 0; block < 400; ++block)
                {
                    const auto& p = block < 100 ? through : block < 200 ? oneBand : block < 300 ? twoBands : oneBand;
                    e.updateParameters (p);
                    for (int i = 0; i < 256; ++i, ++n)
                        for (int ch = 0; ch < 2; ++ch)
                            buf.setSample (ch, i, sine (freq, n));
                    e.process (buf);
                    for (int i = 0; i < 256; ++i)
                    {
                        const float y = buf.getSample (0, i);
                        if (block > 2 && std::abs (y - 2.0f * y1 + y2) > worstD2)
                        {
                            worstD2 = std::abs (y - 2.0f * y1 + y2);
                            worstAt = block * 256 + i;
                        }
                        y2 = y1; y1 = y;
                    }
                }
                // A click shows up as a second difference far above the sine's own.
                expect (worstD2 < steadyD2 * 3.0f + 2.0e-4f,
                        juce::String (freq) + " Hz: worst 2nd difference " + juce::String (worstD2, 6)
                        + " vs steady-state " + juce::String (steadyD2, 6) + " at sample " + juce::String (worstAt));
            }
        }

        beginTest ("Static curves: downward/upward compression and expansion");
        {
            struct Case { bool expand; float thr, ratio, range, inDB, expectedDB; const char* name; };
            const Case cases[] = {
                { false, -20.0f, 4.0f,  30.0f, -10.0f, -7.5f,  "downward compression 4:1, 10 dB over" },
                { false, -20.0f, 4.0f,   3.0f, -10.0f, -3.0f,  "downward compression limited by range" },
                { false, -20.0f, 2.0f, -10.0f, -40.0f, 10.0f,  "upward compression (negative range)" },
                { true,  -20.0f, 2.0f,  30.0f, -30.0f, -10.0f, "downward expansion 2:1, 10 dB under" },
                { true,  -20.0f, 2.0f,  -6.0f, -10.0f, 6.0f,   "upward expansion (negative range) limited" },
            };
            for (auto& c : cases)
            {
                MultibandEngine e;
                e.prepare (sr, 512, 2);
                auto p = makeParams ({ -1, 0, -1 }, { 300.0f, 3000.0f });
                auto& b = p.bands[0];
                b.expandMode = c.expand; b.threshold = c.thr; b.ratio = c.ratio; b.range = c.range;
                b.knee = 0.0f; b.attackMs = 1.0f; b.releaseMs = 50.0f; b.bandFrequency = 1000.0f;
                e.updateParameters (p);
                // Sine RMS is 3 dB below its peak; detector is peak-based, so feed peak = inDB.
                const double g = sineGainDB (e, 1000.0f, c.inDB);
                expectWithinAbsoluteError (g, (double) c.expectedDB, 0.6, c.name);
            }
        }

        beginTest ("Output and mix changes are smoothed (no zipper steps)");
        {
            MultibandEngine e;
            e.prepare (sr, 256, 2);
            auto p = makeParams ({ -1, 0, -1 }, { 300.0f, 3000.0f });
            e.updateParameters (p);
            juce::AudioBuffer<float> buf (2, 256);
            buf.clear();
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 256; ++i) buf.setSample (ch, i, 0.5f);
            e.process (buf);
            p.globalOutput = -12.0f;
            e.updateParameters (p);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 256; ++i) buf.setSample (ch, i, 0.5f);
            e.process (buf);
            // First sample after the change must still be close to the old gain.
            expect (buf.getSample (0, 0) > 0.45f, "output gain jumped instantly: " + juce::String (buf.getSample (0, 0)));
        }
    }
};

static EngineTests engineTests;
