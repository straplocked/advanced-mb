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

#include "PluginEditor.h"
#include "ui/LookAndFeel/ColourPalette.h"

AdvancedMBEditor::AdvancedMBEditor ( AdvancedMBProcessor& p )
    : AudioProcessorEditor ( &p ),
      processor ( p ),
      headerToolbar ( p ),
      clashMonitor ( p.getTrackLink() ),
      multibandDisplay ( p ),
      clashPanel ( p.getTrackLink(), clashMonitor, ColourPalette::clashColours() ),
      bandControlPanel ( p ),
      bottomControlStrip ( p ),
      presetBrowser ( p.getPresetManager() )
{
    processor.editorOpened();
    setLookAndFeel ( &lookAndFeel );

    multibandDisplay.setComponentID ( "display.spectrum" );

    addAndMakeVisible ( headerToolbar );
    addAndMakeVisible ( multibandDisplay );
    addAndMakeVisible ( bottomControlStrip );

    inputMeter.setComponentID ( "meter.input" );
    outputMeter.setComponentID ( "meter.output" );
    grMeter.setComponentID ( "meter.gr" );
    inputMeter.setLabel ( "In" );
    outputMeter.setLabel ( "Out" );
    grMeter.setLabel ( "GR" );
    grMeter.setMeterMode ( LevelMeterComponent::MeterMode::GainReduction );

    addAndMakeVisible ( inputMeter );
    addAndMakeVisible ( outputMeter );
    addAndMakeVisible ( grMeter );

    // BandControlPanel is a floating overlay (child, not always visible)
    addChildComponent ( bandControlPanel );

    // PresetBrowserPanel overlays the right side of the display
    addChildComponent ( presetBrowser );

    // Track clash panel, to the right of the display
    addChildComponent ( clashPanel );
    multibandDisplay.setClashMonitor ( &clashMonitor );
    multibandDisplay.getSelectedClash = [this] { return clashPanel.getSelected(); };
    bottomControlStrip.onClashClicked = [this] { showClashPanel ( ! clashPanel.isVisible() ); };
    clashPanel.onClose = [this] { showClashPanel ( false ); };
    clashPanel.onStateChanged = [this] { processor.sessionStateChanged(); };
    clashPanel.onOwnCut = [this] ( const pfs::link::CutRequest& cut ) { return selectSlot ( processor.addCut ( cut ) ); };
    clashPanel.onDuck = [this] ( const pfs::link::CutRequest& cut, float otherLevelDb )
    {
        return selectSlot ( processor.addDuck ( cut, otherLevelDb ) );
    };

    // HelpOverlay covers the entire editor
    addChildComponent ( helpOverlay );

    // The panel follows the selection in the graph
    multibandDisplay.onSelectionChanged = [this]
    {
        const int slot = multibandDisplay.getPrimarySlot();
        if ( slot < 0 )
        {
            hideBandControlPanel();
            return;
        }
        bandControlPanel.setBands ( slot, multibandDisplay.getSelectedSlots() );
        showBandControlPanel();
    };
    bandControlPanel.onClose = [this] { multibandDisplay.selectSlot ( -1 ); };
    bandControlPanel.onDelete = [this] { multibandDisplay.deleteSelectedBands(); };

    bottomControlStrip.onFreeze = [this] ( bool freeze ) { multibandDisplay.setFrozen ( freeze ); };
    bottomControlStrip.isFrozen = [this] { return multibandDisplay.isFrozen(); };

    headerToolbar.onSizeChosen = [this] ( int width, int height )
    {
        if ( width == 0 )
            if ( const auto* screen = juce::Desktop::getInstance().getDisplays().getDisplayForRect ( getScreenBounds() ) )
            {
                // Room for the host's window frame
                width = screen->userBounds.getWidth() - 20;
                height = screen->userBounds.getHeight() - 80;
            }
        setSize ( juce::jlimit ( Constants::kMinEditorWidth, Constants::kMaxEditorWidth, width ),
                  juce::jlimit ( Constants::kMinEditorHeight, Constants::kMaxEditorHeight, height ) );
    };

    // Clicking preset name toggles preset browser
    headerToolbar.onPresetNameClicked = [this]
    {
        presetBrowser.setVisible ( ! presetBrowser.isVisible() );
        resized();
    };
    onPresetFiles = [this] ( const juce::StringArray& files )
    {
        if ( ! presetBrowser.isVisible() )
            headerToolbar.onPresetNameClicked();
        presetBrowser.importFiles ( files );
    };

    // Help button toggles help overlay
    headerToolbar.onHelpClicked = [this]
    {
        helpOverlay.setVisible ( ! helpOverlay.isVisible() );
        if ( helpOverlay.isVisible() )
            helpOverlay.toFront ( false );
    };

    setResizable ( true, true );
    setResizeLimits ( Constants::kMinEditorWidth,  Constants::kMinEditorHeight,
                      Constants::kMaxEditorWidth,  Constants::kMaxEditorHeight );
    const auto& view = processor.getViewSettings();
    setSize ( view.width > 0 ? view.width.load() : Constants::kDefaultEditorWidth,
              view.height > 0 ? view.height.load() : Constants::kDefaultEditorHeight );
    sizeIsSaved = true;

    startTimerHz ( Constants::kUITimerHz );
}

AdvancedMBEditor::~AdvancedMBEditor()
{
    processor.editorClosed();
    stopTimer();
    setLookAndFeel ( nullptr );
}

void AdvancedMBEditor::paint ( juce::Graphics& g )
{
    g.fillAll ( ColourPalette::background );
}

void AdvancedMBEditor::resized()
{
    if ( sizeIsSaved )
    {
        processor.getViewSettings().width = getWidth();
        processor.getViewSettings().height = getHeight();
    }
    auto bounds = getLocalBounds();

    // Header toolbar across the top
    headerToolbar.setBounds ( bounds.removeFromTop ( Constants::kHeaderHeight ) );

    // Bottom control strip across the bottom
    bottomControlStrip.setBounds ( bounds.removeFromBottom ( Constants::kBottomStripHeight ) );

    // Metering section on the right edge of the remaining centre area
    auto meterArea = bounds.removeFromRight ( Constants::kMeterSectionWidth );
    int meterW = Constants::kSingleMeterWidth;
    int gap = Constants::kMeterGap;

    inputMeter.setBounds  ( meterArea.removeFromLeft ( meterW ) );
    meterArea.removeFromLeft ( gap );
    outputMeter.setBounds ( meterArea.removeFromLeft ( meterW ) );
    meterArea.removeFromLeft ( gap );
    grMeter.setBounds     ( meterArea.removeFromLeft ( meterW ) );

    // The clash panel takes its own space: the graph next to it stays whole
    if ( clashPanel.isVisible() )
        clashPanel.setBounds ( bounds.removeFromRight ( pfs::ClashPanel::kWidth ) );

    // The multiband display fills the rest
    multibandDisplay.setBounds ( bounds );

    // Reposition floating panel overlay if visible
    if ( bandControlPanel.isVisible() && ! panelAnimator.isAnimating ( &bandControlPanel ) )
    {
        bandControlPanel.setBounds (
            bandControlPanel.calculatePopupBounds ( multibandDisplay.getBounds() ) );
        bandControlPanel.toFront ( false );
    }

    // Preset browser overlays the right side of the display area
    if ( presetBrowser.isVisible() )
    {
        int browserW = juce::jmin ( 350, bounds.getWidth() );
        presetBrowser.setBounds ( bounds.getRight() - browserW,
                                   bounds.getY(),
                                   browserW, bounds.getHeight() );
    }

    // Help overlay covers everything
    helpOverlay.setBounds ( getLocalBounds() );
    helpOverlay.toFront ( false );
}

void AdvancedMBEditor::showClashPanel ( bool show )
{
    // Opening it also shows the other tracks on the graph
    if ( show && ! clashPanel.isVisible() )
        processor.getTrackLink().setShownOnGraph ( true );
    clashPanel.setVisible ( show );
    bottomControlStrip.setClashPanelOpen ( show );
    resized();
}

bool AdvancedMBEditor::selectSlot ( int slot )
{
    if ( processor.getBandManager().getPositionOfSlot ( slot ) < 0 )
        return false;
    multibandDisplay.selectSlot ( slot );
    return true;
}

bool AdvancedMBEditor::keyPressed ( const juce::KeyPress& key )
{
    // JUCE offers keys that no child used to the editor
    using juce::ModifierKeys;
    if ( key == juce::KeyPress ( 'z', ModifierKeys::commandModifier, 0 ) )
        return processor.getUndoManager().undo();
    if ( key == juce::KeyPress ( 'z', ModifierKeys::commandModifier | ModifierKeys::shiftModifier, 0 ) )
        return processor.getUndoManager().redo();
    return false;
}

//==============================================================================
// Floating panel show/hide with animation
//==============================================================================

void AdvancedMBEditor::showBandControlPanel()
{
    // Cancel any in-progress hide animation
    panelAnimator.cancelAnimation ( &bandControlPanel, false );

    auto displayBounds = multibandDisplay.getBounds();
    auto targetBounds = bandControlPanel.calculatePopupBounds ( displayBounds );

    // Fully visible and opaque — just reposition (e.g. switching bands)
    if ( bandControlPanel.isVisible() && bandControlPanel.getAlpha() >= 1.0f )
    {
        bandControlPanel.setBounds ( targetBounds );
        bandControlPanel.toFront ( false );
        return;
    }

    // Animate in from below
    auto startBounds = targetBounds.translated ( 0, targetBounds.getHeight() + Constants::kPopupPanelBottomMargin );
    bandControlPanel.setBounds ( startBounds );
    bandControlPanel.setAlpha ( 0.0f );
    bandControlPanel.setVisible ( true );
    bandControlPanel.toFront ( false );

    panelAnimator.animateComponent ( &bandControlPanel,
                                      targetBounds, 1.0f,
                                      Constants::kPopupAnimationMs,
                                      false, 1.0, 1.0 );
}

void AdvancedMBEditor::hideBandControlPanel()
{
    if ( ! bandControlPanel.isVisible() )
        return;

    panelAnimator.cancelAnimation ( &bandControlPanel, false );

    auto currentBounds = bandControlPanel.getBounds();
    auto offScreenBounds = currentBounds.translated ( 0,
        currentBounds.getHeight() + Constants::kPopupPanelBottomMargin );

    panelAnimator.animateComponent ( &bandControlPanel,
                                      offScreenBounds, 0.0f,
                                      Constants::kPopupAnimationMs,
                                      false, 1.0, 1.0 );

    // Hide after animation completes — only if still faded out
    juce::Timer::callAfterDelay ( Constants::kPopupAnimationMs + 20, [this]
    {
        if ( bandControlPanel.getAlpha() < 0.05f )
            bandControlPanel.setVisible ( false );
    });
}

void AdvancedMBEditor::timerCallback()
{
    auto& meterData = processor.getLevelMeterData();

    if ( meterData.getBuffer().swapRead() )
    {
        const auto& frame = meterData.getBuffer().getReadPointer()[0];

        inputMeter.setLevels ( frame.inputL, frame.inputR,
                               frame.inputL, frame.inputR );
        outputMeter.setLevels ( frame.outputL, frame.outputR,
                                frame.outputL, frame.outputR );
        grMeter.setLevels ( frame.globalGR, frame.globalGR,
                            frame.globalGR, frame.globalGR );
    }

    headerToolbar.updateButtons();
}
