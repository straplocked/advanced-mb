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

#include "BottomControlStrip.h"
#include "../../PluginProcessor.h"
#include "../../utils/Constants.h"

namespace
{
    /** Level and balance of the input and the output. */
    class LevelsPanel : public juce::Component
    {
    public:
        explicit LevelsPanel ( AdvancedMBProcessor& p )
        {
            const auto pan = [] ( double v )
            {
                const int amount = juce::roundToInt ( std::abs ( v ) );
                return amount == 0 ? juce::String ( "C" ) : juce::String ( v < 0.0 ? "L " : "R " ) + juce::String ( amount );
            };
            const std::tuple<const char*, juce::String, const char*> controls[] = {
                { "INPUT", ParameterIDs::Global::inputGain, "bottom.inputGain" }, { "BALANCE", ParameterIDs::Global::inputPan, "bottom.inputPan" },
                { "OUTPUT", ParameterIDs::Global::globalOutput, "bottom.globalOutput" }, { "BALANCE", ParameterIDs::Global::outputPan, "bottom.outputPan" } };
            for ( const auto& [name, id, helpID] : controls )
            {
                auto& knob = *knobs.emplace_back ( std::make_unique<ParamSlider> ( p.getParameterUndo(), p.getMIDILearnManager() ) );
                knob.setSliderStyle ( juce::Slider::RotaryHorizontalVerticalDrag );
                knob.setTextBoxStyle ( juce::Slider::TextBoxBelow, false, 70, 18 );
                knob.setColour ( juce::Slider::textBoxTextColourId, ColourPalette::textBright );
                knob.setColour ( juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack );
                if ( juce::String ( name ) == "BALANCE" )
                    knob.textFromValueFunction = pan;
                else
                    knob.setTextValueSuffix ( " dB" );
                knob.setComponentID ( helpID );
                knob.attach ( { p.getAPVTS().getParameter ( id ) } );
                addAndMakeVisible ( knob );
                names.add ( name );
            }
            setSize ( 320, 90 );
        }

        void resized() override
        {
            for ( int i = 0; i < 4; ++i )
                knobs[static_cast<size_t> ( i )]->setBounds ( i * 80, 16, 80, 72 );
        }

        void paint ( juce::Graphics& g ) override
        {
            g.setFont ( pfs::Fonts::getBody ( 10.0f ) );
            g.setColour ( ColourPalette::textDim );
            for ( int i = 0; i < 4; ++i )
                g.drawText ( names[i], i * 80, 2, 80, 14, juce::Justification::centred, false );
        }

    private:
        std::vector<std::unique_ptr<ParamSlider>> knobs;
        juce::StringArray names;
    };
}

BottomControlStrip::BottomControlStrip ( AdvancedMBProcessor& p )
    : processor ( p ),
      apvts ( p.getAPVTS() ),
      globalOutputSlider ( p.getParameterUndo(), p.getMIDILearnManager() ),
      mixSlider ( p.getParameterUndo(), p.getMIDILearnManager() )
{
    auto font = pfs::Fonts::getBody ( 11.0f );

    // ========================= Combo box styling =========================
    auto styleCombo = [&] ( juce::ComboBox& combo, const juce::StringArray& items,
                            const juce::String& componentID )
    {
        combo.addItemList ( items, 1 );
        combo.setJustificationType ( juce::Justification::centredLeft );
        combo.setColour ( juce::ComboBox::backgroundColourId, juce::Colours::transparentBlack );
        combo.setColour ( juce::ComboBox::outlineColourId, juce::Colours::transparentBlack );
        combo.setColour ( juce::ComboBox::textColourId, ColourPalette::textDim );
        combo.setColour ( juce::ComboBox::arrowColourId, ColourPalette::textDim.withAlpha ( 0.4f ) );
        combo.setComponentID ( componentID );
        addAndMakeVisible ( combo );
    };

    auto stylePrefix = [&] ( juce::Label& label, const juce::String& text )
    {
        label.setText ( text, juce::dontSendNotification );
        label.setFont ( font );
        label.setColour ( juce::Label::textColourId, ColourPalette::textDim );
        label.setJustificationType ( juce::Justification::centredRight );
        addAndMakeVisible ( label );
    };

    // ========================= Combos =========================
    styleCombo ( processingModeCombo,
                 { "Dynamic Phase", "Linear Phase", "Minimum Phase" },
                 "bottom.processMode" );

    stylePrefix ( oversamplingLabel, "Oversampling:" );
    styleCombo ( oversamplingCombo, { "Off", "2x", "4x" }, "bottom.oversample" );

    stylePrefix ( analyzerLabel, "Analyzer:" );
    styleCombo ( analyzerModeCombo, { "Off", "Pre", "Post", "Pre+Post" }, "bottom.analyzerMode" );

    clashButton.setColour ( juce::TextButton::buttonOnColourId, juce::Colour ( 0xffff4d4d ).withAlpha ( 0.35f ) );
    clashButton.setColour ( juce::TextButton::textColourOffId, ColourPalette::textDim );
    clashButton.setColour ( juce::TextButton::textColourOnId, ColourPalette::textBright );
    clashButton.setComponentID ( "bottom.clashes" );
    clashButton.onClick = [this] { if ( onClashClicked ) onClashClicked(); };
    addAndMakeVisible ( clashButton );

    for ( auto* button : { &lookaheadButton, &analyzerButton, &levelsButton } )
    {
        button->setColour ( juce::TextButton::buttonColourId, juce::Colours::transparentBlack );
        button->setColour ( juce::TextButton::buttonOnColourId, ColourPalette::knobIndicator.withAlpha ( 0.18f ) );
        button->setColour ( juce::TextButton::textColourOffId, ColourPalette::textDim );
        button->setColour ( juce::TextButton::textColourOnId, ColourPalette::textBright );
        addAndMakeVisible ( button );
    }
    lookaheadButton.setClickingTogglesState ( true );
    lookaheadButton.setComponentID ( "bottom.lookahead" );
    analyzerButton.setComponentID ( "bottom.analyzerSettings" );
    analyzerButton.onClick = [this] { showAnalyzerMenu(); };
    levelsButton.setComponentID ( "bottom.levels" );
    levelsButton.onClick = [this] { showLevels(); };

    // ========================= Mix & Output sliders =========================
    auto styleSlider = [&] ( juce::Slider& slider, const juce::String& suffix,
                             int decimals, const juce::String& componentID )
    {
        slider.setSliderStyle ( juce::Slider::LinearBar );
        slider.setTextValueSuffix ( suffix );
        slider.setNumDecimalPlacesToDisplay ( decimals );
        slider.setColour ( juce::Slider::trackColourId, juce::Colours::transparentBlack );
        slider.setColour ( juce::Slider::backgroundColourId, juce::Colours::transparentBlack );
        slider.setColour ( juce::Slider::textBoxTextColourId, ColourPalette::textDim );
        slider.setColour ( juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack );
        slider.setColour ( juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack );
        slider.setComponentID ( componentID );
        addAndMakeVisible ( slider );
    };

    stylePrefix ( mixLabel, "Mix:" );
    styleSlider ( mixSlider, "%", 0, "bottom.mix" );

    stylePrefix ( outputLabel, "Output:" );
    styleSlider ( globalOutputSlider, " dB", 1, "bottom.globalOutput" );

    // ========================= APVTS Attachments =========================
    processingModeAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        apvts, ParameterIDs::Global::processMode, processingModeCombo );

    oversamplingAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        apvts, ParameterIDs::Global::oversample, oversamplingCombo );

    analyzerModeAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        apvts, ParameterIDs::Global::analyzerMode, analyzerModeCombo );

    lookaheadAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        apvts, ParameterIDs::Global::lookaheadOn, lookaheadButton );

    mixSlider.textFromValueFunction = [] ( double v ) { return juce::String ( juce::roundToInt ( v ) ); };
    globalOutputSlider.attach ( { apvts.getParameter ( ParameterIDs::Global::globalOutput ) } );
    mixSlider.attach ( { apvts.getParameter ( ParameterIDs::Global::mix ) } );
}

BottomControlStrip::~BottomControlStrip() = default;

void BottomControlStrip::showLevels()
{
    // Inside the editor: a window of its own would need the host's help
    if ( auto* editor = getParentComponent() )
        juce::CallOutBox::launchAsynchronously ( std::make_unique<LevelsPanel> ( processor ),
                                                 editor->getLocalArea ( &levelsButton, levelsButton.getLocalBounds() ), editor );
}

void BottomControlStrip::showAnalyzerMenu()
{
    auto& view = processor.getViewSettings();
    juce::PopupMenu menu, resolution, speed, tilt;
    const char* const resolutions[] = { "Low (fast)", "Medium", "High", "Maximum (slow)" };
    for ( int i = 0; i < 4; ++i )
        resolution.addItem ( resolutions[i], true, view.resolution == FFTProcessor::kMinOrder + i, [&view, i] { view.resolution = FFTProcessor::kMinOrder + i; } );
    const char* const speeds[] = { "Slow", "Medium", "Fast" };
    for ( int i = 0; i < 3; ++i )
        speed.addItem ( speeds[i], true, view.speed == i, [&view, i] { view.speed = i; } );
    for ( float dB : { 0.0f, 1.5f, 3.0f, 4.5f, 6.0f } )
        tilt.addItem ( pfs::ValueText::fixed ( dB, 1 ) + " dB/oct", true, std::abs ( view.tilt - dB ) < 0.01f, [&view, dB] { view.tilt = dB; } );

    menu.addSubMenu ( "Resolution", resolution );
    menu.addSubMenu ( "Speed", speed );
    menu.addSubMenu ( "Tilt", tilt );
    menu.addItem ( "Show the external sidechain", true, view.showSidechain, [&view] { view.showSidechain = ! view.showSidechain; } );
    const bool frozen = isFrozen && isFrozen();
    menu.addItem ( "Freeze", true, frozen, [safe = juce::Component::SafePointer<BottomControlStrip> ( this ), frozen]
    {
        if ( safe != nullptr && safe->onFreeze )
            safe->onFreeze ( ! frozen );
    } );
    menu.showMenuAsync ( juce::PopupMenu::Options().withTargetComponent ( &analyzerButton ) );
}

void BottomControlStrip::paint ( juce::Graphics& g )
{
    auto bounds = getLocalBounds().toFloat();

    // Dark background
    g.setColour ( ColourPalette::panelBottom );
    g.fillRect ( bounds );

    // Subtle top separator
    g.setColour ( ColourPalette::bevelDark );
    g.drawLine ( 0.0f, 0.5f, bounds.getRight(), 0.5f, 1.0f );
}

void BottomControlStrip::resized()
{
    auto bounds = getLocalBounds().reduced ( 10, 0 );
    int vPad = 2;

    // === Right-aligned: Mix & Output ===
    levelsButton.setBounds ( bounds.removeFromRight ( 34 ).reduced ( 0, vPad ) );
    bounds.removeFromRight ( 4 );
    globalOutputSlider.setBounds ( bounds.removeFromRight ( 60 ).reduced ( 0, vPad ) );
    outputLabel.setBounds ( bounds.removeFromRight ( 48 ).reduced ( 0, vPad ) );
    bounds.removeFromRight ( 4 );

    mixSlider.setBounds ( bounds.removeFromRight ( 50 ).reduced ( 0, vPad ) );
    mixLabel.setBounds ( bounds.removeFromRight ( 30 ).reduced ( 0, vPad ) );
    bounds.removeFromRight ( 8 );

    // === Left-aligned: settings ===
    processingModeCombo.setBounds ( bounds.removeFromLeft ( 130 ).reduced ( 0, vPad ) );
    bounds.removeFromLeft ( 4 );

    oversamplingLabel.setBounds ( bounds.removeFromLeft ( 82 ).reduced ( 0, vPad ) );
    oversamplingCombo.setBounds ( bounds.removeFromLeft ( 60 ).reduced ( 0, vPad ) );
    bounds.removeFromLeft ( 4 );

    lookaheadButton.setBounds ( bounds.removeFromLeft ( 70 ).reduced ( 0, vPad ) );
    bounds.removeFromLeft ( 4 );

    analyzerLabel.setBounds ( bounds.removeFromLeft ( 58 ).reduced ( 0, vPad ) );
    analyzerModeCombo.setBounds ( bounds.removeFromLeft ( 78 ).reduced ( 0, vPad ) );
    analyzerButton.setBounds ( bounds.removeFromLeft ( 22 ).reduced ( 0, vPad ) );
    bounds.removeFromLeft ( 4 );
    clashButton.setBounds ( bounds.removeFromLeft ( 64 ).reduced ( 0, vPad ) );

}
