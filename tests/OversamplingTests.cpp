/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "TestHelpers.h"
#include "dsp/OversampledEngine.h"
#include "PluginProcessor.h"
#include <cmath>

class OversamplingTests : public juce::UnitTest
{
public:
    OversamplingTests() : juce::UnitTest ("Oversampling", "AdvancedMB") {}

    static constexpr double sr = 48000.0;

    static MultibandParameters params (int osIndex, int mode = 0)
    {
        MultibandParameters p;
        p.processMode = mode;
        p.oversampleIndex = osIndex;
        p.numRegions = 3;
        p.regionSlotMap.fill (-1);
        p.regionSlotMap[1] = 0;
        p.regionCrossoverFreqs[0] = 300.0f;
        p.regionCrossoverFreqs[1] = 3000.0f;
        p.numBands = 1;
        p.mix = 100.0f;
        for (auto& b : p.bands)
        {
            b.threshold = 0.0f; b.ratio = 1.0f; b.knee = 0.0f; b.range = -30.0f; b.outputGain = 0.0f;
        }
        return p;
    }

    /** Runs a 1 kHz sine (peak ampDB) for 1 s; returns {gain in dB, residual vs the input delayed by the latency, in dB}. */
    static std::pair<double, double> runSine (OversampledEngine& e, const MultibandParameters& p, float ampDB, int block = 480,
                                              float freq = 1000.0f)
    {
        const float amp = juce::Decibels::decibelsToGain (ampDB);
        const int total = (int) sr;
        const int lat = e.getLatencySamples();
        auto x = [amp, freq] (int n) { return n < 0 ? 0.0f : amp * std::sin (2.0f * juce::MathConstants<float>::pi * freq * (float) n / (float) sr); };

        juce::AudioBuffer<float> buf (2, block);
        double sumIn = 0.0, sumOut = 0.0, sumErr = 0.0;
        for (int pos = 0; pos < total; pos += block)
        {
            for (int i = 0; i < block; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    buf.setSample (ch, i, x (pos + i));
            e.updateParameters (p);
            e.process (buf);
            if (pos > total / 2)
                for (int i = 0; i < block; ++i)
                {
                    const double ref = x (pos + i - lat);
                    const double y = buf.getSample (0, i);
                    sumIn += ref * ref;
                    sumOut += y * y;
                    sumErr += (y - ref) * (y - ref);
                }
        }
        return { 10.0 * std::log10 (sumOut / sumIn), 10.0 * std::log10 (sumErr / sumIn + 1.0e-30) };
    }

    /** Kick-like 60 Hz hits (50 ms decay, 4 per second) for 2 s; returns output/input level in dB over the second half. */
    static double runHits (OversampledEngine& e, const MultibandParameters& p, int block = 480)
    {
        const int total = 2 * (int) sr;
        auto x = [] (int n)
        {
            const int t = n % ((int) sr / 4);
            return 0.5f * std::exp (-(float) t / (0.05f * (float) sr))
                        * std::sin (2.0f * juce::MathConstants<float>::pi * 60.0f * (float) t / (float) sr);
        };

        juce::AudioBuffer<float> buf (2, block);
        double sumIn = 0.0, sumOut = 0.0;
        for (int pos = 0; pos < total; pos += block)
        {
            for (int i = 0; i < block; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    buf.setSample (ch, i, x (pos + i));
            e.updateParameters (p);
            e.process (buf);
            if (pos >= total / 2)
                for (int i = 0; i < block; ++i)
                {
                    const double in = x (pos + i);
                    sumIn += in * in;
                    sumOut += (double) buf.getSample (0, i) * buf.getSample (0, i);
                }
        }
        return 10.0 * std::log10 (sumOut / sumIn);
    }

    void runTest() override
    {
        beginTest ("Idle at 1x / 2x / 4x: output is the input delayed by the reported latency");
        {
            int previousLatency = -1;
            for (int os = 0; os <= 2; ++os)
            for (int mode : { 0, 2 })
            {
                OversampledEngine e;
                e.prepare (sr, 480, 2);
                auto p = params (os, mode);
                e.updateParameters (p);
                expectEquals (e.getFactorIndex(), os);
                auto [gain, residual] = runSine (e, p, -6.0f);
                expectWithinAbsoluteError (gain, 0.0, 0.05, "idle gain, factor index " + juce::String (os));
                // Minimum Phase is an allpass (phase-shifted), so only Dynamic Phase can null.
                if (mode == 0)
                expect (residual < -60.0, "aligned with reported latency (" + juce::String (e.getLatencySamples())
                                          + " samples), residual " + juce::String (residual, 1) + " dB, factor index " + juce::String (os));
                if (mode == 0)
                {
                    if (os == 0)
                        expectEquals (e.getLatencySamples(), 0, "1x adds no latency");
                    else
                        expect (e.getLatencySamples() > previousLatency, "higher factor reports the filter latency");
                    previousLatency = e.getLatencySamples();
                }
                expect (e.getLatencySamples() <= e.getMaxLatencySamples(), "within the bypass delay bound");
            }
        }

        beginTest ("Compression works the same at every factor");
        {
            for (int mode : { 0, 1, 2 })
            for (int os = 0; os <= 2; ++os)
            {
                OversampledEngine e;
                e.prepare (sr, 480, 2);
                auto p = params (os, mode);
                auto& b = p.bands[0];
                b.threshold = -20.0f; b.ratio = 4.0f; b.knee = 0.0f; b.attackMs = 1.0f; b.releaseMs = 50.0f;
                e.updateParameters (p);
                auto [gain, residual] = runSine (e, p, -10.0f);
                juce::ignoreUnused (residual);
                expectWithinAbsoluteError (gain, -7.5, 0.6, "4:1, 10 dB over, mode " + juce::String (mode) + ", factor index " + juce::String (os));
            }
        }

        beginTest ("Oversampling does not change how hard a low band compresses");
        {
            // Low notes have long gaps between peaks, so a detector that
            // releases per *fast* sample would let go 4x sooner at 4x.
            for (int mode : { 0, 2 })
            {
                double gains[3] {};
                for (int os = 0; os <= 2; ++os)
                {
                    OversampledEngine e;
                    e.prepare (sr, 480, 2);
                    auto p = params (os, mode);
                    p.regionCrossoverFreqs[0] = 40.0f;   // band = 40 Hz .. 3 kHz
                    auto& b = p.bands[0];
                    b.threshold = -30.0f; b.ratio = 8.0f; b.knee = 0.0f; b.attackMs = 0.1f; b.releaseMs = 20.0f;
                    e.updateParameters (p);
                    gains[os] = runHits (e, p);
                }
                logMessage ("60 Hz hits, gain per factor, mode " + juce::String (mode) + ": " + juce::String (gains[0], 3) + " / "
                            + juce::String (gains[1], 3) + " / " + juce::String (gains[2], 3));
                for (int os = 1; os <= 2; ++os)
                    expectWithinAbsoluteError (gains[os], gains[0], 0.1,
                                               "60 Hz hits, 8:1, mode " + juce::String (mode) + ", factor index " + juce::String (os)
                                               + " (1x " + juce::String (gains[0], 2) + " dB)");
            }
        }

        beginTest ("Shared oversampler keeps 15 kHz aligned with its reported latency");
        {
            // Guards pfs-core's exact-latency fix: JUCE's fractional-delay
            // latency shifted the top octave in time at 4x and up.
            pfs::Oversampler<2> os;
            const int block = 480;
            os.prepare (sr, block, 1);
            for (int idx = 1; idx <= 2; ++idx)
            {
                os.setFactor (idx);
                os.reset();
                const int lat = os.getLatencySamples();
                juce::AudioBuffer<float> buf (1, block);
                double err = 0.0, ref = 0.0;
                auto x = [] (int n) { return n < 0 ? 0.0 : std::sin (2.0 * juce::MathConstants<double>::pi * 15000.0 * n / sr); };
                for (int pos = 0; pos < block * 100; pos += block)
                {
                    for (int i = 0; i < block; ++i)
                        buf.setSample (0, i, (float) x (pos + i));
                    os.upsample (buf);
                    os.downsample (buf);
                    if (pos >= block * 50)
                        for (int i = 0; i < block; ++i)
                        {
                            const double r = x (pos + i - lat);
                            err += (buf.getSample (0, i) - r) * (buf.getSample (0, i) - r);
                            ref += r * r;
                        }
                }
                const double residual = 10.0 * std::log10 (err / ref + 1.0e-30);
                expect (residual < -40.0, "factor index " + juce::String (idx) + ": residual " + juce::String (residual, 1) + " dB");
            }
        }

        beginTest ("Hosts sending blocks larger than prepared are handled at 4x");
        {
            OversampledEngine e;
            e.prepare (sr, 256, 2);
            auto p = params (2);
            e.updateParameters (p);
            auto [gain, residual] = runSine (e, p, -6.0f, 1000);
            expectWithinAbsoluteError (gain, 0.0, 0.05, "idle gain with 1000-sample blocks");
            expect (residual < -60.0, "aligned, residual " + juce::String (residual, 1) + " dB");
        }

        beginTest ("Switching the factor while running stays finite and reports the new latency");
        {
            OversampledEngine e;
            e.prepare (sr, 480, 2);
            juce::AudioBuffer<float> buf (2, 480);
            juce::Random rng (3);
            for (int k = 0; k < 300; ++k)
            {
                auto p = params ((k / 20) % 3);
                p.bands[0].threshold = -30.0f; p.bands[0].ratio = 8.0f;
                e.updateParameters (p);
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < 480; ++i)
                        buf.setSample (ch, i, rng.nextFloat() - 0.5f);
                e.process (buf);
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < 480; ++i)
                        expect (std::isfinite (buf.getSample (ch, i)) && std::abs (buf.getSample (ch, i)) < 4.0f);
                expectEquals (e.getFactorIndex(), (k / 20) % 3);
            }
        }

        beginTest ("Processor reports the oversampling latency to the host");
        {
            AdvancedMBProcessor proc;
            proc.prepareToPlay (sr, 512);
            auto* os = proc.getAPVTS().getParameter ("oversample");
            juce::AudioBuffer<float> buf (2, 512);
            juce::MidiBuffer midi;
            int latencies[3] {};
            for (int i = 0; i < 3; ++i)
            {
                os->setValueNotifyingHost (os->convertTo0to1 ((float) i));
                for (int block = 0; block < 4; ++block)     // the switch waits for a short fade
                {
                    buf.clear();
                    proc.processBlock (buf, midi);
                }
                latencies[i] = proc.getLatencySamples();
                expectEquals (latencies[i], proc.getOversampledEngine().getLatencySamples());
            }
            expectEquals (latencies[0], 0, "Off adds no latency");
            expect (latencies[1] > 0 && latencies[2] > latencies[1], "2x and 4x report their filter latency");
            proc.releaseResources();
        }
    }
};

static OversamplingTests oversamplingTests;
