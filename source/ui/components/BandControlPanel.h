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
#include "../../utils/Constants.h"
#include "../../parameters/ParameterIDs.h"
#include "ParamSlider.h"
#include <functional>
#include <memory>

class AdvancedMBProcessor;

/** On/off or one of two, for a parameter of all selected bands. */
class BandButton : public juce::TextButton
{
public:
    BandButton ( ParameterUndo& undo, const juce::String& offText, const juce::String& onText );

    void attach ( ParamSlider::Parameters params );

    /** Held down for longer than a click, it only works while it is held. */
    void setMomentaryWhenHeld() { momentary = true; }

    void clicked() override;
    void mouseDown ( const juce::MouseEvent& e ) override;
    void mouseUp ( const juce::MouseEvent& e ) override;

private:
    ParameterUndo& undo;
    juce::String texts[2];
    ParamSlider::Parameters parameters;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    bool momentary = false;
    juce::uint32 pressedAt = 0;
};

/** The part of the spectrum a band listens to in Free mode: two handles on a
    log scale. Dragging between them moves both. */
class TriggerRangeBar : public juce::Component
{
public:
    explicit TriggerRangeBar ( ParameterUndo& undo );
    ~TriggerRangeBar() override;

    void attach ( ParamSlider::Parameters lows, ParamSlider::Parameters highs );

    void paint ( juce::Graphics& g ) override;
    void mouseDown ( const juce::MouseEvent& e ) override;
    void mouseDrag ( const juce::MouseEvent& e ) override;
    void mouseUp ( const juce::MouseEvent& e ) override;

private:
    juce::Rectangle<float> track() const;
    void finish();

    ParameterUndo& undo;
    ParamSlider::Parameters lows, highs;
    std::unique_ptr<juce::ParameterAttachment> lowAttachment, highAttachment;
    float low = 20.0f, high = 20000.0f;
    float startLow = 0.0f, startHigh = 0.0f;    // positions, 0..1
    bool moveLow = false, moveHigh = false;
};

/**
 * @brief Floating panel with the settings of the selected band or bands.
 *
 * Shows the primary band. Edits go to all selected ones.
 */
class BandControlPanel : public juce::Component
{
public:
    explicit BandControlPanel ( AdvancedMBProcessor& processor );
    ~BandControlPanel() override;

    /** The bands to edit, by slot (bit mask). primary: the one to show, -1 for none. */
    void setBands ( int primary, int slotMask );

    void paint ( juce::Graphics& g ) override;
    void resized() override;

    /** Called when the user clicks the close button. */
    std::function<void()> onClose;

    /** Called when the user clicks the delete button. */
    std::function<void()> onDelete;

    /** Computes popup bounds centred in the given display area. */
    juce::Rectangle<int> calculatePopupBounds ( juce::Rectangle<int> displayArea ) const;

private:
    void attachAll();
    ParamSlider::Parameters parametersFor ( const juce::String& suffix ) const;
    float valueOf ( const juce::String& suffix ) const;
    void updateStereoLink();
    void showPresetMenu();
    void updateTriggerRange();

    AdvancedMBProcessor& processor;
    ParameterUndo& undo;
    int primarySlot = -1, slotMask = 0;

    struct Knob
    {
        Knob ( BandControlPanel& panel, const juce::String& name, const juce::String& suffix, const juce::String& unit, const juce::String& helpID, bool rotary );
        ParamSlider slider;
        juce::Label label;
        juce::String suffix;
    };
    Knob threshold, range, attack, release, output, balance;
    Knob ratio, knee, lookahead;
    std::vector<Knob*> knobs;

    /** Stereo link up to 100%; past that, only the mid or only the side is
        processed: two parameters behind one slider. */
    juce::Slider stereoLink;
    juce::Label stereoLinkLabel;
    juce::TextButton focusButton { "MID" };
    std::unique_ptr<juce::ParameterAttachment> linkAttachment, focusAttachment;
    bool sideSelected = false;

    BandButton enableButton, modeButton, autoGainButton, listenButton;
    BandButton triggerButton, externalButton, adaptiveButton, stereoModeButton;
    std::vector<std::pair<BandButton*, juce::String>> buttons;      // with their parameter
    TriggerRangeBar triggerRange;
    std::unique_ptr<juce::ParameterAttachment> triggerAttachment;

    juce::TextButton presetButton { "Preset" };
    juce::TextButton deleteButton { "DELETE" };
    juce::TextButton closeButton { "X" };
    juce::Label bandLabel;

    static inline const juce::Colour bandColours[Constants::kMaxBands] =
    {
        ColourPalette::band1, ColourPalette::band2, ColourPalette::band3,
        ColourPalette::band4, ColourPalette::band5, ColourPalette::band6
    };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR ( BandControlPanel )
};
