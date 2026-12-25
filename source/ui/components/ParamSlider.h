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

#include <juce_audio_processors/juce_audio_processors.h>
#include <pfs_core/pfs_core.h>
#include "../LookAndFeel/ColourPalette.h"
#include "../../midi/MIDILearnManager.h"
#include "../../parameters/ParameterUndo.h"
#include <functional>
#include <map>
#include <memory>
#include <vector>

/**
 * A slider or knob that edits one parameter, or that parameter of several bands
 * at once. A drag or a turn of the wheel is one undo step.
 *
 *   drag / wheel      change                Shift    fine
 *   double-click      type a value          Cmd/Ctrl-click   back to the default
 *   Alt-drag          also moves the linked slider the opposite way
 *   right-click       menu, with MIDI learn
 *
 * While dragging, the other bands move by the same amount; a typed value or a
 * reset goes to all of them.
 */
class ParamSlider : public juce::Slider,
                    private juce::Timer
{
public:
    using Parameters = std::vector<juce::RangedAudioParameter*>;

    ParamSlider ( ParameterUndo& u, MIDILearnManager& m ) : undo ( u ), midiLearn ( m )
    {
        setScrollWheelEnabled ( true );
        setSliderSnapsToMousePosition ( false );
        textFromValueFunction = [] ( double v ) { return pfs::ValueText::fixed ( static_cast<float> ( v ), 1 ); };
    }

    ~ParamSlider() override { finishStep(); }

    /** The first one is shown, the others follow. Empty: detached. */
    void attach ( Parameters params )
    {
        finishStep();
        attachment.reset();
        parameters = std::move ( params );
        if ( parameters.empty() )
            return;

        const auto range = parameters[0]->getNormalisableRange();
        setNormalisableRange ( { range.start, range.end,
                                 [range] ( double, double, double v ) { return static_cast<double> ( range.convertFrom0to1 ( static_cast<float> ( juce::jlimit ( 0.0, 1.0, v ) ) ) ); },
                                 [range] ( double, double, double v ) { return static_cast<double> ( range.convertTo0to1 ( range.getRange().clipValue ( static_cast<float> ( v ) ) ) ); },
                                 [range] ( double, double, double v ) { return static_cast<double> ( range.snapToLegalValue ( static_cast<float> ( v ) ) ); } } );
        attachment = std::make_unique<juce::ParameterAttachment> ( *parameters[0], [this] ( float v ) { setValue ( v, juce::dontSendNotification ); } );
        attachment->sendInitialUpdate();
        updateText();
    }

    /** Alt-drag moves `other` by as many units in the opposite direction. */
    void linkInReverse ( ParamSlider& other ) { linked = &other; }

    void resetToDefault()
    {
        if ( ! parameters.empty() )
            setValue ( parameters[0]->convertFrom0to1 ( parameters[0]->getDefaultValue() ), juce::sendNotificationSync );
    }

    //==========================================================================
    void mouseDown ( const juce::MouseEvent& e ) override
    {
        pressed = false;
        if ( parameters.empty() || ! isEnabled() )
            return;
        if ( e.mods.isPopupMenu() )
            showMenu();
        else if ( e.mods.isCommandDown() || e.mods.isCtrlDown() )
            resetToDefault();
        else
        {
            pressed = true;
            startStep();
            reverse = e.mods.isAltDown() && linked != nullptr;
            // Relative and Shift-fine both ways: at the pace of a 250 px turn or
            // the length of the bar
            pixels = isRotary() ? 250.0 : juce::jmax ( 60.0, static_cast<double> ( getWidth() ) );
            lastPosition = e.position;
            proportion = valueToProportionOfLength ( getValue() );
        }
    }

    void mouseDrag ( const juce::MouseEvent& e ) override
    {
        if ( ! pressed )
            return;
        const auto moved = e.position - lastPosition;
        lastPosition = e.position;
        const double distance = isRotary() ? moved.x - moved.y : moved.x;
        proportion = juce::jlimit ( 0.0, 1.0, proportion + distance / pixels * ( e.mods.isShiftDown() ? 0.15 : 1.0 ) );
        setValue ( proportionOfLengthToValue ( proportion ), juce::sendNotificationSync );
    }

    void mouseUp ( const juce::MouseEvent& ) override
    {
        if ( pressed )
            finishStep();
        pressed = reverse = false;
    }

    void mouseDoubleClick ( const juce::MouseEvent& ) override
    {
        if ( isEnabled() )
            showTextBox();
    }

    void mouseWheelMove ( const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel ) override
    {
        if ( parameters.empty() || pressed || ! isEnabled() )
            return;
        if ( ! stepOpen )
            startStep();
        startTimer ( 400 );      // turning on belongs to the same undo step
        const float amount = ( std::abs ( wheel.deltaY ) > std::abs ( wheel.deltaX ) ? wheel.deltaY : -wheel.deltaX ) * ( wheel.isReversed ? -1.0f : 1.0f );
        proportion = juce::jlimit ( 0.0, 1.0, proportion + 0.15 * amount * ( e.mods.isShiftDown() ? 0.15 : 1.0 ) );
        setValue ( proportionOfLengthToValue ( proportion ), juce::sendNotificationSync );
    }

    void valueChanged() override
    {
        if ( parameters.empty() )
            return;
        if ( ! stepOpen )
        {
            // Typed or reset
            undo.performAsOneStep ( [this]
            {
                for ( auto* p : parameters )
                    undo.write ( *p, p->convertTo0to1 ( static_cast<float> ( getValue() ) ) );
            } );
            return;
        }

        const float now = parameters[0]->convertTo0to1 ( static_cast<float> ( getValue() ) );
        undo.write ( *parameters[0], now );
        for ( size_t i = 1; i < parameters.size(); ++i )
            undo.write ( *parameters[i], juce::jlimit ( 0.0f, 1.0f, start[i] + now - start[0] ) );

        if ( reverse )
            for ( size_t i = 0; i < linked->parameters.size() && i < parameters.size(); ++i )
            {
                auto* other = linked->parameters[i];
                const auto& range = other->getNormalisableRange();
                const float moved = parameters[i]->convertFrom0to1 ( parameters[i]->getValue() ) - parameters[i]->convertFrom0to1 ( start[i] );
                undo.write ( *other, other->convertTo0to1 ( juce::jlimit ( range.start, range.end, linkedStart[i] - moved ) ) );
            }
    }

private:
    void startStep()
    {
        finishStep();
        undo.beginStep();
        stepOpen = true;
        proportion = valueToProportionOfLength ( getValue() );
        start.clear();
        linkedStart.clear();
        for ( auto* p : parameters )
            start.push_back ( p->getValue() );
        if ( linked != nullptr )
            for ( auto* p : linked->parameters )
                linkedStart.push_back ( p->convertFrom0to1 ( p->getValue() ) );
    }

    void finishStep()
    {
        stopTimer();
        if ( stepOpen )
            undo.endStep();
        stepOpen = false;
    }

    void timerCallback() override { finishStep(); }

    void showMenu()
    {
        const auto id = parameters[0]->getParameterID();
        const bool learning = midiLearn.getLearningParamID() == id;
        int mapped = -1;
        for ( const auto& [cc, parameter] : midiLearn.getAllMappings() )
            if ( parameter == id )
                mapped = cc;

        juce::Component::SafePointer<ParamSlider> safe ( this );
        juce::PopupMenu menu;
        menu.addSectionHeader ( parameters[0]->getName ( 40 ) );
        menu.addItem ( "Type a value", [safe] { if ( safe != nullptr ) safe->showTextBox(); } );
        menu.addItem ( "Reset to default", [safe] { if ( safe != nullptr ) safe->resetToDefault(); } );
        menu.addSeparator();
        menu.addItem ( learning ? "Cancel MIDI learn" : "MIDI learn: move a control next", [safe, id, learning]
        {
            if ( safe == nullptr )
                return;
            if ( learning )
                safe->midiLearn.stopLearning();
            else
                safe->midiLearn.startLearning ( id );
        } );
        if ( mapped >= 0 )
            menu.addItem ( "Forget CC " + juce::String ( mapped ), [safe, mapped] { if ( safe != nullptr ) safe->midiLearn.removeCC ( mapped ); } );
        menu.showMenuAsync ( juce::PopupMenu::Options().withMousePosition() );
    }

    ParameterUndo& undo;
    MIDILearnManager& midiLearn;
    Parameters parameters;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    ParamSlider* linked = nullptr;

    bool pressed = false, reverse = false, stepOpen = false;
    juce::Point<float> lastPosition;
    double proportion = 0.0, pixels = 250.0;
    std::vector<float> start, linkedStart;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR ( ParamSlider )
};
