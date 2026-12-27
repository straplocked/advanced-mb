/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "TestHelpers.h"
#include "dsp/MultibandEngine.h"
#include <functional>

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
        p.regionCrossoverSlopes.fill (slope);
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
            b.range = -30.0f;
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

        beginTest ("Dynamic Phase leaves the signal untouched when no band changes the gain");
        {
            const std::vector<std::vector<int>> layouts { { -1, 0, -1 }, { 0, 1, 2, 3, 4, 5 },
                                                          { -1, 0, -1, 1, -1, 2, -1, 3, -1, 4, -1, 5, -1 } };
            for (auto& layout : layouts)
            {
                MultibandEngine dyn, mini;
                dyn.prepare (sr, 512, 2);
                mini.prepare (sr, 512, 2);
                auto freqs = logSpaced ((int) layout.size() - 1, 50.0f, 15000.0f);
                dyn.updateParameters (makeParams (layout, freqs, 3, 0));
                mini.updateParameters (makeParams (layout, freqs, 3, 2));
                auto hd = impulseThrough (dyn);
                auto hm = impulseThrough (mini);
                float tail = 0.0f, miniTail = 0.0f;
                for (size_t i = 1; i < hd.size(); ++i)
                {
                    tail = std::max (tail, std::abs (hd[i]));
                    miniTail = std::max (miniTail, std::abs (hm[i]));
                }
                expectWithinAbsoluteError (hd[0], 1.0f, 1.0e-6f, "Dynamic Phase impulse stays an impulse");
                expect (tail < 1.0e-6f, "Dynamic Phase adds no phase shift when idle (tail " + juce::String (tail) + ")");
                expect (miniTail > 1.0e-3f, "Minimum Phase is an allpass of the input (it does shift phase)");
            }
        }

        beginTest ("Dynamic Phase band gain matches the Minimum Phase magnitude");
        {
            // From 24 dB/oct up; at 12 dB/oct the Minimum Phase bands overlap so
            // much that the band never reaches its full gain, while the shelves do.
            for (int slope : { 3, 5 })
            for (float f : { 100.0f, 200.0f, 300.0f, 450.0f, 700.0f, 1000.0f, 1500.0f, 2200.0f, 3000.0f, 4500.0f, 8000.0f })
            {
                double gains[2] {};
                int idx = 0;
                for (int mode : { 0, 2 })
                {
                    MultibandEngine e;
                    e.prepare (sr, 512, 2);
                    auto p = makeParams ({ -1, 0, -1 }, { 300.0f, 3000.0f }, slope, mode);
                    p.bands[0].outputGain = -10.0f; // static band gain
                    e.updateParameters (p);
                    e.reset();
                    gains[idx++] = sineGainDB (e, f, -20.0f);
                }
                expectWithinAbsoluteError (gains[0], gains[1], 2.0,
                                           "slope " + juce::String (slope) + " at " + juce::String (f) + " Hz: dynamic "
                                           + juce::String (gains[0], 2) + " dB vs minimum " + juce::String (gains[1], 2) + " dB");
            }

            // The band's own range gets the full gain, the crossover points half of it (in dB).
            MultibandEngine e;
            e.prepare (sr, 512, 2);
            auto p = makeParams ({ -1, 0, -1 }, { 300.0f, 3000.0f }, 3, 0);
            p.bands[0].outputGain = -10.0f;
            e.updateParameters (p);
            e.reset();
            expectWithinAbsoluteError (sineGainDB (e, 1000.0f, -20.0f), -10.0, 0.5, "band centre gets the band gain");
            e.reset();
            expectWithinAbsoluteError (sineGainDB (e, 300.0f, -20.0f), -5.0, 0.3, "crossover point gets half the gain in dB");
            e.reset();
            expectWithinAbsoluteError (sineGainDB (e, 50.0f, -20.0f), 0.0, 0.3, "far below the band is untouched");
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
                { false, -20.0f, 4.0f, -30.0f, -10.0f, -7.5f,  "downward compression 4:1, 10 dB over" },
                { false, -20.0f, 4.0f,  -3.0f, -10.0f, -3.0f,  "downward compression limited by range" },
                { false, -20.0f, 2.0f,  10.0f, -40.0f, 10.0f,  "upward compression (positive range)" },
                { true,  -20.0f, 2.0f, -30.0f, -30.0f, -10.0f, "downward expansion 2:1, 10 dB under" },
                { true,  -20.0f, 2.0f,   6.0f, -10.0f, 6.0f,   "upward expansion (positive range) limited" },
            };
            for (int mode : { 0, 1, 2 })
            for (auto& c : cases)
            {
                MultibandEngine e;
                e.prepare (sr, 512, 2);
                auto p = makeParams ({ -1, 0, -1 }, { 300.0f, 3000.0f }, 3, mode);
                auto& b = p.bands[0];
                b.expandMode = c.expand; b.threshold = c.thr; b.ratio = c.ratio; b.range = c.range;
                b.knee = 0.0f; b.attackMs = 1.0f; b.releaseMs = 50.0f; b.bandFrequency = 1000.0f;
                e.updateParameters (p);
                // Sine RMS is 3 dB below its peak; detector is peak-based, so feed peak = inDB.
                const double g = sineGainDB (e, 1000.0f, c.inDB);
                expectWithinAbsoluteError (g, (double) c.expectedDB, 0.6, juce::String (c.name) + (mode == 1 ? " (linear phase)" : mode == 2 ? " (minimum phase)" : " (dynamic phase)"));
            }
        }

        beginTest ("Lookahead: reported latency equals the measured delay and catches transients earlier");
        {
            for (float la : { 0.0f, 1.0f, 5.0f, 20.0f })
            {
                MultibandEngine e;
                e.prepare (sr, 512, 2);
                auto p = makeParams ({ -1, 0, -1 }, { 300.0f, 3000.0f });
                p.bands[0].lookaheadMs = la;
                e.updateParameters (p);
                auto h = impulseThrough (e);
                int onset = 0;
                while (onset < (int) h.size() && std::abs (h[(size_t) onset]) < 1.0e-6f)
                    ++onset;
                expectEquals (e.getLatencySamples(), (int) std::round (la * 0.001 * sr), "reported latency");
                expectEquals (onset, e.getLatencySamples(), "impulse onset at " + juce::String (la) + " ms lookahead");
                auto flat = measureFlatness (h, sr);
                expect (flat.maxDevDB < 0.02, "idle lookahead path stays flat");
            }

            auto burstPeak = [] (float la)
            {
                MultibandEngine e;
                e.prepare (sr, 512, 2);
                auto p = makeParams ({ -1, 0, -1 }, { 300.0f, 3000.0f });
                auto& b = p.bands[0];
                b.threshold = -30.0f; b.ratio = 20.0f; b.knee = 0.0f; b.attackMs = 2.0f; b.releaseMs = 100.0f;
                b.lookaheadMs = la;
                e.updateParameters (p);
                juce::AudioBuffer<float> buf (2, 512);
                float peak = 0.0f;
                const int lat = e.getLatencySamples();
                for (int pos = 0; pos < 48000; pos += 512)
                {
                    for (int i = 0; i < 512; ++i)
                        for (int ch = 0; ch < 2; ++ch)
                            buf.setSample (ch, i, (pos + i) >= 24000 ? sine (1000.0f, pos + i, 0.9f) : 0.0f);
                    e.process (buf);
                    for (int i = 0; i < 512; ++i)
                    {
                        const int t = pos + i - lat; // time in the input timeline
                        if (t >= 24000 && t < 24000 + 240)
                            peak = std::max (peak, std::abs (buf.getSample (0, i)));
                    }
                }
                return peak;
            };
            const float without = burstPeak (0.0f), with = burstPeak (5.0f);
            expect (with < without * 0.5f, "5 ms lookahead should tame the first 5 ms of a burst: "
                                           + juce::String (with, 3) + " vs " + juce::String (without, 3));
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

class RoutingTests : public juce::UnitTest
{
public:
    RoutingTests() : juce::UnitTest ("Sidechain, Mid/Side and audition", "AdvancedMB") {}

    static constexpr double sr = 48000.0;

    struct Levels { double l, r, mid, side; };

    /** Run 1.5 s of (stereo) sines through the engine; returns output RMS (dB) of the last half. */
    static Levels run (MultibandEngine& e, std::function<void (int n, float& l, float& r, float& scL, float& scR)> gen,
                       bool withSidechain)
    {
        const int total = (int) (sr * 1.5);
        juce::AudioBuffer<float> buf (2, 480), sc (2, 480);
        double sl = 0, sr2 = 0, sm = 0, ss = 0;
        int count = 0;
        for (int pos = 0; pos < total; pos += 480)
        {
            for (int i = 0; i < 480; ++i)
            {
                float l, r, a, b;
                gen (pos + i, l, r, a, b);
                buf.setSample (0, i, l); buf.setSample (1, i, r);
                sc.setSample (0, i, a); sc.setSample (1, i, b);
            }
            e.process (buf, withSidechain ? &sc : nullptr);
            if (pos > total / 2)
                for (int i = 0; i < 480; ++i, ++count)
                {
                    const double l = buf.getSample (0, i), r = buf.getSample (1, i);
                    sl += l * l; sr2 += r * r;
                    sm += 0.25 * (l + r) * (l + r); ss += 0.25 * (l - r) * (l - r);
                }
        }
        auto db = [count] (double x) { return 10.0 * std::log10 (std::max (1.0e-20, x / count)); };
        return { db (sl), db (sr2), db (sm), db (ss) };
    }

    static float s1k (int n, float amp) { return amp * std::sin (2.0f * juce::MathConstants<float>::pi * 1000.0f * (float) n / (float) sr); }

    static MultibandParameters compressingBand()
    {
        auto p = EngineTests::makeParams ({ -1, 0, -1 }, { 300.0f, 3000.0f });
        auto& b = p.bands[0];
        b.threshold = -30.0f; b.ratio = 10.0f; b.range = -30.0f; b.knee = 0.0f;
        b.attackMs = 1.0f; b.releaseMs = 50.0f;
        return p;
    }

    void runTest() override
    {
        const float quiet = juce::Decibels::decibelsToGain (-40.0f);
        const float loud = juce::Decibels::decibelsToGain (-6.0f);

        beginTest ("External sidechain drives the band detector");
        {
            auto p = compressingBand();
            p.bands[0].scExternal = true;
            MultibandEngine e; e.prepare (sr, 480, 2); e.updateParameters (p);
            auto gen = [&] (int n, float& l, float& r, float& a, float& b) { l = r = s1k (n, quiet); a = b = s1k (n, loud); };
            auto withSC = run (e, gen, true);
            MultibandEngine e2; e2.prepare (sr, 480, 2); e2.updateParameters (p);
            auto noSC = run (e2, gen, false);
            const double inDB = 20.0 * std::log10 (quiet) - 3.01;
            expectWithinAbsoluteError (noSC.l, inDB, 0.5, "without a sidechain bus the quiet band is untouched");
            expect (withSC.l < inDB - 15.0, "loud sidechain must compress the quiet band: " + juce::String (withSC.l - inDB, 2) + " dB");
        }

        beginTest ("Free sidechain mode filters the detector");
        {
            auto p = compressingBand();
            p.bands[0].scMode = 1;
            p.bands[0].scFreqLo = 5000.0f; p.bands[0].scFreqHi = 10000.0f;
            MultibandEngine e; e.prepare (sr, 480, 2); e.updateParameters (p);
            auto out = run (e, [&] (int n, float& l, float& r, float& a, float& b) { l = r = s1k (n, loud); a = b = 0.0f; }, false);
            const double inDB = 20.0 * std::log10 (loud) - 3.01;
            expectWithinAbsoluteError (out.l, inDB, 0.5, "1 kHz is outside the 5-10 kHz detector range: no compression");

            p.bands[0].scFreqLo = 500.0f; p.bands[0].scFreqHi = 2000.0f;
            MultibandEngine e2; e2.prepare (sr, 480, 2); e2.updateParameters (p);
            auto out2 = run (e2, [&] (int n, float& l, float& r, float& a, float& b) { l = r = s1k (n, loud); a = b = 0.0f; }, false);
            expect (out2.l < inDB - 15.0, "1 kHz inside the detector range must compress");
        }

        beginTest ("Mid/Side mode compresses mid and side independently");
        {
            // Loud mid, quiet side (side is a 1 kHz cosine so it is independent).
            auto gen = [&] (int n, float& l, float& r, float& a, float& b)
            {
                const float m = s1k (n, loud);
                const float sd = quiet * std::cos (2.0f * juce::MathConstants<float>::pi * 1000.0f * (float) n / (float) sr);
                l = m + sd; r = m - sd; a = b = 0.0f;
            };
            auto p = compressingBand();
            p.bands[0].stereoMode = 1;
            MultibandEngine e; e.prepare (sr, 480, 2); e.updateParameters (p);
            auto ms = run (e, gen, false);
            const double sideIn = 20.0 * std::log10 (quiet) - 3.01;
            const double midIn = 20.0 * std::log10 (loud) - 3.01;
            expectWithinAbsoluteError (ms.side, sideIn, 0.5, "quiet side untouched in M/S mode");
            expect (ms.mid < midIn - 15.0, "loud mid compressed in M/S mode");

            p.bands[0].stereoMode = 0;
            MultibandEngine e2; e2.prepare (sr, 480, 2); e2.updateParameters (p);
            auto lr = run (e2, gen, false);
            expect (lr.side < sideIn - 15.0, "in linked L/R mode the side follows the mid's gain reduction");
        }

        beginTest ("Audition outputs what the band detector hears");
        {
            auto p = compressingBand();
            p.bands[0].audition = true;
            p.bands[0].scMode = 1;
            p.bands[0].scFreqLo = 5000.0f; p.bands[0].scFreqHi = 10000.0f;
            MultibandEngine e; e.prepare (sr, 480, 2); e.updateParameters (p);
            auto out = run (e, [&] (int n, float& l, float& r, float& a, float& b) { l = r = s1k (n, loud); a = b = 0.0f; }, false);
            expect (out.l < -40.0, "detector band 5-10 kHz hears (almost) nothing of a 1 kHz tone: " + juce::String (out.l, 1));

            p.bands[0].scMode = 0;
            MultibandEngine e2; e2.prepare (sr, 480, 2); e2.updateParameters (p);
            auto out2 = run (e2, [&] (int n, float& l, float& r, float& a, float& b) { l = r = s1k (n, loud); a = b = 0.0f; }, false);
            const double inDB = 20.0 * std::log10 (loud) - 3.01;
            expectWithinAbsoluteError (out2.l, inDB, 1.0, "band-mode audition is the uncompressed band signal");
        }
    }
};

class EngineBenchmark : public juce::UnitTest
{
public:
    EngineBenchmark() : juce::UnitTest ("CPU benchmark", "AdvancedMB") {}

    void runTest() override
    {
        beginTest ("Worst-case layout (6 bands + 7 gaps) stays well inside real time");
        const double sr = 48000.0;
        struct Case { const char* name; int slope; float lookahead; int mode; };
        for (auto c : { Case { "13 regions, 24 dB/oct, minimum phase", 3, 0.0f, 2 },
                        Case { "13 regions, 24 dB/oct", 3, 0.0f, 0 },
                        Case { "13 regions, 48 dB/oct", 5, 0.0f, 0 },
                        Case { "13 regions, 48 dB/oct, 5 ms lookahead", 5, 5.0f, 0 },
                        Case { "13 regions, linear phase", 3, 0.0f, 1 },
                        Case { "13 regions, linear phase, 5 ms lookahead", 3, 5.0f, 1 } })
        {
            MultibandEngine e;
            e.prepare (sr, 512, 2);
            auto p = EngineTests::makeParams ({ -1, 0, -1, 1, -1, 2, -1, 3, -1, 4, -1, 5, -1 },
                                              TestHelpers::logSpaced (12, 40.0f, 16000.0f), c.slope, c.mode);
            for (auto& b : p.bands) { b.threshold = -30.0f; b.ratio = 4.0f; b.lookaheadMs = c.lookahead; }
            e.updateParameters (p);
            juce::AudioBuffer<float> buf (2, 512);
            juce::Random rng (1);
            const int blocks = (int) (sr * 10.0 / 512.0); // 10 s of audio
            const auto start = juce::Time::getMillisecondCounterHiRes();
            for (int k = 0; k < blocks; ++k)
            {
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < 512; ++i)
                        buf.setSample (ch, i, rng.nextFloat() - 0.5f);
                e.updateParameters (p);
                e.process (buf);
            }
            const double ms = juce::Time::getMillisecondCounterHiRes() - start;
            const double percent = ms / 10000.0 * 100.0;
            logMessage (juce::String (c.name) + ": " + juce::String (percent, 2) + " % of one core in real time");
            expect (percent < 50.0, "far too slow: " + juce::String (percent, 1) + " %");
        }
    }
};

static EngineTests engineTests;
static EngineBenchmark engineBenchmark;
static RoutingTests routingTests;
