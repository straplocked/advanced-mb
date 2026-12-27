/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <pfs_test/Presets.h>
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <iostream>

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const pfs::test::TemporaryPresetFolder presets;

    juce::UnitTestRunner runner;
    runner.setAssertOnFailure (false);

    // Optional argument: only run tests whose name contains it.
    juce::Array<juce::UnitTest*> selected;
    for (auto* t : juce::UnitTest::getTestsInCategory ("AdvancedMB"))
        if (argc < 2 || t->getName().containsIgnoreCase (argv[1]))
            selected.add (t);
    runner.runTests (selected);

    int failures = 0;
    for (int i = 0; i < runner.getNumResults(); ++i)
        failures += runner.getResult (i)->failures;

    std::cout << (failures == 0 ? "ALL TESTS PASSED" : "TESTS FAILED") << " (" << failures << " failures)\n";
    return failures == 0 ? 0 : 1;
}
