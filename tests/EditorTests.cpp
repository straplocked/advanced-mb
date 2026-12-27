/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "PluginEditor.h"
#include "ui/components/MultibandDisplay.h"
#include "ui/components/ParamSlider.h"
#include "utils/FrequencyUtils.h"
#include <juce_core/juce_core.h>

namespace BP = ParameterIDs::Band;

namespace
{
    constexpr int kWidth = 1000, kHeight = 600;
    const auto kLeft = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    // Cmd on macOS, where Ctrl-click is a right-click; Ctrl elsewhere
    const auto kCtrl = kLeft.withFlags (juce::ModifierKeys::commandModifier);
    const auto kAlt = kLeft.withFlags (juce::ModifierKeys::altModifier);

    juce::MouseEvent event (juce::Component& c, juce::Point<float> at, juce::Point<float> down, juce::ModifierKeys mods)
    {
        const auto now = juce::Time::getCurrentTime();
        return { juce::Desktop::getInstance().getMainMouseSource(), at, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                 &c, &c, now, down, now, 1, at != down };
    }

    void drag (juce::Component& c, juce::Point<float> from, juce::Point<float> to, juce::ModifierKeys mods = kLeft)
    {
        c.mouseMove (event (c, from, from, {}));
        c.mouseDown (event (c, from, from, mods));
        for (int i = 1; i <= 10 && from != to; ++i)
            c.mouseDrag (event (c, from + (to - from) * (0.1f * (float) i), from, mods));
        c.mouseUp (event (c, to, from, mods));
    }

    void click (juce::Component& c, juce::Point<float> at, juce::ModifierKeys mods = kLeft) { drag (c, at, at, mods); }

    float x (float hz) { return MathUtils::frequencyToNormalized (hz) * (float) kWidth; }
    // Two rows with nothing but the band's background
    constexpr float kEmptyY = 560.0f;

    float get (AdvancedMBProcessor& p, int slot, const juce::String& suffix)
    {
        return p.getAPVTS().getRawParameterValue (ParameterIDs::bandParam (slot, suffix))->load();
    }
}

class EditorTests : public juce::UnitTest
{
public:
    EditorTests() : juce::UnitTest ("Graph and panel", "AdvancedMB") {}

    /** A graph with bands around 100 Hz (slot 0), 1 kHz (1) and 8 kHz (2). */
    struct Graph
    {
        Graph()
        {
            for (float hz : { 100.0f, 1000.0f, 8000.0f })
                p.getBandManager().addBand (hz);
            p.getUndoManager().clearUndoHistory();
            display.setBounds (0, 0, kWidth, kHeight);
        }
        juce::Point<float> dot (int slot)
        {
            const float gain = get (p, slot, BP::outputGain);
            return { x (std::sqrt (get (p, slot, BP::loFreq) * get (p, slot, BP::hiFreq))), MathUtils::gainToY (gain, (float) kHeight, -36.0f, 36.0f) };
        }
        AdvancedMBProcessor p;
        MultibandDisplay display { p };
    };

    void runTest() override
    {
        beginTest ("Click an empty place for a band, click a band to select it");
        {
            Graph g;
            click (g.display, { x (3000.0f), kEmptyY });
            expectEquals (g.p.getBandManager().getNumActiveBands(), 4);
            expectEquals (g.display.getPrimarySlot(), 3);
            click (g.display, { x (1000.0f) + 20.0f, kEmptyY });
            expectEquals (g.display.getSelectedSlots(), 2);
            click (g.display, { x (100.0f) + 20.0f, kEmptyY }, kCtrl);
            expectEquals (g.display.getSelectedSlots(), 3);
            click (g.display, g.dot (2), kCtrl);
            expectEquals (g.display.getSelectedSlots(), 7);
            click (g.display, g.dot (2), kCtrl);
            expectEquals (g.display.getSelectedSlots(), 3);
            expectEquals (g.p.getBandManager().getNumActiveBands(), 4);
        }

        beginTest ("The panel follows its parameters");
        {
            Graph g;
            BandControlPanel panel (g.p);
            panel.setBands (1, 0b010);
            const auto set = [&] (const juce::String& id, float value)
            {
                auto* param = g.p.getAPVTS().getParameter (ParameterIDs::bandParam (1, id));
                param->setValueNotifyingHost (param->convertTo0to1 (value));
            };
            const auto child = [&] (const char* id) { return panel.findChildWithID (id); };
            auto* link = dynamic_cast<juce::Slider*> (child ("band.stereoLink"));
            expect (! child ("band.scRange")->isEnabled());
            set (BP::scMode, 1.0f);
            expect (child ("band.scRange")->isEnabled());
            set (BP::msFocus, 60.0f);
            expectWithinAbsoluteError ((float) link->getValue(), 160.0f, 0.1f);
            link->setValue (130.0, juce::sendNotificationSync);
            expectWithinAbsoluteError (get (g.p, 1, BP::msFocus), 30.0f, 0.1f);
            link->setValue (40.0, juce::sendNotificationSync);
            expectWithinAbsoluteError (get (g.p, 1, BP::msFocus), 0.0f, 0.1f);
            expectWithinAbsoluteError (get (g.p, 1, BP::stereoLink), 40.0f, 0.1f);
        }

        beginTest ("Dragging the dots of several bands is one undo step");
        {
            Graph g;
            g.display.setSelection (0b011, 0);
            drag (g.display, g.dot (0), g.dot (0).translated (0.0f, -50.0f));
            expectWithinAbsoluteError (get (g.p, 0, BP::outputGain), 6.0f, 0.2f);
            expectWithinAbsoluteError (get (g.p, 1, BP::outputGain), 6.0f, 0.2f);
            expectWithinAbsoluteError (get (g.p, 2, BP::outputGain), 0.0f, 0.001f);
            g.p.getUndoManager().undo();
            expectWithinAbsoluteError (get (g.p, 0, BP::outputGain), 0.0f, 0.001f);
            expectWithinAbsoluteError (get (g.p, 1, BP::outputGain), 0.0f, 0.001f);
            expect (! g.p.getUndoManager().canUndo());
        }

        beginTest ("Sideways moves, Cmd or Ctrl changes the width");
        {
            Graph g;
            const float lo = get (g.p, 1, BP::loFreq), hi = get (g.p, 1, BP::hiFreq);
            const auto octaves = [&] { return std::log2 (get (g.p, 1, BP::hiFreq) / get (g.p, 1, BP::loFreq)); };
            const float width = octaves();
            drag (g.display, g.dot (1), g.dot (1).translated (30.0f, 3.0f));
            expect (get (g.p, 1, BP::loFreq) > lo * 1.1f && get (g.p, 1, BP::hiFreq) > hi * 1.1f);
            expectWithinAbsoluteError (octaves(), width, 0.05f);
            expectWithinAbsoluteError (get (g.p, 1, BP::outputGain), 0.0f, 0.001f);
            drag (g.display, g.dot (1), g.dot (1).translated (0.0f, 30.0f), kCtrl);
            expect (octaves() < width - 0.1f);
        }

        beginTest ("Dragging over an empty place selects what is inside");
        {
            Graph g;
            drag (g.display, { x (300.0f), kEmptyY }, { x (19000.0f), 300.0f });
            expectEquals (g.display.getSelectedSlots(), 0b110);
            expectEquals (g.p.getBandManager().getNumActiveBands(), 3);
            expect (! g.p.getUndoManager().canUndo());
        }

        beginTest ("Edges, thresholds and ranges");
        {
            Graph g;
            const float edge = get (g.p, 1, BP::hiFreq);
            drag (g.display, { x (edge), 500.0f }, { x (edge) - 40.0f, 500.0f });
            expectWithinAbsoluteError (x (get (g.p, 1, BP::hiFreq)), x (edge) - 40.0f, 1.0f);

            auto* threshold = g.p.getAPVTS().getParameter (ParameterIDs::bandParam (1, BP::threshold));
            threshold->setValueNotifyingHost (threshold->convertTo0to1 (-30.0f));
            const float y = MathUtils::gainToY (-30.0f, (float) kHeight, Constants::kAnalyzerMinDB, Constants::kAnalyzerMaxDB);
            drag (g.display, { x (800.0f), y }, { x (800.0f), y + 60.0f });
            expect (get (g.p, 1, BP::threshold) < -35.0f);

            const float range = get (g.p, 1, BP::range);
            const auto shelf = [&] (const juce::String& edgeID)
            {
                return DynamicPhaseEQ::shelfDb (range, std::log2 (900.0f / get (g.p, 1, edgeID)), Constants::Slope24);
            };
            const float atMouse = MathUtils::gainToY (shelf (BP::loFreq) - shelf (BP::hiFreq), (float) kHeight, -36.0f, 36.0f);
            drag (g.display, { x (900.0f), atMouse }, { x (900.0f), atMouse - 80.0f });
            expect (std::abs (get (g.p, 1, BP::range) - range) > 5.0f, juce::String (range));
        }

        beginTest ("Solo and mute: click, Cmd-click for only this one");
        {
            Graph g;
            const auto button = [&] (int slot, float dx) { return juce::Point<float> (g.dot (slot).x + dx, 10.0f); };
            click (g.display, button (0, -8.0f));
            click (g.display, button (1, -8.0f));
            expect (get (g.p, 0, BP::solo) > 0.5f && get (g.p, 1, BP::solo) > 0.5f);
            click (g.display, button (2, -8.0f), kCtrl);
            expect (get (g.p, 0, BP::solo) < 0.5f && get (g.p, 1, BP::solo) < 0.5f && get (g.p, 2, BP::solo) > 0.5f);
            click (g.display, button (1, 8.0f));
            expect (get (g.p, 1, BP::mute) > 0.5f);
        }

        beginTest ("Keys");
        {
            Graph g;
            g.display.selectSlot (0);
            expect (g.display.keyPressed (juce::KeyPress (juce::KeyPress::tabKey)));
            expectEquals (g.display.getPrimarySlot(), 1);
            g.display.keyPressed (juce::KeyPress (juce::KeyPress::upKey));
            expectWithinAbsoluteError (get (g.p, 1, BP::outputGain), 0.5f, 0.01f);
            g.display.keyPressed (juce::KeyPress ('a', juce::ModifierKeys::commandModifier, 0));
            expectEquals (g.display.getSelectedSlots(), 0b111);
            g.display.keyPressed (juce::KeyPress (juce::KeyPress::deleteKey));
            expectEquals (g.p.getBandManager().getNumActiveBands(), 0);
            g.p.getUndoManager().undo();
            expectEquals (g.p.getBandManager().getNumActiveBands(), 3);
        }

        beginTest ("A slider for several bands");
        {
            Graph g;
            auto& state = g.p.getAPVTS();
            const auto param = [&] (int slot, const juce::String& id) { return state.getParameter (ParameterIDs::bandParam (slot, id)); };
            param (1, BP::outputGain)->setValueNotifyingHost (param (1, BP::outputGain)->convertTo0to1 (-10.0f));
            g.p.getUndoManager().clearUndoHistory();

            ParamSlider gain (g.p.getParameterUndo(), g.p.getMIDILearnManager()), balance (g.p.getParameterUndo(), g.p.getMIDILearnManager());
            gain.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            gain.setBounds (0, 0, 60, 60);
            gain.attach ({ param (0, BP::outputGain), param (1, BP::outputGain) });
            balance.attach ({ param (0, BP::msBalance), param (1, BP::msBalance) });
            gain.linkInReverse (balance);

            // 25 of 250 pixels are a tenth of 60 dB
            drag (gain, { 30.0f, 30.0f }, { 30.0f, 5.0f });
            expectWithinAbsoluteError (get (g.p, 0, BP::outputGain), 6.0f, 0.15f);
            expectWithinAbsoluteError (get (g.p, 1, BP::outputGain), -4.0f, 0.15f);
            g.p.getUndoManager().undo();
            expectWithinAbsoluteError (get (g.p, 0, BP::outputGain), 0.0f, 0.001f);
            expectWithinAbsoluteError (get (g.p, 1, BP::outputGain), -10.0f, 0.01f);

            drag (gain, { 30.0f, 30.0f }, { 30.0f, 5.0f }, kAlt);
            expectWithinAbsoluteError (get (g.p, 0, BP::msBalance), -6.0f, 0.15f);
            expectWithinAbsoluteError (get (g.p, 1, BP::msBalance), -6.0f, 0.15f);

            click (gain, { 30.0f, 30.0f }, kCtrl);
            expectWithinAbsoluteError (get (g.p, 0, BP::outputGain), 0.0f, 0.001f);
            expectWithinAbsoluteError (get (g.p, 1, BP::outputGain), 0.0f, 0.001f);
        }

        beginTest ("Typed frequencies");
        {
            const auto is = [this] (const char* text, float hz)
            {
                const auto parsed = FrequencyUtils::parseFrequency (text, 200.0f);
                expect (parsed.has_value(), text);
                expectWithinAbsoluteError (parsed.value_or (0.0f), hz, hz * 0.001f, text);
            };
            is ("250", 250.0f);     is ("1.2k", 1200.0f);   is ("3 kHz", 3000.0f);
            is ("A4", 440.0f);      is ("a#3", 233.08f);    is ("Bb3", 233.08f);
            is ("C4+100", 277.18f); is ("2x", 400.0f);      is ("50%", 100.0f);
            expect (! FrequencyUtils::parseFrequency ("hello", 200.0f).has_value());
            expect (! FrequencyUtils::parseFrequency ("", 200.0f).has_value());
        }

        beginTest ("The window opens at its last size");
        {
            AdvancedMBProcessor p;
            { AdvancedMBEditor editor (p); editor.setSize (1300, 700); }
            juce::MemoryBlock session;
            p.getStateInformation (session);
            AdvancedMBProcessor q;
            q.setStateInformation (session.getData(), (int) session.getSize());
            AdvancedMBEditor editor (q);
            expectEquals (editor.getWidth(), 1300);
            expectEquals (editor.getHeight(), 700);
        }
    }
};

static EditorTests editorTests;
