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
#include <juce_audio_processors/juce_audio_processors.h>
#include "../LookAndFeel/ColourPalette.h"
#include <pfs_core/pfs_core.h>
#include "../../parameters/ParameterIDs.h"
#include "ParamSlider.h"

class AdvancedMBProcessor;

/**
 * @brief Compact global controls strip at the bottom of the editor.
 *
 * Single-row, 28px tall inline text strip.
 * [Dynamic Phase] [Oversampling] [Lookahead] [Analyzer] [...] [Clashes] | [Mix] [Output] [I/O]
 */
class BottomControlStrip : public juce::Component
{
public:
    explicit BottomControlStrip ( AdvancedMBProcessor& processor );
    ~BottomControlStrip() override;

    void paint ( juce::Graphics& g ) override;
    void resized() override;

    std::function<void()> onClashClicked;

    /** Stops and restarts the spectrum; the strip shows which. */
    std::function<void ( bool )> onFreeze;
    std::function<bool()> isFrozen;

    void setClashPanelOpen ( bool open ) { clashButton.setToggleState ( open, juce::dontSendNotification ); }

private:
    void showAnalyzerMenu();
    void showLevels();

    AdvancedMBProcessor& processor;
    juce::AudioProcessorValueTreeState& apvts;

    // Inline combo boxes
    juce::ComboBox processingModeCombo;
    juce::ComboBox oversamplingCombo;
    juce::ComboBox analyzerModeCombo;

    juce::TextButton clashButton { "Clashes" };
    juce::TextButton lookaheadButton { "Lookahead" };
    juce::TextButton analyzerButton { juce::String::charToString ( 0x2026 ) };
    juce::TextButton levelsButton { "I/O" };

    // Prefix labels
    juce::Label oversamplingLabel;
    juce::Label analyzerLabel;
    juce::Label outputLabel;
    juce::Label mixLabel;

    // Interactive sliders (LinearBar, transparent = text only)
    ParamSlider globalOutputSlider;
    ParamSlider mixSlider;

    // APVTS Attachments
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> processingModeAttach;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> oversamplingAttach;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> analyzerModeAttach;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> lookaheadAttach;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR ( BottomControlStrip )
};
