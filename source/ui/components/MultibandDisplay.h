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
#include "../../utils/Constants.h"
#include "../../parameters/MultibandParameterAttachment.h"
#include <pfs_core/pfs_core.h>
#include "../../dsp/BandManager.h"
#include <functional>
#include <map>
#include <memory>

class AdvancedMBProcessor;
class FFTProcessor;

/**
 * @brief The graph: spectrum, bands, thresholds and gain curves, and the mouse
 *        and keyboard editing of all of them.
 *
 * Bands can have gaps between them where audio passes through unprocessed.
 * Clicking a gap makes a band there. Several bands can be selected; edits then
 * apply to all of them. One of them is the primary one, which the control
 * panel shows.
 */
class MultibandDisplay : public juce::Component,
                         private juce::Timer
{
public:
    explicit MultibandDisplay ( AdvancedMBProcessor& p );
    ~MultibandDisplay() override;

    void setClashMonitor ( pfs::ClashMonitor* m ) { clashMonitor = m; }

    /** The clash picked in the side panel, or nullptr. */
    std::function<const pfs::ClashMonitor::Clash*()> getSelectedClash;

    //==========================================================================
    // Selection, by slot

    /** Called when the selection or the primary band changes. */
    std::function<void()> onSelectionChanged;

    int getPrimarySlot() const { return primarySlot; }
    int getSelectedSlots() const { return selectedSlots; }     // bit mask
    void selectSlot ( int slot );                               // -1: none
    void setSelection ( int slotMask, int primary );
    void deleteSelectedBands();

    /** Stops the spectrum until this is called with false. */
    void setFrozen ( bool shouldFreeze );
    bool isFrozen() const { return frozen; }

    void paint ( juce::Graphics& g ) override;
    void resized() override;

    void mouseDown ( const juce::MouseEvent& e ) override;
    void mouseDrag ( const juce::MouseEvent& e ) override;
    void mouseUp ( const juce::MouseEvent& e ) override;
    void mouseMove ( const juce::MouseEvent& e ) override;
    void mouseExit ( const juce::MouseEvent& e ) override;
    void mouseDoubleClick ( const juce::MouseEvent& e ) override;
    void mouseWheelMove ( const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel ) override;
    bool keyPressed ( const juce::KeyPress& key ) override;

    static inline const juce::Colour bandColours[Constants::kMaxBands] =
    {
        ColourPalette::band1, ColourPalette::band2, ColourPalette::band3,
        ColourPalette::band4, ColourPalette::band5, ColourPalette::band6
    };

private:
    void timerCallback() override; // 30 Hz refresh

    /** What is under the mouse. */
    enum class Target { none, gap, band, edge, dot, threshold, range, solo, mute, split, unsnap, slope, rangeMenu, scale };
    struct Hit
    {
        Target target = Target::none;
        int slot = -1;              // for an edge: of the band whose right (or only) edge it is
        bool leftEdge = false;
        bool operator== ( const Hit& ) const = default;
    };
    Hit hitTest ( juce::Point<float> pos ) const;

    enum class Drag { none, edge, dot, width, threshold, range, marquee, scale, solo, mute, gap, spectrum };

    // Coordinates -------------------------------------------------------------
    float frequencyToX ( float freq ) const;
    float xToFrequency ( float x ) const;
    float dbToY ( float dB ) const;
    float yToDb ( float y ) const;
    /** Spectrum levels and thresholds are dBFS and have their own, fixed axis. */
    float levelToY ( float dBFS ) const;
    float yToLevel ( float y ) const;
    juce::Rectangle<float> spectrumArea() const;

    // Values --------------------------------------------------------------------
    void refresh();
    const Band* findBand ( int slot ) const;
    int positionOf ( int slot ) const;
    bool isShared ( size_t leftPosition ) const;
    /** Gain in dB at a frequency of a band that has gainDb in the middle. */
    static float curveDb ( const Band& band, float gainDb, float freq );
    float staticGainDb ( int slot ) const;      // output level plus automatic make-up
    juce::Point<float> dotOf ( const Band& band ) const;
    /** Adds a band's gain curve; backwards, it goes on from where the path is. */
    void addCurve ( juce::Path& path, const Band& band, float gainDb, bool forwards ) const;

    // Painting, back to front ---------------------------------------------------
    void drawGrid ( juce::Graphics& g );
    void drawBandRegions ( juce::Graphics& g );
    void drawSpectrum ( juce::Graphics& g );
    void drawClashes ( juce::Graphics& g );
    void drawThresholds ( juce::Graphics& g );
    void drawBandCurves ( juce::Graphics& g );
    void drawOutputCurve ( juce::Graphics& g );
    void drawEdges ( juce::Graphics& g );
    void drawTriggerRange ( juce::Graphics& g );
    void drawDots ( juce::Graphics& g );
    void drawBandButtons ( juce::Graphics& g );
    void drawEdgeButtons ( juce::Graphics& g );
    void drawHoverPreview ( juce::Graphics& g );
    void drawAxisLabels ( juce::Graphics& g );
    void drawTooltip ( juce::Graphics& g );

    struct BandButtons { juce::Rectangle<float> solo, mute; };
    std::optional<BandButtons> buttonsOf ( const Band& band ) const;
    struct EdgeButtons { juce::Rectangle<float> split, unsnap, slope, all; bool shared = false; };
    std::optional<EdgeButtons> buttonsOf ( const Hit& edge ) const;
    juce::Rectangle<float> rangeButtonArea() const;

    // Editing -------------------------------------------------------------------
    void beginDrag ( Drag type );
    void endDrag();
    /** Moves a parameter of all selected bands by the same amount from where
        they were when the drag began. */
    void shiftSelected ( const juce::String& suffix, float amount );
    void setSelected ( const juce::String& suffix, float value );
    void toggleListening ( const juce::String& suffix, int slot, bool exclusive );
    void changeWidth ( const std::vector<Band>& from, float octaves );
    void createBand ( float freq );
    void zoom ( float factor, float aroundX );
    void setView ( double lo, double hi );
    void nudgeSelected ( float dB, float octaves );

    void showBandMenu ( int slot );
    void showSlopeMenu ( const Hit& edge );
    void showRangeMenu();
    void updateCursor();
    void updateDisplayRange();

    /** A text box over the graph. */
    void typeValue ( juce::Point<float> where, const juce::String& text, std::function<void ( const juce::String& )> apply );
    void typeFor ( const Hit& hit, juce::Point<float> where );
    void typeFrequency ( int slot );
    void closeEditor();

    std::optional<std::pair<float, float>> newBandAt ( float freq ) const;

    // Data ------------------------------------------------------------------------
    AdvancedMBProcessor& processor;
    BandManager& bandManager;
    pfs::ClashMonitor* clashMonitor = nullptr;

    std::vector<Band> bands;                    // as of the last refresh()
    MultibandParameters params;

    int selectedSlots = 0;
    int primarySlot = -1;

    Hit hover;
    juce::Point<float> mousePos;
    bool mouseInside = false;

    Drag drag = Drag::none;
    Hit dragHit;
    std::vector<Band> dragStart;
    std::map<juce::String, float> dragStartValues;
    juce::uint32 dragStartTime = 0;
    bool axisChosen = false, horizontal = false;
    bool stepOpen = false;                      // an undo step
    juce::uint32 wheelStepEnds = 0;
    double dragViewLo = 0.0, dragViewHi = 1.0;
    int marqueeBase = 0;
    bool wasSelected = false;                   // the band under the mouse, before the click
    juce::String tooltip;

    double viewLo = 0.0, viewHi = 1.0;          // visible part of 20 Hz .. 20 kHz, log-scaled
    float extentDb = 36.0f;                     // the gain axis goes from -extent to +extent

    std::array<juce::Rectangle<float>, Constants::kMaxBands> thresholdLabels {};    // by slot, from the last paint
    std::unique_ptr<juce::TextEditor> editor;

    // Smoothed per slot
    std::array<float, Constants::kMaxBands> smoothedGR {}, smoothedLevel {};
    static constexpr float kLevelFloorDB = -100.0f;

    // Spectrum
    static constexpr int kSpectrumPoints = 512;
    pfs::SpectrumVisualiser visualiserPre, visualiserPost, visualiserSidechain;
    std::vector<float> spectrumFrequencies, spectrumScratch;
    bool frozen = false, spectrumHeld = false;
    void updateSpectrum();
    void feedSpectrum ( FFTProcessor& fft, pfs::SpectrumVisualiser& vis, bool show );
    void updateFrozen();

    struct LabelCache { juce::String text; int width = 0; };
    std::array<LabelCache, Constants::kMaxBands> thresholdLabelCache;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR ( MultibandDisplay )
};
