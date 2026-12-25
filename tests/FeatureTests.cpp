/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "TestHelpers.h"
#include "PluginProcessor.h"
#include "dsp/DynamicPhaseEQ.h"
#include "parameters/StateMigration.h"

using namespace TestHelpers;
namespace BP = ParameterIDs::Band;
namespace GP = ParameterIDs::Global;

namespace
{
    constexpr double kRate = 48000.0;

    void set (AdvancedMBProcessor& p, const juce::String& id, float value)
    {
        auto* param = p.getAPVTS().getParameter (id);
        param->setValueNotifyingHost (param->convertTo0to1 (value));
    }
    void set (AdvancedMBProcessor& p, int slot, const juce::String& suffix, float value) { set (p, ParameterIDs::bandParam (slot, suffix), value); }
    float get (AdvancedMBProcessor& p, const juce::String& id) { return p.getAPVTS().getRawParameterValue (id)->load(); }
    float get (AdvancedMBProcessor& p, int slot, const juce::String& suffix) { return get (p, ParameterIDs::bandParam (slot, suffix)); }

    struct Levels { float left, right, mid, side; };

    /** Output level in dB relative to the input, for a tone on L and another phase on R. */
    Levels measure (AdvancedMBProcessor& p, float hz, float midLevel, float sideLevel)
    {
        p.prepareToPlay (kRate, 480);
        juce::AudioBuffer<float> b (juce::jmax (2, p.getTotalNumInputChannels()), 480);
        juce::MidiBuffer midi;
        std::array<double, 4> sum {};
        double phase = 0.0;
        for (int block = 0; block < 120; ++block)
        {
            b.clear();
            for (int i = 0; i < 480; ++i, phase += juce::MathConstants<double>::twoPi * hz / kRate)
            {
                const float m = midLevel * (float) std::sin (phase), s = sideLevel * (float) std::cos (phase);
                b.setSample (0, i, m + s);
                b.setSample (1, i, m - s);
            }
            p.processBlock (b, midi);
            if (block >= 80)
                for (int i = 0; i < 480; ++i)
                {
                    const double l = b.getSample (0, i), r = b.getSample (1, i), m = 0.5 * (l + r), s = 0.5 * (l - r);
                    sum[0] += l * l; sum[1] += r * r; sum[2] += m * m; sum[3] += s * s;
                }
        }
        const auto db = [] (double power, double amp) { return (float) (10.0 * std::log10 (std::max (1.0e-14, power / (40.0 * 480.0)) / std::max (1.0e-14, 0.5 * amp * amp))); };
        const double lr = std::sqrt (midLevel * midLevel + sideLevel * sideLevel);
        return { db (sum[0], lr), db (sum[1], lr), db (sum[2], midLevel), db (sum[3], sideLevel) };
    }

    /** One band from 300 Hz to 3 kHz. */
    void oneBand (AdvancedMBProcessor& p, float threshold = 0.0f)
    {
        p.getBandManager().addBand (1000.0f);
        set (p, 0, BP::loFreq, 300.0f);
        set (p, 0, BP::hiFreq, 3000.0f);
        set (p, 0, BP::threshold, threshold);
        set (p, 0, BP::knee, 0.0f);
        set (p, 0, BP::ratio, 100.0f);
    }
}

class BandFeatureTests : public juce::UnitTest
{
public:
    BandFeatureTests() : juce::UnitTest ("Band features", "AdvancedMB") {}

    void runTest() override
    {
        beginTest ("Every edge has its own slope, in all three modes");
        for (int mode : { Constants::DynamicPhase, Constants::LinearPhase, Constants::MinimumPhase })
        {
            AdvancedMBProcessor p;
            oneBand (p);
            set (p, GP::processMode, (float) mode);
            set (p, 0, BP::range, 0.0f);
            set (p, 0, BP::outputGain, 12.0f);
            set (p, 0, BP::loSlope, Constants::Slope6);
            set (p, 0, BP::hiSlope, Constants::Slope48);
            const float below = measure (p, 150.0f, 0.1f, 0.0f).mid;
            const float above = measure (p, 6000.0f, 0.1f, 0.0f).mid;
            expect (below > 1.0f, "gentle low edge an octave out, mode " + juce::String (mode) + ": " + juce::String (below, 2));
            expect (std::abs (above) < 0.35f, "steep high edge an octave out, mode " + juce::String (mode) + ": " + juce::String (above, 2));

            p.getBandManager().setEdgeSlope (0, true, Constants::Slope48);
            p.getBandManager().setEdgeSlope (0, false, Constants::Slope6);
            expect (std::abs (measure (p, 150.0f, 0.1f, 0.0f).mid) < 0.35f);
            expect (measure (p, 6000.0f, 0.1f, 0.0f).mid > 1.0f);
        }

        beginTest ("The drawn curve is the one you hear (dynamic phase, every slope)");
        for (int slope = 0; slope < Constants::NumSlopes; ++slope)
        {
            AdvancedMBProcessor p;
            oneBand (p);
            set (p, 0, BP::range, 0.0f);
            set (p, 0, BP::outputGain, 9.0f);
            set (p, 0, BP::loSlope, (float) slope);
            set (p, 0, BP::hiSlope, (float) slope);
            for (float hz : { 150.0f, 300.0f, 450.0f, 1000.0f, 3000.0f, 4500.0f })
            {
                const float drawn = DynamicPhaseEQ::shelfDb (9.0f, std::log2 (hz / 300.0f), slope)
                                  - DynamicPhaseEQ::shelfDb (9.0f, std::log2 (hz / 3000.0f), slope);
                expectWithinAbsoluteError (measure (p, hz, 0.1f, 0.0f).mid, drawn, 0.2f, juce::String (hz) + " Hz, slope " + juce::String (slope));
            }
        }

        beginTest ("Mid only and side only");
        {
            AdvancedMBProcessor p;
            oneBand (p, -40.0f);
            set (p, 0, BP::msFocus, -100.0f);
            auto out = measure (p, 1000.0f, 0.2f, 0.2f);
            expect (out.mid < -15.0f, "mid compressed");
            expectWithinAbsoluteError (out.side, 0.0f, 0.2f, "side untouched");
            out = measure (p, 1000.0f, 0.0005f, 0.2f);
            expectWithinAbsoluteError (out.mid, 0.0f, 0.5f, "a loud side does not trigger a mid-only band");

            set (p, 0, BP::msFocus, 100.0f);
            out = measure (p, 1000.0f, 0.2f, 0.2f);
            expect (out.side < -15.0f, "side compressed");
            expectWithinAbsoluteError (out.mid, 0.0f, 0.2f, "mid untouched");

            // Half way: the other one still gets half the change
            set (p, 0, BP::msFocus, 50.0f);
            const auto half = measure (p, 1000.0f, 0.2f, 0.2f);
            expectWithinAbsoluteError (half.side, out.side, 0.5f);
            expectWithinAbsoluteError (half.mid, 0.5f * out.side, 0.7f);
        }

        beginTest ("Mid/side balance, in L/R and in M/S bands");
        for (int stereoMode : { 0, 1 })
        {
            AdvancedMBProcessor p;
            oneBand (p);
            set (p, 0, BP::stereoMode, (float) stereoMode);
            set (p, 0, BP::msBalance, -6.0f);
            auto out = measure (p, 1000.0f, 0.1f, 0.1f);
            expectWithinAbsoluteError (out.mid, 0.0f, 0.2f);
            expectWithinAbsoluteError (out.side, -6.0f, 0.3f);
            set (p, 0, BP::msBalance, Constants::kMaxMsBalance);
            out = measure (p, 1000.0f, 0.1f, 0.1f);
            expect (out.mid < -30.0f, "mid off at the end: " + juce::String (out.mid, 1));
            expectWithinAbsoluteError (out.side, 0.0f, 0.2f);
            expectWithinAbsoluteError (measure (p, 60.0f, 0.1f, 0.1f).mid, 0.0f, 0.8f, "only inside the band");
        }

        beginTest ("Solo lets only that band through, mute only the others");
        for (int mode : { Constants::DynamicPhase, Constants::LinearPhase, Constants::MinimumPhase })
        {
            AdvancedMBProcessor p;
            const float freqs[] = { 200.0f, 2000.0f };
            p.getBandManager().setAdjacentBands (3, freqs);
            for (int i = 0; i < 3; ++i)
                set (p, i, BP::range, 0.0f);
            set (p, GP::processMode, (float) mode);

            set (p, 1, BP::solo, 1.0f);
            expectWithinAbsoluteError (measure (p, 632.0f, 0.1f, 0.0f).mid, 0.0f, 0.5f);
            expect (measure (p, 40.0f, 0.1f, 0.0f).mid < -30.0f);
            expect (measure (p, 10000.0f, 0.1f, 0.0f).mid < -30.0f);

            set (p, 1, BP::solo, 0.0f);
            set (p, 1, BP::mute, 1.0f);
            expect (measure (p, 632.0f, 0.1f, 0.0f).mid < -15.0f);
            expectWithinAbsoluteError (measure (p, 40.0f, 0.1f, 0.0f).mid, 0.0f, 0.5f);
            expectWithinAbsoluteError (measure (p, 10000.0f, 0.1f, 0.0f).mid, 0.0f, 0.5f);
        }

        beginTest ("Adaptive timing releases faster after a short peak than after a long one");
        {
            const auto recovery = [] (bool adaptive, float burstSeconds)
            {
                EnvelopeFollower e;
                e.prepare (kRate);
                e.setAttackMs (5.0f);
                e.setReleaseMs (300.0f);
                e.setBandFrequency (1000.0f);
                e.setAdaptive (adaptive);
                for (int i = 0; i < (int) (burstSeconds * kRate); ++i)
                    e.processSample (-12.0f);
                float g = 0.0f;
                int n = 0;
                while ((g = e.processSample (0.0f)) < -3.0f && n < 480000)
                    ++n;
                return (float) n / (float) kRate;
            };
            expect (recovery (true, 0.03f) < 0.7f * recovery (true, 3.0f),
                    juce::String (recovery (true, 0.03f)) + " s against " + juce::String (recovery (true, 3.0f)) + " s");
            expectWithinAbsoluteError (recovery (false, 0.05f), recovery (false, 3.0f), 0.1f, "not when it is off");
        }
    }
};

class GlobalFeatureTests : public juce::UnitTest
{
public:
    GlobalFeatureTests() : juce::UnitTest ("Global features", "AdvancedMB") {}

    void runTest() override
    {
        beginTest ("Input level and pan, output pan");
        {
            AdvancedMBProcessor p;
            set (p, GP::inputGain, 6.0f);
            set (p, GP::outputPan, 50.0f);
            auto out = measure (p, 1000.0f, 0.1f, 0.0f);
            expectWithinAbsoluteError (out.left, 0.0f, 0.1f);
            expectWithinAbsoluteError (out.right, 6.0f, 0.1f);
            set (p, GP::outputPan, 0.0f);
            set (p, GP::inputPan, -100.0f);
            out = measure (p, 1000.0f, 0.1f, 0.0f);
            expectWithinAbsoluteError (out.left, 6.0f, 0.1f);
            expect (out.right < -60.0f);
        }

        beginTest ("The input level drives the bands");
        {
            AdvancedMBProcessor p;
            oneBand (p, -20.0f);
            set (p, GP::inputGain, 20.0f);
            expect (measure (p, 1000.0f, 0.1f, 0.0f).mid < 5.0f);
        }

        beginTest ("The lookahead switch removes the delay and keeps the bands' settings");
        {
            AdvancedMBProcessor p;
            oneBand (p);
            set (p, 0, BP::lookahead, 10.0f);
            p.prepareToPlay (kRate, 480);
            expectEquals (p.getLatencySamples(), 480);
            set (p, GP::lookaheadOn, 0.0f);
            p.prepareToPlay (kRate, 480);
            expectEquals (p.getLatencySamples(), 0);
            expectEquals (get (p, 0, BP::lookahead), 10.0f);
        }

        beginTest ("The bypass parameter passes the input on, in time");
        {
            AdvancedMBProcessor p;
            expect (p.getBypassParameter() == p.getAPVTS().getParameter (GP::bypass));
            oneBand (p, -60.0f);
            set (p, GP::bypass, 1.0f);
            const auto out = measure (p, 1000.0f, 0.2f, 0.0f);
            expectWithinAbsoluteError (out.mid, 0.0f, 0.001f);
        }

        beginTest ("Spectrum resolutions show the same level");
        for (int order = FFTProcessor::kMinOrder; order <= FFTProcessor::kMaxOrder; ++order)
        {
            FFTProcessor fft;
            fft.prepare (kRate, 512);
            fft.setOrder (order);
            juce::AudioBuffer<float> b (1, 32768);
            for (int i = 0; i < b.getNumSamples(); ++i)
                b.setSample (0, i, 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 3000.0 * i / kRate));
            fft.pushSamples (b, b.getNumSamples());
            expect (fft.getMagnitudeBuffer().swapRead());
            const float* frame = fft.getMagnitudeBuffer().getReadPointer();
            expectEquals (FFTProcessor::getFFTSize (frame), 1 << order);
            expectWithinAbsoluteError (*std::max_element (frame, frame + (1 << (order - 1))), -6.02f, 1.0f);
        }
    }
};

class LayoutTests : public juce::UnitTest
{
public:
    LayoutTests() : juce::UnitTest ("Band layout", "AdvancedMB") {}

    static float width (const Band& b) { return std::log2 (b.rightFreqHz / b.leftFreqHz); }
    static bool shared (const std::vector<Band>& b, size_t left) { return BandManager::sharesEdge (b[left], b[left + 1]); }

    void runTest() override
    {
        beginTest ("The layout follows the parameters, whatever they are set to");
        {
            AdvancedMBProcessor p;
            auto& bm = p.getBandManager();
            set (p, 3, BP::used, 1.0f);
            set (p, 3, BP::loFreq, 4000.0f);
            set (p, 3, BP::hiFreq, 1000.0f);        // the wrong way round
            set (p, 1, BP::used, 1.0f);
            set (p, 1, BP::loFreq, 100.0f);
            set (p, 1, BP::hiFreq, 2000.0f);        // overlaps the other one
            const auto bands = bm.getActiveBands();
            expectEquals ((int) bands.size(), 2);
            expectEquals (bands[0].slotIndex, 1);
            expectEquals (bands[1].slotIndex, 3);
            expectWithinAbsoluteError (bands[1].leftFreqHz, 2000.0f, 1.0f, "the lower band keeps its edge");
            expectWithinAbsoluteError (bands[1].rightFreqHz, 4000.0f, 1.0f);

            juce::Random rng (5);
            for (int k = 0; k < 3000; ++k)
            {
                for (int i = 0; i < Constants::kMaxBands; ++i)
                {
                    set (p, i, BP::used, rng.nextBool() ? 1.0f : 0.0f);
                    set (p, i, BP::loFreq, 20.0f * std::pow (1000.0f, rng.nextFloat()));
                    set (p, i, BP::hiFreq, 20.0f * std::pow (1000.0f, rng.nextFloat()));
                }
                float last = Constants::kMinFrequency;
                for (const auto& region : bm.getRegions())
                {
                    if (std::abs (region.leftFreqHz - last) > 0.11f || region.rightFreqHz <= region.leftFreqHz)
                        expect (false, "regions must cover the spectrum without holes");
                    last = region.rightFreqHz;
                }
                if (last < Constants::kMaxFrequency - 0.2f)
                    expect (false, "regions must reach the top");
            }
        }

        beginTest ("Adding, moving and removing bands can be undone, one step each");
        {
            AdvancedMBProcessor p;
            auto& bm = p.getBandManager();
            auto& undo = p.getUndoManager();
            expect (! undo.canUndo());
            bm.addBand (200.0f);
            bm.addBand (4000.0f);
            const auto before = bm.getActiveBands();

            auto& steps = p.getParameterUndo();
            steps.beginStep();
            for (int i = 1; i <= 20; ++i)
                bm.moveBands (before, 1 << before[0].slotIndex, 0.05f * (float) i);
            steps.endStep();
            const float moved = bm.getActiveBands()[0].leftFreqHz;
            expectWithinAbsoluteError (std::log2 (moved / before[0].leftFreqHz), 1.0f, 0.01f);

            bm.removeBand (1);
            expectEquals (bm.getNumActiveBands(), 1);
            undo.undo();
            expectEquals (bm.getNumActiveBands(), 2);
            undo.undo();
            expectWithinAbsoluteError (bm.getActiveBands()[0].leftFreqHz, before[0].leftFreqHz, 0.1f);
            undo.undo();
            undo.undo();
            expectEquals (bm.getNumActiveBands(), 0);
            expect (! undo.canUndo());
            for (int i = 0; i < 3; ++i)
                undo.redo();
            expectWithinAbsoluteError (bm.getActiveBands()[0].leftFreqHz, moved, 0.1f);
        }

        beginTest ("Host automation is not part of the undo history");
        {
            AdvancedMBProcessor p;
            p.getBandManager().addBand (200.0f);
            p.getUndoManager().clearUndoHistory();
            set (p, 0, BP::threshold, -33.0f);
            expect (! p.getUndoManager().canUndo());
        }

        beginTest ("Moving a band takes snapped neighbours along and pushes the others");
        {
            AdvancedMBProcessor p;
            auto& bm = p.getBandManager();
            const float freqs[] = { 200.0f, 2000.0f };
            bm.setAdjacentBands (3, freqs);
            auto start = bm.getActiveBands();
            bm.moveBands (start, 1 << 1, 0.5f);
            auto now = bm.getActiveBands();
            expect (shared (now, 0) && shared (now, 1), "still snapped");
            expectWithinAbsoluteError (now[1].leftFreqHz, 200.0f * std::sqrt (2.0f), 0.5f);
            expectWithinAbsoluteError (width (now[1]), width (start[1]), 0.001f);
            expectEquals (now[0].leftFreqHz, 20.0f);
            expectEquals (now[2].rightFreqHz, 20000.0f);
            bm.moveBands (start, 1 << 1, 9.0f);
            now = bm.getActiveBands();
            expectWithinAbsoluteError (width (now[2]), Constants::kMinBandWidthOctaves, 0.01f, "stops when there is no room left");

            // Free bands
            bm.setAdjacentBands (0, freqs);
            bm.addBand (100.0f);
            bm.addBand (1000.0f);
            start = bm.getActiveBands();
            const float startWidth = width (start[1]);
            bm.moveBands (start, 1 << start[0].slotIndex, 2.5f);
            now = bm.getActiveBands();
            expect (now[1].leftFreqHz > start[1].leftFreqHz * 1.5f, "pushed");
            expectWithinAbsoluteError (width (now[1]), startWidth, 0.01f);
            expect (shared (now, 0));
            bm.moveBands (start, 1 << start[0].slotIndex, 0.0f);
            expectWithinAbsoluteError (bm.getActiveBands()[1].leftFreqHz, start[1].leftFreqHz, 0.1f, "and comes back with the drag");

            // Snap when close
            const float gap = std::log2 (start[1].leftFreqHz / start[0].rightFreqHz);
            bm.moveBands (start, 1 << start[0].slotIndex, gap - 0.03f);
            expect (shared (bm.getActiveBands(), 0), "snapped");
            bm.moveBands (start, 1 << start[0].slotIndex, gap - 0.03f, false);
            expect (! shared (bm.getActiveBands(), 0), "not with snapping off");
        }

        beginTest ("Edges: shared ones move together, others stop at the neighbour");
        {
            AdvancedMBProcessor p;
            auto& bm = p.getBandManager();
            const float freqs[] = { 500.0f };
            bm.setAdjacentBands (2, freqs);
            bm.setBandEdge (1, true, 800.0f);
            expect (shared (bm.getActiveBands(), 0));
            expectWithinAbsoluteError (bm.getActiveBands()[0].rightFreqHz, 800.0f, 0.1f);
            bm.setEdgeSlope (0, false, Constants::Slope12);
            expectEquals (bm.getActiveBands()[1].leftSlope, (int) Constants::Slope12);

            bm.unsnapEdge (0);
            expect (! shared (bm.getActiveBands(), 0));
            const float left = bm.getActiveBands()[0].rightFreqHz;
            bm.setBandEdge (1, true, 100.0f);
            expect (shared (bm.getActiveBands(), 0), "snaps where it meets the neighbour");
            expectWithinAbsoluteError (bm.getActiveBands()[0].rightFreqHz, left, 0.1f);

            const int added = bm.splitEdge (0);
            expect (added >= 0);
            const auto bands = bm.getActiveBands();
            expectEquals ((int) bands.size(), 3);
            expectEquals (bands[1].slotIndex, added);
            expect (shared (bands, 0) && shared (bands, 1));
        }
    }
};

class SessionTests : public juce::UnitTest
{
public:
    SessionTests() : juce::UnitTest ("Sessions and presets of all versions", "AdvancedMB") {}

    static juce::ValueTree stateOf (AdvancedMBProcessor& p)
    {
        juce::MemoryBlock block;
        p.getStateInformation (block);
        return juce::ValueTree::fromXml (*juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize()));
    }

    static void load (AdvancedMBProcessor& p, const juce::ValueTree& state)
    {
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary (*state.createXml(), block);
        p.setStateInformation (block.getData(), (int) block.getSize());
    }

    void runTest() override
    {
        beginTest ("Sessions from before the edges were parameters keep their bands and slope");
        {
            juce::ValueTree old ("AdvancedMBState");
            old.setProperty (StateMigration::kVersionProperty, 3, nullptr);
            const auto param = [&old] (const juce::String& id, float value)
            {
                juce::ValueTree child ("PARAM");
                child.setProperty ("id", id, nullptr);
                child.setProperty ("value", value, nullptr);
                old.appendChild (child, nullptr);
            };
            param ("band4_threshold", -31.0f);
            param ("xover0_slope", 5.0f);
            juce::ValueTree mapping ("BandSlotMapping");
            for (const auto& [slot, lo, hi] : { std::tuple { 4, 100.0f, 900.0f }, { 0, 900.0f, 20000.0f } })
            {
                juce::ValueTree band ("Band");
                band.setProperty ("slot", slot, nullptr);
                band.setProperty ("leftFreq", lo, nullptr);
                band.setProperty ("rightFreq", hi, nullptr);
                mapping.appendChild (band, nullptr);
            }
            old.appendChild (mapping, nullptr);

            AdvancedMBProcessor p;
            p.getBandManager().addBand (50.0f);
            load (p, old);
            const auto bands = p.getBandManager().getActiveBands();
            expectEquals ((int) bands.size(), 2);
            expectEquals (bands[0].slotIndex, 4);
            expectWithinAbsoluteError (bands[0].leftFreqHz, 100.0f, 0.01f);
            expectWithinAbsoluteError (bands[0].rightFreqHz, 900.0f, 0.01f);
            expectEquals (bands[0].leftSlope, (int) Constants::Slope48);
            expectEquals (bands[1].rightFreqHz, 20000.0f);
            expectEquals (get (p, 4, BP::threshold), -31.0f);
            expectEquals (get (p, 4, BP::adaptive), 0.0f, "old bands keep their timing");
            expectEquals (get (p, GP::lookaheadOn), 1.0f);
        }

        beginTest ("Both A/B slots and the view are saved with the session");
        {
            AdvancedMBProcessor a;
            a.getBandManager().addBand (100.0f);
            a.swapAB();
            a.getBandManager().addBand (2000.0f);
            a.getViewSettings().width = 1234;
            a.getViewSettings().resolution = 13;
            const auto state = stateOf (a);

            AdvancedMBProcessor b;
            load (b, state);
            expect (! b.isSlotAActive());
            expectEquals (b.getViewSettings().width.load(), 1234);
            expectEquals (b.getViewSettings().resolution.load(), 13);
            expectEquals (b.getBandManager().getNumActiveBands(), 2);
            b.swapAB();
            expectEquals (b.getBandManager().getNumActiveBands(), 1);
            b.copyToOtherSlot();
            b.swapAB();
            expectEquals (b.getBandManager().getNumActiveBands(), 1);
        }

        beginTest ("Presets leave the settings of the session alone, and are one undo step");
        {
            AdvancedMBProcessor p;
            auto& pm = p.getPresetManager();
            p.getBandManager().addBand (100.0f);
            set (p, GP::oversample, 2.0f);
            set (p, GP::analyzerMode, 1.0f);
            set (p, GP::inputGain, 5.0f);
            set (p, 0, BP::solo, 1.0f);
            p.getUndoManager().clearUndoHistory();

            pm.loadPreset (pm.getPresetList()[0]);
            expectEquals (get (p, GP::oversample), 2.0f);
            expectEquals (get (p, GP::analyzerMode), 1.0f);
            expectWithinAbsoluteError (get (p, GP::inputGain), 0.0f, 0.001f);
            expectEquals (get (p, 0, BP::solo), 0.0f);
            const int count = p.getBandManager().getNumActiveBands();
            expect (count > 1);
            p.getUndoManager().undo();
            expectEquals (p.getBandManager().getNumActiveBands(), 1);
            expect (! p.getUndoManager().canUndo());
            p.getUndoManager().redo();
            expectEquals (p.getBandManager().getNumActiveBands(), count);
        }

        beginTest ("Copying a band copies its settings, not its place");
        {
            AdvancedMBProcessor p;
            const int a = p.getBandManager().addBand (100.0f), b = p.getBandManager().addBand (3000.0f);
            set (p, a, BP::threshold, -44.0f);
            set (p, a, BP::msFocus, 100.0f);
            const float lo = get (p, b, BP::loFreq);
            p.getPresetManager().copyBand (a, b);
            expectEquals (get (p, b, BP::threshold), -44.0f);
            expectEquals (get (p, b, BP::msFocus), 100.0f);
            expectEquals (get (p, b, BP::loFreq), lo);
        }
    }
};

static BandFeatureTests bandFeatureTests;
static GlobalFeatureTests globalFeatureTests;
static LayoutTests layoutTests;
static SessionTests sessionTests;
