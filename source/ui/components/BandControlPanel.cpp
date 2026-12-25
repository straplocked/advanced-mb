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

#include "BandControlPanel.h"
#include "../../PluginProcessor.h"
#include "../../utils/FrequencyUtils.h"
#include "../../utils/MathUtils.h"

namespace BandID = ParameterIDs::Band;

namespace
{
    constexpr int kKnobRowHeight = 78, kSliderRowHeight = 16, kTriggerRowHeight = 20;

    void styleButton ( juce::TextButton& button )
    {
        button.setColour ( juce::TextButton::buttonColourId, ColourPalette::knobBackground );
        button.setColour ( juce::TextButton::textColourOnId, ColourPalette::textBright );
        button.setColour ( juce::TextButton::textColourOffId, ColourPalette::textDim );
    }

    void styleSlider ( juce::Slider& slider, juce::Label& label, const juce::String& name, bool rotary )
    {
        slider.setSliderStyle ( rotary ? juce::Slider::RotaryHorizontalVerticalDrag : juce::Slider::LinearHorizontal );
        slider.setTextBoxStyle ( rotary ? juce::Slider::TextBoxBelow : juce::Slider::TextBoxRight, false, rotary ? 70 : 54, rotary ? 18 : 15 );
        slider.setColour ( juce::Slider::rotarySliderFillColourId, ColourPalette::knobIndicator );
        slider.setColour ( juce::Slider::rotarySliderOutlineColourId, ColourPalette::knobEdge );
        slider.setColour ( juce::Slider::trackColourId, ColourPalette::knobIndicator );
        slider.setColour ( juce::Slider::backgroundColourId, ColourPalette::knobEdge );
        slider.setColour ( juce::Slider::thumbColourId, ColourPalette::knobForeground );
        slider.setColour ( juce::Slider::textBoxTextColourId, ColourPalette::textBright );
        slider.setColour ( juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack );
        slider.setColour ( juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack );

        label.setText ( name, juce::dontSendNotification );
        label.setFont ( pfs::Fonts::getBody ( rotary ? 10.0f : 9.0f ) );
        label.setColour ( juce::Label::textColourId, ColourPalette::textDim );
        label.setJustificationType ( rotary ? juce::Justification::centred : juce::Justification::centredRight );
    }
}

//==============================================================================
// Buttons
//==============================================================================

BandButton::BandButton ( ParameterUndo& u, const juce::String& offText, const juce::String& onText )
    : undo ( u ), texts { offText, onText }
{
    styleButton ( *this );
    setTriggeredOnMouseDown ( true );
}

void BandButton::attach ( ParamSlider::Parameters params )
{
    attachment.reset();
    parameters = std::move ( params );
    if ( parameters.empty() )
        return;
    attachment = std::make_unique<juce::ParameterAttachment> ( *parameters[0], [this] ( float value )
    {
        setToggleState ( value > 0.5f, juce::dontSendNotification );
        setButtonText ( texts[value > 0.5f ? 1 : 0] );
    } );
    attachment->sendInitialUpdate();
}

void BandButton::clicked()
{
    if ( parameters.empty() )
        return;
    const float value = parameters[0]->getValue() > 0.5f ? 0.0f : 1.0f;
    undo.performAsOneStep ( [&]
    {
        for ( auto* p : parameters )
            undo.write ( *p, value );
    } );
}

void BandButton::mouseDown ( const juce::MouseEvent& e )
{
    pressedAt = juce::Time::getMillisecondCounter();
    juce::TextButton::mouseDown ( e );
}

void BandButton::mouseUp ( const juce::MouseEvent& e )
{
    juce::TextButton::mouseUp ( e );
    if ( momentary && juce::Time::getMillisecondCounter() - pressedAt > 400 )
        clicked();
}

//==============================================================================
// Trigger range
//==============================================================================

TriggerRangeBar::TriggerRangeBar ( ParameterUndo& u ) : undo ( u ) {}
TriggerRangeBar::~TriggerRangeBar() { finish(); }

void TriggerRangeBar::attach ( ParamSlider::Parameters l, ParamSlider::Parameters h )
{
    finish();
    lowAttachment.reset();
    highAttachment.reset();
    lows = std::move ( l );
    highs = std::move ( h );
    if ( lows.empty() )
        return;
    lowAttachment  = std::make_unique<juce::ParameterAttachment> ( *lows[0],  [this] ( float v ) { low = v;  repaint(); } );
    highAttachment = std::make_unique<juce::ParameterAttachment> ( *highs[0], [this] ( float v ) { high = v; repaint(); } );
    lowAttachment->sendInitialUpdate();
    highAttachment->sendInitialUpdate();
}

juce::Rectangle<float> TriggerRangeBar::track() const { return getLocalBounds().toFloat().reduced ( 58.0f, 0.0f ); }

void TriggerRangeBar::paint ( juce::Graphics& g )
{
    const auto area = track();
    const float alpha = isEnabled() ? 1.0f : 0.35f;
    const float y = area.getCentreY();
    const float x0 = area.getX() + area.getWidth() * MathUtils::frequencyToNormalized ( low );
    const float x1 = area.getX() + area.getWidth() * MathUtils::frequencyToNormalized ( high );

    g.setColour ( ColourPalette::knobEdge );
    g.fillRoundedRectangle ( area.withSizeKeepingCentre ( area.getWidth(), 4.0f ), 2.0f );
    g.setColour ( ColourPalette::knobIndicator.withAlpha ( 0.7f * alpha ) );
    g.fillRect ( x0, y - 2.0f, juce::jmax ( 0.0f, x1 - x0 ), 4.0f );
    g.setColour ( ColourPalette::knobForeground.withAlpha ( alpha ) );
    for ( float x : { x0, x1 } )
        g.fillRoundedRectangle ( x - 3.0f, y - 6.0f, 6.0f, 12.0f, 2.0f );

    g.setFont ( pfs::Fonts::getMono ( 10.0f ) );
    g.setColour ( ColourPalette::textBright.withAlpha ( alpha ) );
    auto text = getLocalBounds();
    g.drawText ( FrequencyUtils::formatFrequency ( low ), text.removeFromLeft ( 52 ), juce::Justification::centredRight, false );
    g.drawText ( FrequencyUtils::formatFrequency ( high ), text.removeFromRight ( 52 ), juce::Justification::centredLeft, false );
}

void TriggerRangeBar::mouseDown ( const juce::MouseEvent& e )
{
    if ( lows.empty() || ! isEnabled() )
        return;
    finish();
    startLow = MathUtils::frequencyToNormalized ( low );
    startHigh = MathUtils::frequencyToNormalized ( high );
    const float at = ( e.position.x - track().getX() ) / track().getWidth();
    const float reach = juce::jmin ( 0.03f, ( startHigh - startLow ) * 0.3f );
    moveLow = at < startHigh - reach;
    moveHigh = at > startLow + reach;
    if ( moveLow && moveHigh && ( at < startLow + reach || at > startHigh - reach ) )
        moveLow = ! ( moveHigh = at > ( startLow + startHigh ) * 0.5f );
    undo.beginStep();
}

void TriggerRangeBar::mouseDrag ( const juce::MouseEvent& e )
{
    if ( ! moveLow && ! moveHigh )
        return;
    float move = static_cast<float> ( e.getDistanceFromDragStartX() ) / track().getWidth() * ( e.mods.isShiftDown() ? 0.2f : 1.0f );
    if ( moveLow && moveHigh )
        move = juce::jlimit ( -startLow, 1.0f - startHigh, move );

    constexpr float gap = 0.02f;        // about a fifth of an octave
    float lo = startLow, hi = startHigh;
    if ( moveLow )  lo = juce::jlimit ( 0.0f, moveHigh ? 1.0f : hi - gap, startLow + move );
    if ( moveHigh ) hi = juce::jlimit ( moveLow ? 0.0f : lo + gap, 1.0f, startHigh + move );
    for ( auto* p : lows )  undo.write ( *p, p->convertTo0to1 ( MathUtils::normalizedToFrequency ( lo ) ) );
    for ( auto* p : highs ) undo.write ( *p, p->convertTo0to1 ( MathUtils::normalizedToFrequency ( hi ) ) );
}

void TriggerRangeBar::mouseUp ( const juce::MouseEvent& ) { finish(); }

void TriggerRangeBar::finish()
{
    if ( moveLow || moveHigh )
        undo.endStep();
    moveLow = moveHigh = false;
}

//==============================================================================
// Panel
//==============================================================================

BandControlPanel::Knob::Knob ( BandControlPanel& panel, const juce::String& name, const juce::String& id, const juce::String& unit, const juce::String& helpID, bool rotary )
    : slider ( panel.undo, panel.processor.getMIDILearnManager() ), suffix ( id )
{
    styleSlider ( slider, label, name, rotary );
    slider.setTextValueSuffix ( unit );
    slider.setComponentID ( helpID );
    panel.addAndMakeVisible ( slider );
    panel.addAndMakeVisible ( label );
}

BandControlPanel::BandControlPanel ( AdvancedMBProcessor& p )
    : processor ( p ),
      undo ( p.getParameterUndo() ),
      threshold ( *this, "THRESHOLD", BandID::threshold, " dB", "band.threshold", true ),
      range ( *this, "RANGE", BandID::range, " dB", "band.range", true ),
      attack ( *this, "ATTACK", BandID::attack, " ms", "band.attack", true ),
      release ( *this, "RELEASE", BandID::release, " ms", "band.release", true ),
      output ( *this, "OUTPUT", BandID::outputGain, " dB", "band.outputGain", true ),
      balance ( *this, "MID / SIDE", BandID::msBalance, "", "band.msBalance", true ),
      ratio ( *this, "RATIO", BandID::ratio, " :1", "band.ratio", false ),
      knee ( *this, "KNEE", BandID::knee, " dB", "band.knee", false ),
      lookahead ( *this, "LOOK", BandID::lookahead, " ms", "band.lookahead", false ),
      enableButton ( undo, "OFF", "ON" ),
      modeButton ( undo, "COMP", "EXPAND" ),
      autoGainButton ( undo, "AUTO", "AUTO" ),
      listenButton ( undo, "LISTEN", "LISTEN" ),
      triggerButton ( undo, "BAND", "FREE" ),
      externalButton ( undo, "INT", "EXT" ),
      adaptiveButton ( undo, "ADAPTIVE", "ADAPTIVE" ),
      stereoModeButton ( undo, "L/R", "M/S" ),
      triggerRange ( undo )
{
    knobs = { &threshold, &range, &attack, &release, &output, &balance, &ratio, &knee, &lookahead };
    output.slider.linkInReverse ( balance.slider );

    buttons = { { &enableButton, BandID::enabled }, { &modeButton, BandID::mode }, { &autoGainButton, BandID::autoGain },
                { &listenButton, BandID::audition }, { &triggerButton, BandID::scMode }, { &externalButton, BandID::scExternal },
                { &adaptiveButton, BandID::adaptive }, { &stereoModeButton, BandID::stereoMode } };
    const char* const help[] = { "band.enabled", "band.mode", "band.autoGain", "band.audition", "band.scMode", "band.scExternal", "band.adaptive", "band.stereoMode" };
    for ( size_t i = 0; i < buttons.size(); ++i )
    {
        buttons[i].first->setComponentID ( help[i] );
        addAndMakeVisible ( *buttons[i].first );
    }
    listenButton.setMomentaryWhenHeld();

    triggerRange.setComponentID ( "band.scRange" );
    addAndMakeVisible ( triggerRange );

    attack.slider.textFromValueFunction = release.slider.textFromValueFunction = [] ( double v )
    {
        return pfs::ValueText::fixed ( static_cast<float> ( v ), v < 10.0 ? 2 : v < 100.0 ? 1 : 0 );
    };

    balance.slider.textFromValueFunction = [] ( double v )
    {
        // Named after what stays: turning one down leaves more of the other
        if ( std::abs ( v ) < 0.05 )
            return juce::String ( "Both" );
        return juce::String ( v < 0.0 ? "M +" : "S +" ) + pfs::ValueText::fixed ( static_cast<float> ( std::abs ( v ) ), 1 );
    };

    // Stereo link and, past it, one of mid and side -----------------------
    styleSlider ( stereoLink, stereoLinkLabel, "LINK", false );
    stereoLink.setRange ( 0.0, 200.0, 1.0 );
    stereoLink.setComponentID ( "band.stereoLink" );
    stereoLink.textFromValueFunction = [this] ( double v )
    {
        return v <= 100.0 ? juce::String ( juce::roundToInt ( v ) ) + " %"
                          : juce::String ( sideSelected ? "S " : "M " ) + juce::String ( juce::roundToInt ( v - 100.0 ) ) + " %";
    };
    stereoLink.onDragStart = [this] { undo.beginStep(); };
    stereoLink.onDragEnd = [this] { undo.endStep(); };
    stereoLink.onValueChange = [this]
    {
        const auto value = static_cast<float> ( stereoLink.getValue() );
        const float focus = juce::jmax ( 0.0f, value - 100.0f ) * ( sideSelected ? 1.0f : -1.0f );
        undo.performAsOneStep ( [&]
        {
            for ( auto* p : parametersFor ( BandID::stereoLink ) )
                undo.write ( *p, p->convertTo0to1 ( juce::jmin ( 100.0f, value ) ) );
            for ( auto* p : parametersFor ( BandID::msFocus ) )
                undo.write ( *p, p->convertTo0to1 ( focus ) );
        } );
    };
    addAndMakeVisible ( stereoLink );
    addAndMakeVisible ( stereoLinkLabel );

    styleButton ( focusButton );
    focusButton.setComponentID ( "band.msFocus" );
    focusButton.onClick = [this]
    {
        sideSelected = ! sideSelected;
        undo.performAsOneStep ( [this]
        {
            for ( auto* p : parametersFor ( BandID::msFocus ) )
                undo.write ( *p, 1.0f - p->getValue() );
        } );
        updateStereoLink();
    };
    addAndMakeVisible ( focusButton );

    // Header --------------------------------------------------------------
    styleButton ( presetButton );
    presetButton.setComponentID ( "band.preset" );
    presetButton.onClick = [this] { showPresetMenu(); };
    addAndMakeVisible ( presetButton );

    deleteButton.setColour ( juce::TextButton::buttonColourId, juce::Colour ( 0xff2a1018 ) );
    deleteButton.setColour ( juce::TextButton::textColourOnId, ColourPalette::meterRed );
    deleteButton.setColour ( juce::TextButton::textColourOffId, ColourPalette::meterRed.withAlpha ( 0.7f ) );
    deleteButton.setComponentID ( "band.delete" );
    deleteButton.onClick = [this] { if ( onDelete ) onDelete(); };
    addAndMakeVisible ( deleteButton );

    styleButton ( closeButton );
    closeButton.onClick = [this] { if ( onClose ) onClose(); };
    addAndMakeVisible ( closeButton );

    bandLabel.setFont ( pfs::Fonts::getBold ( 14.0f ) );
    bandLabel.setColour ( juce::Label::textColourId, ColourPalette::textBright );
    bandLabel.setJustificationType ( juce::Justification::centredLeft );
    addAndMakeVisible ( bandLabel );

    // The bands' own keys (Delete, arrows) stay with the graph
    for ( auto* child : getChildren() )
        if ( auto* button = dynamic_cast<juce::Button*> ( child ) )
            button->setWantsKeyboardFocus ( false );

    setVisible ( false );
}

BandControlPanel::~BandControlPanel() = default;

juce::Rectangle<int> BandControlPanel::calculatePopupBounds ( juce::Rectangle<int> area ) const
{
    const int w = juce::jmin ( Constants::kPopupPanelWidth, area.getWidth() - 8 );
    const int h = Constants::kPopupPanelHeight;
    return { area.getX() + ( area.getWidth() - w ) / 2, area.getBottom() - h - Constants::kPopupPanelBottomMargin, w, h };
}

//==============================================================================

ParamSlider::Parameters BandControlPanel::parametersFor ( const juce::String& suffix ) const
{
    ParamSlider::Parameters result;
    if ( primarySlot < 0 )
        return result;
    auto& apvts = processor.getAPVTS();
    result.push_back ( apvts.getParameter ( ParameterIDs::bandParam ( primarySlot, suffix ) ) );
    for ( int slot = 0; slot < Constants::kMaxBands; ++slot )
        if ( slot != primarySlot && ( slotMask >> slot & 1 ) != 0 )
            result.push_back ( apvts.getParameter ( ParameterIDs::bandParam ( slot, suffix ) ) );
    return result;
}

void BandControlPanel::setBands ( int primary, int mask )
{
    if ( primary >= 0 )
    {
        juce::String name = "Band " + juce::String ( processor.getBandManager().getPositionOfSlot ( primary ) + 1 );
        if ( const int others = juce::countNumberOfBits ( static_cast<juce::uint32> ( mask & ~( 1 << primary ) ) ); others > 0 )
            name << " +" << others;
        bandLabel.setText ( name, juce::dontSendNotification );
    }
    if ( primary == primarySlot && mask == slotMask )
        return;
    primarySlot = primary;
    slotMask = mask;
    attachAll();
    repaint();
}

void BandControlPanel::attachAll()
{
    for ( auto* knob : knobs )
        knob->slider.attach ( parametersFor ( knob->suffix ) );
    for ( auto& [button, suffix] : buttons )
        button->attach ( parametersFor ( suffix ) );
    triggerRange.attach ( parametersFor ( BandID::scFreqLo ), parametersFor ( BandID::scFreqHi ) );

    linkAttachment.reset();
    focusAttachment.reset();
    triggerAttachment.reset();
    if ( primarySlot < 0 )
        return;

    auto& apvts = processor.getAPVTS();
    const auto id = [this] ( const juce::String& suffix ) { return ParameterIDs::bandParam ( primarySlot, suffix ); };
    linkAttachment    = std::make_unique<juce::ParameterAttachment> ( *apvts.getParameter ( id ( BandID::stereoLink ) ), [this] ( float ) { updateStereoLink(); } );
    focusAttachment   = std::make_unique<juce::ParameterAttachment> ( *apvts.getParameter ( id ( BandID::msFocus ) ), [this] ( float ) { updateStereoLink(); } );
    triggerAttachment = std::make_unique<juce::ParameterAttachment> ( *apvts.getParameter ( id ( BandID::scMode ) ), [this] ( float ) { updateTriggerRange(); } );
    updateStereoLink();
    updateTriggerRange();
}

float BandControlPanel::valueOf ( const juce::String& suffix ) const
{
    // Attachments may call before the APVTS has updated its raw values
    const auto* param = processor.getAPVTS().getParameter ( ParameterIDs::bandParam ( primarySlot, suffix ) );
    return param->convertFrom0to1 ( param->getValue() );
}

void BandControlPanel::updateStereoLink()
{
    const float link = valueOf ( BandID::stereoLink ), focus = valueOf ( BandID::msFocus );
    if ( std::abs ( focus ) > 0.05f )
        sideSelected = focus > 0.0f;
    if ( ! stereoLink.isMouseButtonDown() )
        stereoLink.setValue ( std::abs ( focus ) > 0.05f ? 100.0f + std::abs ( focus ) : link, juce::dontSendNotification );
    stereoLink.updateText();
    focusButton.setButtonText ( sideSelected ? "SIDE" : "MID" );
    focusButton.setToggleState ( std::abs ( focus ) > 0.05f, juce::dontSendNotification );
}

void BandControlPanel::updateTriggerRange()
{
    triggerRange.setEnabled ( valueOf ( BandID::scMode ) > 0.5f );
    triggerRange.repaint();
}

void BandControlPanel::showPresetMenu()
{
    if ( primarySlot < 0 )
        return;
    auto& presets = processor.getPresetManager();
    juce::Component::SafePointer<BandControlPanel> safe ( this );
    const auto names = presets.getBandPresets();

    juce::PopupMenu menu, remove;
    menu.addSectionHeader ( "Settings for a band" );
    for ( const auto& name : names )
    {
        menu.addItem ( name, [safe, name]
        {
            if ( safe != nullptr )
                safe->undo.performAsOneStep ( [&]
                {
                    for ( int slot = 0; slot < Constants::kMaxBands; ++slot )
                        if ( ( safe->slotMask >> slot & 1 ) != 0 )
                            safe->processor.getPresetManager().applyBandPreset ( slot, name );
                } );
        } );
        remove.addItem ( name, [safe, name] { if ( safe != nullptr ) safe->processor.getPresetManager().deleteBandPreset ( name ); } );
    }
    if ( names.isEmpty() )
        menu.addItem ( "None saved yet", false, false, nullptr );
    menu.addSeparator();
    menu.addItem ( "Save as...", [safe]
    {
        if ( safe == nullptr )
            return;
        auto* window = new juce::AlertWindow ( "Save band preset", "Name:", juce::MessageBoxIconType::NoIcon );
        window->addTextEditor ( "name", "" );
        window->addButton ( "Save", 1, juce::KeyPress ( juce::KeyPress::returnKey ) );
        window->addButton ( "Cancel", 0, juce::KeyPress ( juce::KeyPress::escapeKey ) );
        window->enterModalState ( true, juce::ModalCallbackFunction::create ( [safe, window] ( int result )
        {
            const auto name = window->getTextEditorContents ( "name" ).trim();
            if ( result == 1 && name.isNotEmpty() && safe != nullptr && safe->primarySlot >= 0 )
                safe->processor.getPresetManager().saveBandPreset ( safe->primarySlot, name );
        } ), true );
    } );
    menu.addItem ( "Use for new bands", [safe]
    {
        if ( safe != nullptr && safe->primarySlot >= 0 )
            safe->processor.getPresetManager().saveBandPreset ( safe->primarySlot, PresetManager::kDefaultBandPreset );
    } );
    menu.addSubMenu ( "Delete", remove, ! names.isEmpty() );
    menu.showMenuAsync ( juce::PopupMenu::Options().withTargetComponent ( &presetButton ) );
}

//==============================================================================
// Paint
//==============================================================================

void BandControlPanel::paint ( juce::Graphics& g )
{
    const auto sb = getLocalBounds().toFloat().reduced ( 2.0f );   // shadow-inset bounds
    const float cr = static_cast<float> ( Constants::kPopupCornerRadius );
    const auto header = sb.withHeight ( static_cast<float> ( Constants::kPopupHeaderHeight ) );
    const auto sliders = sb.withTop ( header.getBottom() + 2.0f + static_cast<float> ( kKnobRowHeight ) + 6.0f );

    juce::DropShadow shadow ( ColourPalette::overlayShadow, 8, { 0, 4 } );
    shadow.drawForRectangle ( g, sb.toNearestInt() );

    juce::Path clip;
    clip.addRoundedRectangle ( sb, cr );
    g.saveState();
    g.reduceClipRegion ( clip );

    g.setColour ( ColourPalette::overlayBackground );
    g.fillRect ( sb );
    g.setColour ( ColourPalette::overlayBackground.darker ( 0.35f ) );
    g.fillRect ( header );
    g.setColour ( ColourPalette::overlayBackground.darker ( 0.25f ) );
    g.fillRect ( sliders );

    // Bevels between the rows: a dark line, then a light one
    for ( float y : { header.getBottom(), sliders.getY() } )
    {
        g.setColour ( ColourPalette::bevelDark );
        g.fillRect ( sb.getX(), y, sb.getWidth(), 1.0f );
        g.setColour ( ColourPalette::bevelLight );
        g.fillRect ( sb.getX(), y + 1.0f, sb.getWidth(), 1.0f );
    }

    g.setColour ( primarySlot >= 0 ? bandColours[primarySlot] : ColourPalette::textDim );
    g.fillRect ( sb.withHeight ( 3.0f ) );
    g.restoreState();

    g.setColour ( ColourPalette::overlayBorder );
    g.drawRoundedRectangle ( sb, cr, 1.0f );
}

//==============================================================================
// Layout: header, knobs, sliders, trigger
//==============================================================================

void BandControlPanel::resized()
{
    auto bounds = getLocalBounds().reduced ( 2 );  // match shadow inset

    auto header = bounds.removeFromTop ( Constants::kPopupHeaderHeight ).reduced ( 10, 4 );
    bandLabel.setBounds ( header.removeFromLeft ( 82 ) );
    presetButton.setBounds ( header.removeFromLeft ( 56 ) );
    const auto fromRight = [&header] ( juce::Component& c, int width )
    {
        c.setBounds ( header.removeFromRight ( width ) );
        header.removeFromRight ( 4 );
    };
    fromRight ( closeButton, 28 );
    fromRight ( deleteButton, 56 );
    fromRight ( listenButton, 56 );
    fromRight ( enableButton, 36 );
    fromRight ( modeButton, 60 );
    fromRight ( autoGainButton, 44 );

    bounds.removeFromTop ( 2 );
    auto row = bounds.removeFromTop ( kKnobRowHeight ).reduced ( 8, 0 );
    const int knobWidth = row.getWidth() / 6;
    for ( auto* knob : { &threshold, &range, &attack, &release, &output, &balance } )
    {
        auto cell = row.removeFromLeft ( knobWidth );
        knob->label.setBounds ( cell.removeFromTop ( 14 ) );
        knob->slider.setBounds ( cell );
    }

    bounds.removeFromTop ( 12 );
    row = bounds.removeFromTop ( kSliderRowHeight ).reduced ( 8, 0 );
    focusButton.setBounds ( row.removeFromRight ( 40 ) );
    row.removeFromRight ( 4 );
    const int cellWidth = row.getWidth() / 4;
    const auto place = [&] ( juce::Slider& slider, juce::Label& label )
    {
        auto cell = row.removeFromLeft ( cellWidth );
        label.setBounds ( cell.removeFromLeft ( 38 ) );
        slider.setBounds ( cell );
    };
    for ( auto* knob : { &ratio, &knee, &lookahead } )
        place ( knob->slider, knob->label );
    place ( stereoLink, stereoLinkLabel );

    bounds.removeFromTop ( 8 );
    row = bounds.removeFromTop ( kTriggerRowHeight ).reduced ( 10, 0 );
    stereoModeButton.setBounds ( row.removeFromRight ( 40 ) );
    row.removeFromRight ( 4 );
    adaptiveButton.setBounds ( row.removeFromRight ( 68 ) );
    row.removeFromRight ( 8 );
    externalButton.setBounds ( row.removeFromLeft ( 40 ) );
    row.removeFromLeft ( 4 );
    triggerButton.setBounds ( row.removeFromLeft ( 48 ) );
    row.removeFromLeft ( 4 );
    triggerRange.setBounds ( row );
}
