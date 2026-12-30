/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Runs the shared conformance tests (pfs-core/test) on this plugin.
 */

#define PFS_TEST_IMPLEMENTATION 1
#include <pfs_test/pfs_test.h>
#include <pfs_test/Presets.h>
#include <pfs_test/TrackLink.h>
#include <pfs_test/Window.h>
#include <pfs_test/AllPlugins.h>
#include "PluginProcessor.h"

namespace
{
    using juce::AudioProcessor;
    using pfs::test::setParam;

    void addBand (AudioProcessor& p, float freq)
    {
        static_cast<AdvancedMBProcessor&> (p).getBandManager().addBand (freq);
    }

    /** Three working bands in one of the processing modes. */
    pfs::test::Setup bands (const char* name, int mode, int oversampling = 0)
    {
        return { name, [=] (AudioProcessor& p)
        {
            for (float freq : { 150.0f, 1000.0f, 5000.0f })
                addBand (p, freq);
            for (int i = 0; i < 3; ++i)
            {
                setParam (p, ParameterIDs::bandParam (i, ParameterIDs::Band::threshold), -40.0f);
                setParam (p, ParameterIDs::bandParam (i, ParameterIDs::Band::ratio), 4.0f);
            }
            setParam (p, ParameterIDs::Global::processMode, (float) mode);
            setParam (p, ParameterIDs::Global::oversample, (float) oversampling);
        } };
    }

    /** One band that never reaches its threshold, so the audio passes untouched. */
    pfs::test::Setup idle (const char* name, int mode, int oversampling, float lookaheadMs)
    {
        return { name, [=] (AudioProcessor& p)
        {
            addBand (p, 1000.0f);
            setParam (p, ParameterIDs::bandParam (0, ParameterIDs::Band::threshold), 0.0f);
            setParam (p, ParameterIDs::bandParam (0, ParameterIDs::Band::knee), 0.0f);
            setParam (p, ParameterIDs::bandParam (0, ParameterIDs::Band::lookahead), lookaheadMs);
            setParam (p, ParameterIDs::Global::processMode, (float) mode);
            setParam (p, ParameterIDs::Global::oversample, (float) oversampling);
        } };
    }

    pfs::test::Config makeConfig()
    {
        pfs::test::Config c;
        c.category = "AdvancedMB";
        c.create = [] { return std::make_unique<AdvancedMBProcessor>(); };

        // Minimum Phase is left out: its crossovers turn the phase by design.
        c.neutral = { idle ("dynamic phase", Constants::DynamicPhase, 0, 0.0f),
                      idle ("linear phase", Constants::LinearPhase, 0, 0.0f),
                      idle ("lookahead 5 ms", Constants::DynamicPhase, 0, 5.0f),
                      idle ("oversampling 4x", Constants::DynamicPhase, 2, 0.0f) };
        c.busy = { bands ("dynamic phase", Constants::DynamicPhase),
                   bands ("linear phase", Constants::LinearPhase),
                   bands ("minimum phase, 2x", Constants::MinimumPhase, 1) };

        // All six bands run the same code: sweep the first one, the first
        // crossover and the global controls.
        c.sweepBase = bands ("", Constants::DynamicPhase).apply;
        c.sweepParam = [] (const juce::String& id)
        {
            return id.startsWith ("band0_") || id.startsWith ("xover0_")
                   || ! (id.startsWith ("band") || id.startsWith ("xover"));
        };
        pfs::test::addFactoryPresets<AdvancedMBProcessor> (c);
        return c;
    }
}

static pfs::test::ConformanceTests conformanceTests (makeConfig());
static pfs::test::TrackLinkTests<AdvancedMBProcessor> trackLinkTests ("AdvancedMB");
static pfs::test::PresetTests<AdvancedMBProcessor> presetTests ("AdvancedMB", "mix");
static pfs::test::WindowTests<AdvancedMBProcessor> windowTests ( "AdvancedMB" );
static pfs::test::AllPluginsTests<AdvancedMBProcessor> allPluginsTests ("AdvancedMB");
