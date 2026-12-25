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

#include "HeaderToolbar.h"
#include "../../PluginProcessor.h"

HeaderToolbar::HeaderToolbar ( AdvancedMBProcessor& p )
    : processor ( p ),
      presetManager ( p.getPresetManager() )
{
    presetManager.addListener ( this );

    // ========================= Undo / Redo =========================
    setupFlatButton ( undoButton, "header.undo", ColourPalette::textDim );
    undoButton.onClick = [this] { processor.getUndoManager().undo(); };

    setupFlatButton ( redoButton, "header.redo", ColourPalette::textDim );
    redoButton.onClick = [this] { processor.getUndoManager().redo(); };

    // ========================= Preset navigation =========================
    setupFlatButton ( prevButton, "header.prevPreset", ColourPalette::textDim );
    prevButton.onClick = [this] { presetManager.loadPreviousPreset(); };

    setupFlatButton ( nextButton, "header.nextPreset", ColourPalette::textDim );
    nextButton.onClick = [this] { presetManager.loadNextPreset(); };

    presetNameButton.setComponentID ( "header.presetName" );
    presetNameButton.setColour ( juce::TextButton::buttonColourId, juce::Colours::transparentBlack );
    presetNameButton.setColour ( juce::TextButton::textColourOffId, ColourPalette::textBright );
    presetNameButton.onClick = [this]
    {
        if ( onPresetNameClicked )
            onPresetNameClicked();
    };
    addAndMakeVisible ( presetNameButton );

    // Save button
    setupFlatButton ( saveButton, "header.savePreset", ColourPalette::textDim );
    saveButton.onClick = [this] { showSaveMenu(); };

    // ========================= A/B comparison =========================
    setupFlatButton ( abButton, "header.abToggle", ColourPalette::textBright );
    abButton.onClick = [this]
    {
        processor.swapAB();
        updateButtons();
    };
    setupFlatButton ( copyButton, "header.abCopy", ColourPalette::textDim );
    copyButton.onClick = [this] { processor.copyToOtherSlot(); };

    // ========================= Bypass and window =========================
    setupFlatButton ( bypassButton, "header.bypass", ColourPalette::textDim );
    bypassButton.setClickingTogglesState ( true );
    bypassButton.setColour ( juce::TextButton::buttonOnColourId, juce::Colour ( 0x40FF4444 ) );
    bypassButton.setColour ( juce::TextButton::textColourOnId, ColourPalette::textBright );
    bypassAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        processor.getAPVTS(), ParameterIDs::Global::bypass, bypassButton );

    setupFlatButton ( viewButton, "header.view", ColourPalette::textDim );
    viewButton.onClick = [this] { showViewMenu(); };

    // ========================= MIDI Learn =========================
    midiLearnButton.setComponentID ( "header.midiLearn" );
    midiLearnButton.setColour ( juce::TextButton::buttonColourId, juce::Colours::transparentBlack );
    midiLearnButton.setColour ( juce::TextButton::textColourOffId, ColourPalette::textDim );
    midiLearnButton.setColour ( juce::TextButton::buttonOnColourId, juce::Colour ( 0x40FF4444 ) );
    midiLearnButton.setColour ( juce::TextButton::textColourOnId, ColourPalette::textBright );
    midiLearnButton.onClick = [this]
    {
        auto& learn = processor.getMIDILearnManager();
        if ( learn.isLearning() )
            learn.stopLearning();
        else
            showMidiLearnMenu();
        updateMidiLearnButton();
    };
    addAndMakeVisible ( midiLearnButton );

    // ========================= Help =========================
    setupFlatButton ( helpButton, "header.help", ColourPalette::textDim );
    helpButton.onClick = [this]
    {
        if ( onHelpClicked )
            onHelpClicked();
    };

    updatePresetName();
    updateButtons();
}

HeaderToolbar::~HeaderToolbar()
{
    presetManager.removeListener ( this );
}

void HeaderToolbar::presetChanged()
{
    updatePresetName();
}

void HeaderToolbar::updatePresetName()
{
    presetNameButton.setButtonText ( presetManager.getCurrentPresetName() );
}

void HeaderToolbar::updateButtons()
{
    // Loading a session can change all of these
    const bool a = processor.isSlotAActive();
    abButton.setButtonText ( a ? "A" : "B" );
    copyButton.setButtonText ( a ? "A>B" : "B>A" );
    undoButton.setEnabled ( processor.getUndoManager().canUndo() );
    redoButton.setEnabled ( processor.getUndoManager().canRedo() );
    updateMidiLearnButton();
}

void HeaderToolbar::showSaveMenu()
{
    juce::Component::SafePointer<HeaderToolbar> safe ( this );
    const auto item = [safe] ( juce::PopupMenu& menu, const juce::String& text, std::function<void ( HeaderToolbar& )> action, bool enabled = true )
    {
        menu.addItem ( text, enabled, false, [safe, action = std::move ( action )] { if ( safe != nullptr ) action ( *safe ); } );
    };
    juce::PopupMenu menu;
    item ( menu, "Save preset...", [] ( HeaderToolbar& h ) { h.showSaveDialog(); } );
    menu.addSeparator();
    item ( menu, "Copy settings", [] ( HeaderToolbar& h ) { h.presetManager.copySettings(); } );
    item ( menu, "Paste settings", [] ( HeaderToolbar& h ) { h.presetManager.pasteSettings(); } );
    menu.addSeparator();
    item ( menu, "Start new instances with these settings", [] ( HeaderToolbar& h ) { h.presetManager.saveUserDefault(); } );
    item ( menu, "Start new instances empty", [] ( HeaderToolbar& h ) { h.presetManager.clearUserDefault(); }, presetManager.hasUserDefault() );
    menu.showMenuAsync ( juce::PopupMenu::Options().withTargetComponent ( &saveButton ) );
}

void HeaderToolbar::showViewMenu()
{
    juce::Component::SafePointer<HeaderToolbar> safe ( this );
    juce::PopupMenu menu;
    const auto size = [&] ( const juce::String& name, int w, int h )
    {
        menu.addItem ( name, [safe, w, h] { if ( safe != nullptr && safe->onSizeChosen ) safe->onSizeChosen ( w, h ); } );
    };
    menu.addSectionHeader ( "Window size" );
    size ( "Small", Constants::kMinEditorWidth, Constants::kMinEditorHeight );
    size ( "Medium", Constants::kDefaultEditorWidth, Constants::kDefaultEditorHeight );
    size ( "Large", 1440, 860 );
    size ( "Fill the screen", 0, 0 );
    menu.showMenuAsync ( juce::PopupMenu::Options().withTargetComponent ( &viewButton ) );
}

void HeaderToolbar::updateMidiLearnButton()
{
    midiLearnButton.setToggleState ( processor.getMIDILearnManager().isLearning(), juce::dontSendNotification );
}

void HeaderToolbar::showMidiLearnMenu()
{
    // Pick a control, then move a controller to map it
    auto& learn = processor.getMIDILearnManager();
    const auto mappings = learn.getAllMappings();
    juce::Component::SafePointer<HeaderToolbar> safeThis ( this );

    auto addControl = [&] ( juce::PopupMenu& menu, const juce::String& name, const juce::String& paramID )
    {
        juce::String label = name;
        for ( const auto& [cc, mapped] : mappings )
            if ( mapped == paramID )
                label << "  (CC " << cc << ")";

        menu.addItem ( label, [safeThis, paramID]
        {
            if ( safeThis != nullptr )
            {
                safeThis->processor.getMIDILearnManager().startLearning ( paramID );
                safeThis->updateMidiLearnButton();
            }
        } );
    };

    namespace Band = ParameterIDs::Band;
    const std::pair<const char*, juce::String> bandControls[] = {
        { "Threshold", Band::threshold },   { "Range", Band::range },     { "Ratio", Band::ratio },
        { "Attack", Band::attack },         { "Release", Band::release }, { "Knee", Band::knee },
        { "Output", Band::outputGain },     { "Lookahead", Band::lookahead },
        { "Stereo link", Band::stereoLink }, { "On / off", Band::enabled }, { "Listen to the trigger", Band::audition },
        { "Mid / side", Band::msBalance },  { "Solo", Band::solo },       { "Mute", Band::mute }
    };

    juce::PopupMenu menu;
    menu.addSectionHeader ( "Pick a control, then move a MIDI controller" );
    addControl ( menu, "Mix", ParameterIDs::Global::mix );
    addControl ( menu, "Input", ParameterIDs::Global::inputGain );
    addControl ( menu, "Output", ParameterIDs::Global::globalOutput );
    addControl ( menu, "Bypass", ParameterIDs::Global::bypass );

    const auto& bands = processor.getBandManager();
    for ( int i = 0; i < bands.getNumActiveBands(); ++i )
    {
        const int slot = bands.getSlotForPosition ( i );
        if ( slot < 0 )
            continue;

        juce::PopupMenu bandMenu;
        for ( const auto& [name, suffix] : bandControls )
            addControl ( bandMenu, name, ParameterIDs::bandParam ( slot, suffix ) );
        menu.addSubMenu ( "Band " + juce::String ( i + 1 ), bandMenu );
    }

    menu.addSeparator();
    menu.addItem ( "Clear all mappings", ! mappings.empty(), false, [safeThis]
    {
        if ( safeThis != nullptr )
            safeThis->processor.getMIDILearnManager().clearAll();
    } );

    menu.showMenuAsync ( juce::PopupMenu::Options().withTargetComponent ( &midiLearnButton ) );
}

void HeaderToolbar::showSaveDialog()
{
    auto callback = [this] ( int result, const juce::String& name )
    {
        if ( result == 1 && name.isNotEmpty() )
            presetManager.saveCurrentAsPreset ( name );
    };

    auto* alertWindow = new juce::AlertWindow ( "Save Preset", "Enter preset name:",
                                                 juce::MessageBoxIconType::NoIcon );
    alertWindow->addTextEditor ( "name", presetManager.getCurrentPresetName(), "Preset Name:" );
    alertWindow->addButton ( "Save", 1 );
    alertWindow->addButton ( "Cancel", 0 );

    alertWindow->enterModalState ( true,
        juce::ModalCallbackFunction::create ( [alertWindow, callback] ( int result )
        {
            juce::String name = alertWindow->getTextEditorContents ( "name" );
            callback ( result, name );
            delete alertWindow;
        } ),
        false );
}

void HeaderToolbar::paint ( juce::Graphics& g )
{
    auto bounds = getLocalBounds().toFloat();

    // Panel gradient fill
    juce::ColourGradient grad ( ColourPalette::panelTop, 0, bounds.getY(),
                                ColourPalette::panelBottom, 0, bounds.getBottom(), false );
    g.setGradientFill ( grad );
    g.fillRect ( bounds );

    // Bottom bevel line pair
    float bottomY = bounds.getBottom();
    g.setColour ( ColourPalette::bevelLight );
    g.drawLine ( 0.0f, bottomY - 1.5f, bounds.getRight(), bottomY - 1.5f, 1.0f );
    g.setColour ( ColourPalette::bevelDark );
    g.drawLine ( 0.0f, bottomY - 0.5f, bounds.getRight(), bottomY - 0.5f, 1.0f );

    // Title text with drop shadow (Audiowide font)
    g.setFont ( pfs::Fonts::getTitle ( 17.5f ) );
    g.setColour ( juce::Colour ( 0x40000000 ) );
    g.drawText ( "ADVANCED MB", 13, 1, 200, getHeight(), juce::Justification::centredLeft, true );
    g.setColour ( ColourPalette::textBright );
    g.drawText ( "ADVANCED MB", 12, 0, 200, getHeight(), juce::Justification::centredLeft, true );
}

void HeaderToolbar::resized()
{
    auto bounds = getLocalBounds().reduced ( 8, 4 );

    int btnH = 22;
    int iconW = 36;

    // === Left side: title gap, then undo/redo ===
    bounds.removeFromLeft ( 210 ); // space for title text

    auto undoArea = bounds.removeFromLeft ( iconW );
    undoButton.setBounds ( undoArea.withHeight ( btnH ).withCentre ( undoArea.getCentre() ) );

    auto redoArea = bounds.removeFromLeft ( iconW );
    redoButton.setBounds ( redoArea.withHeight ( btnH ).withCentre ( redoArea.getCentre() ) );

    bounds.removeFromLeft ( 8 );

    // A/B toggle
    auto abArea = bounds.removeFromLeft ( 22 );
    abButton.setBounds ( abArea.withHeight ( btnH ).withCentre ( abArea.getCentre() ) );
    auto copyArea = bounds.removeFromLeft ( 40 );
    copyButton.setBounds ( copyArea.withHeight ( btnH ).withCentre ( copyArea.getCentre() ) );

    bounds.removeFromLeft ( 8 );

    // === Right side: Help, MIDI Learn, View, Bypass ===
    auto helpArea = bounds.removeFromRight ( 28 );
    helpButton.setBounds ( helpArea.withHeight ( btnH ).withCentre ( helpArea.getCentre() ) );
    bounds.removeFromRight ( 4 );

    auto midiArea = bounds.removeFromRight ( 36 );
    midiLearnButton.setBounds ( midiArea.withHeight ( btnH ).withCentre ( midiArea.getCentre() ) );
    bounds.removeFromRight ( 4 );

    auto viewArea = bounds.removeFromRight ( 40 );
    viewButton.setBounds ( viewArea.withHeight ( btnH ).withCentre ( viewArea.getCentre() ) );
    bounds.removeFromRight ( 4 );

    auto bypassArea = bounds.removeFromRight ( 52 );
    bypassButton.setBounds ( bypassArea.withHeight ( btnH ).withCentre ( bypassArea.getCentre() ) );
    bounds.removeFromRight ( 4 );

    // === Center: preset navigation ===
    auto presetBounds = bounds;
    auto presetArea = presetBounds.withSizeKeepingCentre (
        juce::jmin ( 300, presetBounds.getWidth() ), presetBounds.getHeight() );

    auto prevBtnArea = presetArea.removeFromLeft ( 24 );
    prevButton.setBounds ( prevBtnArea.withHeight ( btnH ).withCentre ( prevBtnArea.getCentre() ) );
    presetArea.removeFromLeft ( 4 );

    auto nextBtnArea = presetArea.removeFromRight ( 24 );
    nextButton.setBounds ( nextBtnArea.withHeight ( btnH ).withCentre ( nextBtnArea.getCentre() ) );
    presetArea.removeFromRight ( 4 );

    // Save button right of next
    auto saveBtnArea = presetArea.removeFromRight ( 38 );
    saveButton.setBounds ( saveBtnArea.withHeight ( btnH ).withCentre ( saveBtnArea.getCentre() ) );
    presetArea.removeFromRight ( 4 );

    presetNameButton.setBounds ( presetArea.withHeight ( btnH ).withCentre ( presetArea.getCentre() ) );
}

void HeaderToolbar::setupFlatButton ( juce::TextButton& button, const juce::String& componentID,
                                      juce::Colour textColour )
{
    button.setComponentID ( componentID );
    button.setColour ( juce::TextButton::buttonColourId, juce::Colours::transparentBlack );
    button.setColour ( juce::TextButton::textColourOffId, textColour );
    addAndMakeVisible ( button );
}
