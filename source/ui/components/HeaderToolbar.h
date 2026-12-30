/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../LookAndFeel/ColourPalette.h"
#include <pfs_core/pfs_core.h>
#include "../../presets/PresetManager.h"

class AdvancedMBProcessor;

class HeaderToolbar : public juce::Component
{
public:
    explicit HeaderToolbar ( AdvancedMBProcessor& processor );

    void paint ( juce::Graphics& g ) override;
    void resized() override;

    /** Opens the plugins of all tracks: see pfs::ScaledEditor::addAllPlugins(). */
    juce::TextButton& getAllButton() { return allButton; }

    /** Called when the preset name button is clicked (e.g. to show a preset menu). */
    std::function<void()> onPresetNameClicked;

    /** Called when the help button is clicked. */
    std::function<void()> onHelpClicked;

    /** The editor fills the View menu. */
    std::function<void ( juce::PopupMenu& )> addViewItems;

    /** Keeps the buttons in step with the processor (editor timer). */
    void updateButtons();

private:
    AdvancedMBProcessor& processor;
    PresetManager& presetManager;
    pfs::PresetActions presetActions { presetManager, *this };

    // Undo / Redo (Unicode icon buttons)
    juce::TextButton undoButton { juce::String::charToString ( 0x21A9 ) };
    juce::TextButton redoButton { juce::String::charToString ( 0x21AA ) };

    // Preset navigation
    juce::TextButton prevButton { juce::String::charToString ( 0x25C0 ) };
    juce::TextButton nextButton { juce::String::charToString ( 0x25B6 ) };
    juce::TextButton presetNameButton { "Init" };
    juce::TextButton saveButton { juce::String::charToString ( 0x2913 ) }; // downward arrow

    // A/B comparison
    juce::TextButton abButton { "A" };
    juce::TextButton copyButton { "A>B" };

    juce::TextButton bypassButton { "Bypass" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bypassAttachment;
    juce::TextButton viewButton { "View" };
    juce::TextButton allButton { "All" };

    // MIDI Learn toggle
    juce::TextButton midiLearnButton { "MIDI" };

    // Help
    juce::TextButton helpButton { "?" };

    void setupFlatButton ( juce::TextButton& button, const juce::String& componentID,
                           juce::Colour textColour );
    void updateMidiLearnButton();
    void showSaveMenu();
    void showViewMenu();
    void showMidiLearnMenu();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR ( HeaderToolbar )
};
