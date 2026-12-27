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
#include <algorithm>
#include <functional>
#include <map>
#include <vector>

/**
 * Undo history that only contains user edits.
 *
 * The APVTS is created without an UndoManager, because APVTS records every
 * value change into it, including host automation playback and MIDI CC.
 * Instead, one undo step is recorded per edit gesture (begin/end, which only
 * the plugin's own controls send), per beginStep()/endStep() pair (a drag that
 * moves several parameters) and per performAsOneStep() (a preset load, adding a
 * band), as before/after values. Undo and redo set the parameters inside a
 * gesture so hosts can record them as automation.
 *
 * Message thread only; gestures from other threads are ignored.
 */
class ParameterUndo : private juce::AudioProcessorListener
{
public:
    ParameterUndo ( juce::AudioProcessor& p, juce::UndoManager& um )
        : processor ( p ), undoManager ( um )
    {
        processor.addListener ( this );
    }

    ~ParameterUndo() override { processor.removeListener ( this ); }

    /** Wraps the parameter changes of an undo or redo (optional). */
    std::function<void ( const std::function<void()>& )> aroundApply;

    /** Runs `change` and records every parameter it moved as one step. Inside
        another step it becomes part of that one. */
    void performAsOneStep ( const std::function<void()>& change )
    {
        if ( isStepOpen() )
        {
            change();
            return;
        }

        const auto before = snapshot();
        beginStep();
        change();
        closeGestures();
        depth = 0;
        startValues.clear();

        const auto after = snapshot();
        Values from, to;
        for ( size_t i = 0; i < before.size(); ++i )
            if ( before[i] != after[i] )
            {
                from[static_cast<int> ( i )] = before[i];
                to[static_cast<int> ( i )] = after[i];
            }
        record ( std::move ( from ), std::move ( to ) );
    }

    /** Everything edited until endStep() becomes one step. May be nested. */
    void beginStep() { ++depth; }

    void endStep()
    {
        if ( depth != 1 )
        {
            depth = std::max ( 0, depth - 1 );
            return;
        }
        closeGestures();
        depth = 0;

        Values from, to;
        for ( const auto& [index, value] : startValues )
            if ( const float now = processor.getParameters()[index]->getValue(); now != value )
            {
                from[index] = value;
                to[index] = now;
            }
        startValues.clear();
        record ( std::move ( from ), std::move ( to ) );
    }

    bool isStepOpen() const { return depth > 0; }

    /** Sets a parameter as the user's edit. Inside a step its gesture stays
        open until the step ends; otherwise this is a step of its own. */
    void write ( juce::AudioProcessorParameter& param, float normalised )
    {
        const int index = param.getParameterIndex();
        if ( isStepOpen() )
        {
            if ( startValues.count ( index ) == 0 )
            {
                param.beginChangeGesture();     // our listener notes the start value
                openGestures.push_back ( index );
            }
            param.setValueNotifyingHost ( normalised );
            return;
        }
        param.beginChangeGesture();
        param.setValueNotifyingHost ( normalised );
        param.endChangeGesture();
    }

private:
    using Values = std::map<int, float>;    // by parameter index

    struct SetParameters : juce::UndoableAction
    {
        SetParameters ( ParameterUndo& o, Values from, Values to )
            : owner ( o ), before ( std::move ( from ) ), after ( std::move ( to ) ) {}

        bool perform() override { owner.apply ( after ); return true; }
        bool undo() override    { owner.apply ( before ); return true; }
        int getSizeInUnits() override { return static_cast<int> ( after.size() ); }

        ParameterUndo& owner;
        Values before, after;
    };

    std::vector<float> snapshot() const
    {
        std::vector<float> v;
        for ( auto* p : processor.getParameters() )
            v.push_back ( p->getValue() );
        return v;
    }

    void closeGestures()
    {
        for ( const int index : openGestures )
            processor.getParameters()[index]->endChangeGesture();
        openGestures.clear();
    }

    void record ( Values from, Values to )
    {
        if ( to.empty() )
            return;
        undoManager.beginNewTransaction();
        // perform() re-applies the "after" values, which are already current: no-op.
        undoManager.perform ( new SetParameters ( *this, std::move ( from ), std::move ( to ) ) );
    }

    void apply ( const Values& values )
    {
        const juce::ScopedValueSetter<bool> svs ( applying, true );
        const auto set = [&]
        {
            for ( const auto& [index, value] : values )
            {
                auto* p = processor.getParameters()[index];
                if ( p == nullptr || p->getValue() == value )
                    continue;
                p->beginChangeGesture();
                p->setValueNotifyingHost ( value );
                p->endChangeGesture();
            }
        };
        if ( aroundApply )
            aroundApply ( set );
        else
            set();
    }

    void audioProcessorParameterChanged ( juce::AudioProcessor*, int, float ) override {}
    void audioProcessorChanged ( juce::AudioProcessor*, const ChangeDetails& ) override {}

    void audioProcessorParameterChangeGestureBegin ( juce::AudioProcessor*, int index ) override
    {
        if ( ! applying && juce::MessageManager::existsAndIsCurrentThread() )
            startValues.emplace ( index, processor.getParameters()[index]->getValue() );
    }

    void audioProcessorParameterChangeGestureEnd ( juce::AudioProcessor*, int index ) override
    {
        if ( applying || isStepOpen() || ! juce::MessageManager::existsAndIsCurrentThread() )
            return;
        const auto start = startValues.find ( index );
        if ( start == startValues.end() )
            return;
        const float before = start->second;
        startValues.erase ( start );
        if ( const float now = processor.getParameters()[index]->getValue(); now != before )
            record ( { { index, before } }, { { index, now } } );
    }

    juce::AudioProcessor& processor;
    juce::UndoManager& undoManager;
    Values startValues;                 // of the parameters being edited
    std::vector<int> openGestures;      // opened by write() inside a step
    int depth = 0;
    bool applying = false;

    JUCE_DECLARE_NON_COPYABLE ( ParameterUndo )
};
