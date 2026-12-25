/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "TestHelpers.h"
#include "PluginProcessor.h"
#include <thread>

using namespace TestHelpers;

class ProcessorTests : public juce::UnitTest
{
public:
    ProcessorTests() : juce::UnitTest ("Processor lifecycle and state", "AdvancedMB") {}

    static void fillNoise (juce::AudioBuffer<float>& b, juce::Random& rng)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                b.setSample (ch, i, rng.nextFloat() * 2.0f - 1.0f);
    }

    static void setParam (AdvancedMBProcessor& p, const juce::String& id, float plainValue)
    {
        auto* param = p.getAPVTS().getParameter (id);
        jassert (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (plainValue));
    }

    void runTest() override
    {
        beginTest ("Sample-rate / block-size changes, mono and stereo layouts, oversized blocks stay finite");
        {
            AdvancedMBProcessor proc;
            proc.getBandManager().addBand (150.0f);
            proc.getBandManager().addBand (3000.0f);
            setParam (proc, "band0_threshold", -40.0f);
            setParam (proc, "band0_ratio", 8.0f);

            juce::Random rng (7);
            juce::MidiBuffer midi;

            for (int mode : { 0, 1 })
            for (int channels : { 2, 1 })
            {
                juce::AudioProcessor::BusesLayout layout;
                const auto set = channels == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo();
                layout.inputBuses.add (set);
                layout.outputBuses.add (set);
                layout.inputBuses.add (juce::AudioChannelSet::disabled());
                expect (proc.setBusesLayout (layout), "layout should be supported");
                setParam (proc, "process_mode", (float) mode);

                for (double rate : { 44100.0, 96000.0, 22050.0, 192000.0 })
                {
                    for (int block : { 1, 32, 512, 1024 })
                    {
                        proc.prepareToPlay (rate, block);
                        // Deliberately also send larger and empty blocks than announced.
                        for (int n : { block, block * 3 + 1, 0, 7 })
                        {
                            juce::AudioBuffer<float> buf (proc.getTotalNumInputChannels() + 2, n);
                            fillNoise (buf, rng);
                            proc.processBlock (buf, midi);
                            expect (allFinite (buf), "non-finite output at " + juce::String (rate) + " Hz, block " + juce::String (n));
                        }
                        expectEquals (proc.getLatencySamples(), proc.getMultibandEngine().getLatencySamples());
                        if (mode == 0)
                            expectEquals (proc.getLatencySamples(), 0);
                        proc.releaseResources();
                    }
                }
            }
        }

        beginTest ("Denormal / silent input and extreme parameters stay finite");
        {
            AdvancedMBProcessor proc;
            proc.getBandManager().addBand (1000.0f);
            setParam (proc, "band0_attack", Constants::kMinAttackMs);
            setParam (proc, "band0_release", Constants::kMinReleaseMs);
            setParam (proc, "band0_ratio", 100.0f);
            setParam (proc, "band0_threshold", -90.0f);
            setParam (proc, "band0_range", -30.0f);
            proc.prepareToPlay (48000.0, 256);
            juce::MidiBuffer midi;
            juce::AudioBuffer<float> buf (4, 256);
            for (int k = 0; k < 200; ++k)
            {
                for (int ch = 0; ch < 4; ++ch)
                    for (int i = 0; i < 256; ++i)
                        buf.setSample (ch, i, k < 100 ? 1.0e-30f : (k % 2 ? 1.0f : -1.0f));
                proc.processBlock (buf, midi);
                expect (allFinite (buf));
            }
        }

        beginTest ("Host bypass is delay-compensated when lookahead adds latency");
        {
            AdvancedMBProcessor proc;
            proc.getBandManager().addBand (1000.0f);
            setParam (proc, "band0_lookahead", 5.0f);
            proc.prepareToPlay (48000.0, 512);
            juce::MidiBuffer midi;
            juce::AudioBuffer<float> buf (4, 512);
            buf.clear();
            proc.processBlock (buf, midi); // picks up the lookahead -> latency
            const int latency = proc.getLatencySamples();
            expectEquals (latency, 240);

            std::vector<float> out;
            for (int k = 0; k < 2; ++k)
            {
                buf.clear();
                if (k == 0) { buf.setSample (0, 0, 1.0f); buf.setSample (1, 0, 1.0f); }
                proc.processBlockBypassed (buf, midi);
                out.insert (out.end(), buf.getReadPointer (0), buf.getReadPointer (0) + 512);
            }
            expectEquals (argMaxAbs (out), latency, "bypassed impulse must come out after the reported latency");
        }

        beginTest ("State round-trip restores bands and every parameter");
        {
            AdvancedMBProcessor a;
            a.getBandManager().addBand (120.0f);
            a.getBandManager().addBand (2500.0f);
            a.getBandManager().addBand (9000.0f);

            juce::Random rng (99);
            for (auto* param : a.getParameters())
            {
                // Snap to a legal value so discrete parameters compare exactly.
                auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param);
                float v = rng.nextFloat();
                if (ranged != nullptr)
                    v = ranged->convertTo0to1 (ranged->convertFrom0to1 (v));
                param->setValueNotifyingHost (v);
            }

            juce::MemoryBlock state;
            a.getStateInformation (state);

            AdvancedMBProcessor b;
            b.setStateInformation (state.getData(), (int) state.getSize());

            const auto& pa = a.getParameters();
            const auto& pb = b.getParameters();
            expectEquals (pa.size(), pb.size());
            for (int i = 0; i < pa.size(); ++i)
                expectWithinAbsoluteError (pb[i]->getValue(), pa[i]->getValue(), 1.0e-5f,
                                           "parameter " + juce::String (i) + " (" + pa[i]->getName (64) + ")");

            const auto& ba = a.getBandManager().getActiveBands();
            const auto& bb = b.getBandManager().getActiveBands();
            expectEquals ((int) bb.size(), (int) ba.size());
            for (size_t i = 0; i < std::min (ba.size(), bb.size()); ++i)
            {
                expectEquals (bb[i].slotIndex, ba[i].slotIndex);
                expectWithinAbsoluteError (bb[i].leftFreqHz, ba[i].leftFreqHz, 0.01f);
                expectWithinAbsoluteError (bb[i].rightFreqHz, ba[i].rightFreqHz, 0.01f);
            }
            expectEquals (b.getBandManager().getNumRegionsAtomic(), a.getBandManager().getNumRegionsAtomic());

            // Restoring the same state twice must be idempotent.
            juce::MemoryBlock again;
            b.getStateInformation (again);
            expect (again == state, "second save differs from first");
        }
    }
};

class PresetAndABTests : public juce::UnitTest
{
public:
    PresetAndABTests() : juce::UnitTest ("Presets and A/B", "AdvancedMB") {}

    static float plain (AdvancedMBProcessor& p, const juce::String& id)
    {
        return p.getAPVTS().getRawParameterValue (id)->load();
    }

    void runTest() override
    {
        beginTest ("Factory presets create their band layout");
        {
            AdvancedMBProcessor proc;
            auto& pm = proc.getPresetManager();
            for (auto& name : pm.getPresetList())
            {
                pm.loadPreset (name);
                const int expected = juce::roundToInt (plain (proc, ParameterIDs::Global::numBands));
                const auto& bands = proc.getBandManager().getActiveBands();
                if (pm.getCurrentPresetName() != name)
                    continue; // user presets of the machine running the test
                expectEquals ((int) bands.size(), expected, "preset '" + name + "' band count");
                for (size_t i = 1; i < bands.size(); ++i)
                    expect (bands[i].leftFreqHz >= bands[i - 1].rightFreqHz - 0.01f, "bands must be ordered");
            }
        }

        beginTest ("Factory presets do not inherit stale values from the previous state");
        {
            AdvancedMBProcessor proc;
            auto& pm = proc.getPresetManager();
            for (auto* id : { "band0_audition", "band0_sc_external", "band1_audition" })
                if (auto* prm = proc.getAPVTS().getParameter (id))
                    prm->setValueNotifyingHost (1.0f);
            if (auto* prm = proc.getAPVTS().getParameter ("band0_lookahead"))
                prm->setValueNotifyingHost (1.0f);
            pm.loadPreset (pm.getPresetList()[0]);
            for (auto* id : { "band0_audition", "band0_sc_external", "band1_audition", "band0_lookahead" })
                if (auto* prm = proc.getAPVTS().getParameter (id))
                    expectEquals (prm->getValue(), prm->getDefaultValue(), juce::String (id) + " reset by factory preset");
        }

        beginTest ("User preset files restore bands as well as parameters");
        {
            auto file = juce::File::createTempFile (".xml");
            AdvancedMBProcessor a;
            a.getBandManager().addBand (300.0f);
            a.getBandManager().addBand (5000.0f);
            a.getAPVTS().getParameter ("band0_threshold")->setValueNotifyingHost (0.25f);
            a.getPresetManager().saveStateToFile (file);

            AdvancedMBProcessor b;
            expect (b.getPresetManager().loadStateFromFile (file));
            expectEquals ((int) b.getBandManager().getActiveBands().size(), 2);
            expectEquals (b.getBandManager().getNumRegionsAtomic(), a.getBandManager().getNumRegionsAtomic());
            expectWithinAbsoluteError (b.getAPVTS().getParameter ("band0_threshold")->getValue(), 0.25f, 1.0e-4f);
            file.deleteFile();
        }

        beginTest ("A/B switches between two independent states");
        {
            AdvancedMBProcessor p;
            auto* thr = p.getAPVTS().getParameter ("band0_threshold");
            p.getBandManager().addBand (1000.0f);
            thr->setValueNotifyingHost (0.2f);          // edit A
            p.swapAB();                                  // -> B (seeded from A)
            expect (! p.isSlotAActive());
            expectWithinAbsoluteError (thr->getValue(), 0.2f, 1.0e-4f);
            thr->setValueNotifyingHost (0.8f);          // edit B
            p.getBandManager().addBand (6000.0f);
            p.swapAB();                                  // -> A
            expectWithinAbsoluteError (thr->getValue(), 0.2f, 1.0e-4f, "A restored");
            expectEquals ((int) p.getBandManager().getActiveBands().size(), 1, "A has one band");
            p.swapAB();                                  // -> B
            expectWithinAbsoluteError (thr->getValue(), 0.8f, 1.0e-4f, "B restored");
            expectEquals ((int) p.getBandManager().getActiveBands().size(), 2, "B has two bands");
        }
    }
};

class RegionSnapshotTests : public juce::UnitTest
{
public:
    RegionSnapshotTests() : juce::UnitTest ("Region snapshot consistency", "AdvancedMB") {}

    void runTest() override
    {
        beginTest ("Audio-thread snapshots are never torn while the UI edits bands");
        {
            AdvancedMBProcessor proc;
            auto& bm = proc.getBandManager();
            std::atomic<bool> stop { false };
            std::atomic<int> torn { 0 }, valid { 0 };

            std::thread reader ([&]
            {
                int n = 0;
                std::array<int, Constants::kMaxRegions> map {};
                std::array<float, Constants::kMaxRegionCrossovers> f {};
                std::array<int, Constants::kMaxRegionCrossovers> slopes {};
                while (! stop.load())
                {
                    if (! bm.readRegionSnapshot (n, map, f, slopes))
                        continue;
                    ++valid;
                    bool ok = n >= 0 && n <= Constants::kMaxRegions;
                    for (int i = 0; ok && i + 1 < n - 1; ++i)
                        ok = f[(size_t) i] < f[(size_t) i + 1];
                    for (int i = 0; ok && i < n; ++i)
                        for (int j = i + 1; j < n; ++j)
                            if (map[(size_t) i] >= 0 && map[(size_t) i] == map[(size_t) j])
                                ok = false;
                    for (int i = n; ok && i < Constants::kMaxRegions; ++i)
                        ok = map[(size_t) i] == -1;
                    if (! ok)
                        ++torn;
                }
            });

            juce::Random rng (3);
            for (int k = 0; k < 4000; ++k)
            {
                if (bm.getActiveBands().size() < 4 && rng.nextBool())
                    bm.addBand (20.0f * std::pow (1000.0f, rng.nextFloat()));
                else if (! bm.getActiveBands().empty())
                    bm.removeBand (rng.nextInt ((int) bm.getActiveBands().size()));
            }
            stop = true;
            reader.join();
            expect (valid.load() > 0);
            expectEquals (torn.load(), 0, "inconsistent region layouts observed");
        }
    }
};

class MidiLearnTests : public juce::UnitTest
{
public:
    MidiLearnTests() : juce::UnitTest ("MIDI learn", "AdvancedMB") {}

    static void sendCC (AdvancedMBProcessor& p, int cc, int value)
    {
        juce::AudioBuffer<float> b (2, 256);
        b.clear();
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::controllerEvent (1, cc, value), 10);
        p.processBlock (b, midi);
    }

    static float value (AdvancedMBProcessor& p, const juce::String& id) { return p.getAPVTS().getParameter (id)->getValue(); }

    void runTest() override
    {
        const auto threshold = ParameterIDs::bandParam (0, ParameterIDs::Band::threshold);
        const auto mix = ParameterIDs::Global::mix;

        beginTest ("A learned controller moves its control, and only that one");
        AdvancedMBProcessor p;
        expect (p.acceptsMidi());
        p.getBandManager().addBand (1000.0f);
        p.prepareToPlay (48000.0, 256);
        const float mixBefore = value (p, mix);
        sendCC (p, 20, 0);
        expectEquals (value (p, mix), mixBefore, "not mapped yet");

        auto& learn = p.getMIDILearnManager();
        learn.startLearning (threshold);
        sendCC (p, 20, 127);
        expect (! learn.isLearning(), "learning ends with the first controller");
        expectWithinAbsoluteError (value (p, threshold), 1.0f, 0.01f);
        sendCC (p, 20, 0);
        expectWithinAbsoluteError (value (p, threshold), 0.0f, 0.01f);
        expectEquals (value (p, mix), mixBefore);

        beginTest ("Mappings are saved with the session");
        juce::MemoryBlock state;
        p.getStateInformation (state);
        AdvancedMBProcessor q;
        q.setStateInformation (state.getData(), (int) state.getSize());
        q.prepareToPlay (48000.0, 256);
        expectEquals (q.getMIDILearnManager().getParamForCC (20), threshold);
        sendCC (q, 20, 127);
        expectWithinAbsoluteError (value (q, threshold), 1.0f, 0.01f);

        beginTest ("A/B switching keeps the mappings");
        p.swapAB();
        p.getMIDILearnManager().assignCC (21, mix);
        p.swapAB();
        expectEquals (p.getMIDILearnManager().getParamForCC (20), threshold);
        expectEquals (p.getMIDILearnManager().getParamForCC (21), mix);
        p.getMIDILearnManager().clearAll();
        p.swapAB();
        expect (p.getMIDILearnManager().getAllMappings().empty());
    }
};

class ClashBandTests : public juce::UnitTest
{
public:
    ClashBandTests() : juce::UnitTest ("Bands for track clashes", "AdvancedMB") {}

    /** Gain in dB of a 1 kHz tone, with an optional tone on the sidechain. */
    static float gainAt1k (AdvancedMBProcessor& p, float sidechainLevel)
    {
        juce::AudioBuffer<float> buffer (p.getTotalNumInputChannels(), 480);
        juce::MidiBuffer midi;
        double phase = 0.0;
        float out = 0.0f;
        for (int block = 0; block < 100; ++block)
        {
            for (int i = 0; i < 480; ++i, phase += juce::MathConstants<double>::twoPi * 1000.0 / 48000.0)
                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                    buffer.setSample (ch, i, (ch < 2 ? 0.1f : sidechainLevel) * (float) std::sin (phase));
            p.processBlock (buffer, midi);
            out = buffer.getRMSLevel (0, 0, 480);
        }
        return juce::Decibels::gainToDecibels (out / (0.1f / std::sqrt (2.0f)));
    }

    void runTest() override
    {
        const pfs::link::CutRequest cut { 1000.0f, -4.0f, 0.7f };

        beginTest ("A cut turns its range down by the amount shown");
        {
            AdvancedMBProcessor p;
            p.prepareToPlay (48000.0, 480);
            const int slot = p.addCut (cut);
            expect (slot >= 0);
            const auto band = p.getBandManager().getActiveBands().front();
            expectWithinAbsoluteError (std::log2 (band.rightFreqHz / band.leftFreqHz), 2.0f, 0.1f);
            expectWithinAbsoluteError (gainAt1k (p, 0.0f), -4.0f, 0.7f);
            expectEquals (p.addCut (cut), -1, "a band is already there");
            expectEquals (p.getBandManager().getNumActiveBands(), 1);
        }

        beginTest ("A ducking band works only while the sidechain plays");
        {
            AdvancedMBProcessor p;
            p.enableAllBuses();
            p.prepareToPlay (48000.0, 480);
            expect (p.addDuck (cut, -20.0f) >= 0);
            expectWithinAbsoluteError (gainAt1k (p, 0.0f), 0.0f, 0.5f);
            expectWithinAbsoluteError (gainAt1k (p, 0.15f), -4.0f, 0.7f);
        }

        beginTest ("A/B switching keeps the track's name and priority");
        AdvancedMBProcessor p;
        p.getTrackLink().setCustomName ("Keys");
        p.swapAB();
        p.getTrackLink().setCustomName ("Piano");
        p.swapAB();
        expect (p.getTrackLink().toValueTree()["name"].toString() == "Piano");
    }
};

static ClashBandTests clashBandTests;
static ProcessorTests processorTests;
static MidiLearnTests midiLearnTests;
static RegionSnapshotTests regionSnapshotTests;
static PresetAndABTests presetAndABTests;
