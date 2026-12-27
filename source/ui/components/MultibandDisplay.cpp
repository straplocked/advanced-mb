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

#include "MultibandDisplay.h"
#include "../../PluginProcessor.h"
#include "../../dsp/DynamicPhaseEQ.h"
#include "../../dsp/GainComputer.h"
#include "../../utils/FrequencyUtils.h"
#include "../../parameters/ParameterIDs.h"

namespace BandID = ParameterIDs::Band;

namespace
{
    constexpr float kEdgeHitDistance = 7.0f;
    constexpr float kDotRadius = 7.0f;
    constexpr float kButtonWidth = 16.0f, kButtonHeight = 14.0f;
    constexpr float kButtonTop = 4.0f;
    constexpr float kEdgeButtonTop = 42.0f;
    constexpr float kScaleHeight = 16.0f;           // the frequency labels at the bottom
    constexpr juce::uint32 kHoldMs = 400;

    const juce::Colour liveCurveColour { 0xffffd54a };

    const char* const slopeNames[] = { "6", "12", "18", "24", "36", "48" };

    /** Dashed horizontal or vertical line in one fill call. Graphics::drawDashedLine
     *  issues one stroked line per dash, which on macOS costs per call. */
    void fillDashedLine ( juce::Graphics& g, juce::Line<float> line, float dash, float gap, float thickness )
    {
        juce::RectangleList<float> rects;
        const bool vertical = std::abs ( line.getStartX() - line.getEndX() ) < 0.01f;
        const float start = vertical ? std::min ( line.getStartY(), line.getEndY() ) : std::min ( line.getStartX(), line.getEndX() );
        const float end   = vertical ? std::max ( line.getStartY(), line.getEndY() ) : std::max ( line.getStartX(), line.getEndX() );
        const float across = ( vertical ? line.getStartX() : line.getStartY() ) - thickness * 0.5f;

        for ( float p = start; p < end; p += dash + gap )
        {
            const float len = std::min ( dash, end - p );
            rects.addWithoutMerging ( vertical ? juce::Rectangle<float> ( across, p, thickness, len )
                                               : juce::Rectangle<float> ( p, across, len, thickness ) );
        }

        g.fillRectList ( rects );
    }

    juce::String signedDb ( float dB )
    {
        return ( dB >= 0.05f ? "+" : "" ) + pfs::ValueText::fixed ( dB, 1 ) + " dB";
    }

    float centreOf ( const Band& band ) { return std::sqrt ( band.leftFreqHz * band.rightFreqHz ); }
}

//==============================================================================
MultibandDisplay::MultibandDisplay ( AdvancedMBProcessor& p )
    : processor ( p ),
      bandManager ( p.getBandManager() )
{
    setOpaque ( true );
    setWantsKeyboardFocus ( true );
    smoothedLevel.fill ( kLevelFloorDB );

    spectrumFrequencies.resize ( kSpectrumPoints );
    for ( int i = 0; i < kSpectrumPoints; ++i )
        spectrumFrequencies[static_cast<size_t> ( i )] =
            MathUtils::normalizedToFrequency ( static_cast<float> ( i ) / static_cast<float> ( kSpectrumPoints - 1 ) );

    for ( auto* vis : { &visualiserPre, &visualiserPost, &visualiserSidechain } )
        vis->prepare ( kSpectrumPoints, Constants::kAnalyzerMinDB, Constants::kAnalyzerMaxDB );

    refresh();
    startTimerHz ( Constants::kUITimerHz );
}

MultibandDisplay::~MultibandDisplay()
{
    endDrag();
}

void MultibandDisplay::refresh()
{
    bands = bandManager.getActiveBands();
    params = processor.getParameterAttachment().getCurrentParameters();
}

const Band* MultibandDisplay::findBand ( int slot ) const
{
    for ( const auto& band : bands )
        if ( band.slotIndex == slot )
            return &band;
    return nullptr;
}

int MultibandDisplay::positionOf ( int slot ) const
{
    for ( size_t i = 0; i < bands.size(); ++i )
        if ( bands[i].slotIndex == slot )
            return static_cast<int> ( i );
    return -1;
}

bool MultibandDisplay::isShared ( size_t left ) const
{
    return left + 1 < bands.size() && BandManager::sharesEdge ( bands[left], bands[left + 1] );
}

//==============================================================================
// Coordinates
//==============================================================================

float MultibandDisplay::frequencyToX ( float freq ) const
{
    return static_cast<float> ( ( MathUtils::frequencyToNormalized ( freq ) - viewLo ) / ( viewHi - viewLo ) * getWidth() );
}

float MultibandDisplay::xToFrequency ( float x ) const
{
    const double normalised = viewLo + ( viewHi - viewLo ) * x / juce::jmax ( 1, getWidth() );
    return MathUtils::normalizedToFrequency ( static_cast<float> ( juce::jlimit ( 0.0, 1.0, normalised ) ) );
}

float MultibandDisplay::dbToY ( float dB ) const { return MathUtils::gainToY ( dB, static_cast<float> ( getHeight() ), -extentDb, extentDb ); }
float MultibandDisplay::yToDb ( float y ) const  { return MathUtils::yToGain ( y, static_cast<float> ( getHeight() ), -extentDb, extentDb ); }

float MultibandDisplay::levelToY ( float dBFS ) const
{
    return MathUtils::gainToY ( dBFS, static_cast<float> ( getHeight() ), Constants::kAnalyzerMinDB, Constants::kAnalyzerMaxDB );
}

float MultibandDisplay::yToLevel ( float y ) const
{
    return MathUtils::yToGain ( y, static_cast<float> ( getHeight() ), Constants::kAnalyzerMinDB, Constants::kAnalyzerMaxDB );
}

juce::Rectangle<float> MultibandDisplay::spectrumArea() const
{
    // The whole spectrum, of which the view may show a part
    const double width = getWidth() / ( viewHi - viewLo );
    return { static_cast<float> ( -viewLo * width ), 0.0f, static_cast<float> ( width ), static_cast<float> ( getHeight() ) };
}

void MultibandDisplay::setView ( double lo, double hi )
{
    const double width = juce::jlimit ( 0.1, 1.0, hi - lo );
    viewLo = juce::jlimit ( 0.0, 1.0 - width, lo );
    viewHi = viewLo + width;
    repaint();
}

void MultibandDisplay::zoom ( float factor, float aroundX )
{
    const double centre = viewLo + ( viewHi - viewLo ) * aroundX / juce::jmax ( 1, getWidth() );
    const double width = juce::jlimit ( 0.1, 1.0, ( viewHi - viewLo ) / factor );
    const double part = ( centre - viewLo ) / ( viewHi - viewLo );
    setView ( centre - part * width, centre + ( 1.0 - part ) * width );
}

//==============================================================================
// Values
//==============================================================================

float MultibandDisplay::curveDb ( const Band& band, float gainDb, float freq )
{
    // What the Dynamic Phase shelves do; the crossovers of the other modes are
    // within a dB or two of it. A band that reaches an end has no edge there.
    float dB = gainDb;
    if ( band.leftFreqHz > Constants::kMinFrequency + 0.1f )
        dB = DynamicPhaseEQ::shelfDb ( gainDb, std::log2 ( freq / band.leftFreqHz ), band.leftSlope );
    if ( band.rightFreqHz < Constants::kMaxFrequency - 0.1f )
        dB -= DynamicPhaseEQ::shelfDb ( gainDb, std::log2 ( freq / band.rightFreqHz ), band.rightSlope );
    return dB;
}

float MultibandDisplay::staticGainDb ( int slot ) const
{
    const auto& bp = params.bands[static_cast<size_t> ( slot )];
    float dB = bp.outputGain;
    if ( bp.autoGain )
    {
        GainComputer computer;
        computer.setParameters ( bp.threshold, bp.ratio, bp.knee, bp.range );
        computer.setExpandMode ( bp.expandMode );
        dB += computer.computeAutoMakeupGain();
    }
    return dB;
}

juce::Point<float> MultibandDisplay::dotOf ( const Band& band ) const
{
    const auto h = static_cast<float> ( getHeight() );
    const float y = dbToY ( params.bands[static_cast<size_t> ( band.slotIndex )].outputGain );
    return { frequencyToX ( centreOf ( band ) ), juce::jlimit ( kDotRadius, juce::jmax ( kDotRadius, h - kScaleHeight ), y ) };
}

void MultibandDisplay::addCurve ( juce::Path& path, const Band& band, float gainDb, bool forwards ) const
{
    // Two octaves of skirt on either side, as far as visible; one point per 3 px
    const float x0 = juce::jmax ( 0.0f, frequencyToX ( juce::jmax ( Constants::kMinFrequency, band.leftFreqHz * 0.25f ) ) );
    const float x1 = juce::jmin ( static_cast<float> ( getWidth() ), frequencyToX ( juce::jmin ( Constants::kMaxFrequency, band.rightFreqHz * 4.0f ) ) );
    const int steps = juce::jmax ( 2, juce::roundToInt ( ( x1 - x0 ) / 3.0f ) );
    for ( int i = 0; i <= steps; ++i )
    {
        const float t = static_cast<float> ( forwards ? i : steps - i ) / static_cast<float> ( steps );
        const float x = x0 + t * ( x1 - x0 );
        const float y = dbToY ( curveDb ( band, gainDb, xToFrequency ( x ) ) );
        if ( forwards && i == 0 )
            path.startNewSubPath ( x, y );
        else
            path.lineTo ( x, y );
    }
}

//==============================================================================
// Timer
//==============================================================================

void MultibandDisplay::timerCallback()
{
    if ( clashMonitor != nullptr && isShowing() )    // a hidden window should not keep all tracks analysing
        clashMonitor->update();

    if ( wheelStepEnds != 0 && juce::Time::getMillisecondCounter() > wheelStepEnds )
        endDrag();

    refresh();

    for ( const auto& band : bands )
    {
        const auto slot = static_cast<size_t> ( band.slotIndex );
        const float rawGR = processor.getBandGainReduction ( band.slotIndex );
        // Fast when the gain change grows (cut or boost), slow when it falls back
        auto& gr = smoothedGR[slot];
        gr += ( rawGR - gr ) * ( std::abs ( rawGR ) > std::abs ( gr ) ? 0.4f : 0.08f );

        // Detector level: fast rise, slower fall, like a peak meter
        auto& lvl = smoothedLevel[slot];
        const float rawLevel = juce::jmax ( kLevelFloorDB, processor.getBandDetectorLevel ( band.slotIndex ) );
        lvl += ( rawLevel - lvl ) * ( rawLevel > lvl ? 0.6f : 0.15f );
    }

    // Bands may go away by undo, automation or a preset
    int existing = 0;
    for ( const auto& band : bands )
        existing |= 1 << band.slotIndex;
    if ( ( selectedSlots & ~existing ) != 0 )
        setSelection ( selectedSlots & existing, primarySlot );

    updateSpectrum();
    updateDisplayRange();
    repaint();
}

void MultibandDisplay::updateDisplayRange()
{
    float target = static_cast<float> ( processor.getViewSettings().displayRange.load() );
    if ( target <= 0.0f )
    {
        // Automatic: room for every band's whole range
        float needed = 36.0f;
        for ( const auto& band : bands )
        {
            const auto& bp = params.bands[static_cast<size_t> ( band.slotIndex )];
            if ( bp.enabled )
                needed = juce::jmax ( needed, std::abs ( bp.outputGain ) + 6.0f, std::abs ( staticGainDb ( band.slotIndex ) + bp.range ) + 6.0f );
        }
        target = juce::jmin ( 90.0f, needed );
    }
    if ( drag == Drag::none || drag == Drag::spectrum )     // hold still under a drag
        extentDb += ( target - extentDb ) * ( std::abs ( target - extentDb ) < 0.05f ? 1.0f : 0.25f );
}

//==============================================================================
// Paint
//==============================================================================

void MultibandDisplay::paint ( juce::Graphics& g )
{
    g.fillAll ( ColourPalette::curveArea );
    drawGrid ( g );
    drawBandRegions ( g );   // translucent band tints sit behind the spectrum
    drawSpectrum ( g );
    drawClashes ( g );
    drawThresholds ( g );
    drawBandCurves ( g );
    drawOutputCurve ( g );
    drawEdges ( g );
    drawTriggerRange ( g );
    drawDots ( g );
    drawHoverPreview ( g );
    drawAxisLabels ( g );
    drawBandButtons ( g );
    drawEdgeButtons ( g );

    if ( drag == Drag::marquee )
    {
        const juce::Rectangle<float> area ( getMouseXYRelative().toFloat(), mousePos );
        g.setColour ( ColourPalette::hoverPreviewFill );
        g.fillRect ( area );
        g.setColour ( ColourPalette::hoverPreviewLine );
        g.drawRect ( area, 1.0f );
    }
    drawTooltip ( g );
}

void MultibandDisplay::resized() { closeEditor(); }

void MultibandDisplay::drawClashes ( juce::Graphics& g )
{
    if ( clashMonitor == nullptr )
        return;

    const pfs::ClashOverlay::Axes axes {
        getLocalBounds().toFloat(),
        [this] ( float hz ) { return frequencyToX ( hz ); },
        [this] ( float db ) { return levelToY ( db ); }
    };
    const auto colours = ColourPalette::clashColours();
    if ( processor.getTrackLink().isShownOnGraph() )
        pfs::ClashOverlay::paint ( g, *clashMonitor, axes, colours );
    if ( getSelectedClash )
        if ( const auto* clash = getSelectedClash() )
            pfs::ClashOverlay::paintSelection ( g, *clash, axes, colours );
}

void MultibandDisplay::drawGrid ( juce::Graphics& g )
{
    const auto w = static_cast<float> ( getWidth() );
    const auto h = static_cast<float> ( getHeight() );

    for ( float decade = 10.0f; decade < 20000.0f; decade *= 10.0f )
        for ( int i = 1; i < 10; ++i )
        {
            const float freq = decade * static_cast<float> ( i );
            const bool minor = i != 1 && i != 2 && i != 5;
            if ( freq <= 20.0f || freq > 20000.0f || ( minor && viewHi - viewLo > 0.5 ) )
                continue;
            g.setColour ( i == 1 ? ColourPalette::gridLineStrong : ColourPalette::gridLine );
            g.drawVerticalLine ( juce::roundToInt ( frequencyToX ( freq ) ), 0.0f, h );
        }

    const float step = extentDb <= 7.0f ? 1.0f : extentDb <= 14.0f ? 3.0f : 6.0f;
    for ( float dB = std::ceil ( -extentDb / step ) * step; dB <= extentDb; dB += step )
    {
        g.setColour ( juce::roundToInt ( dB / step ) % 2 == 0 ? ColourPalette::gridLineStrong : ColourPalette::gridLine );
        g.drawHorizontalLine ( juce::roundToInt ( dbToY ( dB ) ), 0.0f, w );
    }
}

//==============================================================================
// Spectrum
//==============================================================================

void MultibandDisplay::feedSpectrum ( FFTProcessor& fft, pfs::SpectrumVisualiser& vis, bool show )
{
    if ( ! show )
    {
        if ( vis.hasAnyData() )
            vis.clear();
        return;
    }

    auto& buf = fft.getMagnitudeBuffer();
    const double sr = fft.getSampleRate();
    if ( sr > 0.0 && buf.swapRead() )
    {
        const int fftSize = FFTProcessor::getFFTSize ( buf.getReadPointer() );
        if ( fftSize < ( 1 << FFTProcessor::kMinOrder ) )
            return;     // nothing measured yet
        const float binWidth = static_cast<float> ( sr / static_cast<double> ( fftSize ) );
        pfs::SpectrumVisualiser::resampleBins ( buf.getReadPointer(), fftSize / 2 + 1, binWidth,
                                                spectrumFrequencies, Constants::kAnalyzerMinDB, spectrumScratch );
        if ( const float tilt = processor.getViewSettings().tilt.load(); tilt > 0.0f )
            for ( size_t i = 0; i < spectrumScratch.size(); ++i )
                if ( spectrumScratch[i] > Constants::kAnalyzerMinDB )
                    spectrumScratch[i] += tilt * std::log2 ( spectrumFrequencies[i] / 1000.0f );
        vis.pushFrame ( spectrumScratch.data(), static_cast<int> ( spectrumScratch.size() ) );
        vis.pushRawBins ( buf.getReadPointer(), fftSize / 2 + 1, binWidth );
    }
    vis.tick ( 1.0f / static_cast<float> ( Constants::kUITimerHz ) );
}

void MultibandDisplay::updateSpectrum()
{
    const auto& view = processor.getViewSettings();
    constexpr float smoothing[] = { 0.9f, 0.75f, 0.45f };
    for ( auto* vis : { &visualiserPre, &visualiserPost, &visualiserSidechain } )
        vis->setSmoothing ( smoothing[juce::jlimit ( 0, 2, view.speed.load() )] );

    const int mode = params.analyzerMode;
    feedSpectrum ( processor.getPreFFT(),  visualiserPre,  mode == Constants::AnalyzerPre  || mode == Constants::AnalyzerPrePost );
    feedSpectrum ( processor.getPostFFT(), visualiserPost, mode == Constants::AnalyzerPost || mode == Constants::AnalyzerPrePost );
    feedSpectrum ( processor.getSidechainFFT(), visualiserSidechain, view.showSidechain.load() );
}

void MultibandDisplay::setFrozen ( bool shouldFreeze )
{
    frozen = shouldFreeze;
    updateFrozen();
}

void MultibandDisplay::updateFrozen()
{
    for ( auto* vis : { &visualiserPre, &visualiserPost, &visualiserSidechain } )
        vis->setFrozen ( frozen || spectrumHeld );
    repaint();
}

void MultibandDisplay::drawSpectrum ( juce::Graphics& g )
{
    const auto area = spectrumArea();

    pfs::SpectrumVisualiser::Style quiet;
    quiet.fillTopAlpha = 0.22f;
    quiet.strokeAlpha = 0.35f;
    quiet.strokeWidth = 1.0f;
    quiet.trails = quiet.peakHold = false;

    auto sidechain = quiet;
    sidechain.accent = ColourPalette::band4;
    sidechain.fillTopAlpha = 0.10f;
    visualiserSidechain.paint ( g, area, sidechain );

    quiet.accent = ColourPalette::spectrumPre.withAlpha ( 1.0f );
    visualiserPre.paint ( g, area, quiet );

    pfs::SpectrumVisualiser::Style post;
    post.badgeOffset = { 56.0f - area.getX(), 24.0f };   // clear of the dB scale on the left
    post.accent = ColourPalette::spectrumPost.withAlpha ( 1.0f );
    visualiserPost.paint ( g, area, post );

    // While it is held, label the loudest peaks of whichever spectrum is shown
    // (post preferred)
    const auto& labelled = visualiserPost.hasAnyData() ? visualiserPost : visualiserPre;
    labelled.paintFrozenOverlay ( g, area, post, [this] ( int i )
    {
        return spectrumFrequencies[static_cast<size_t> ( juce::jlimit ( 0, kSpectrumPoints - 1, i ) )];
    } );
}

//==============================================================================
// Bands
//==============================================================================

void MultibandDisplay::drawBandRegions ( juce::Graphics& g )
{
    for ( const auto& band : bands )
    {
        const bool selected = ( selectedSlots >> band.slotIndex & 1 ) != 0;
        const bool enabled = params.bands[static_cast<size_t> ( band.slotIndex )].enabled;
        const float x0 = frequencyToX ( band.leftFreqHz ), x1 = frequencyToX ( band.rightFreqHz );
        g.setColour ( ( enabled ? bandColours[band.slotIndex] : ColourPalette::textDim )
                          .withAlpha ( band.slotIndex == primarySlot ? 0.23f : selected ? 0.19f : 0.13f ) );
        g.fillRect ( x0, 0.0f, x1 - x0, static_cast<float> ( getHeight() ) );
    }
}

// Per-band threshold line and detector level, on the analyser's dBFS axis, so
// the threshold sits where the music is: the solid bar is the band's own
// detector level (what the threshold is compared against) and the dashed line
// is the threshold. While the band is working the gap between them fills in.
void MultibandDisplay::drawThresholds ( juce::Graphics& g )
{
    for ( auto& r : thresholdLabels )
        r = {};

    for ( const auto& band : bands )
    {
        const int slot = band.slotIndex;
        const auto& bp = params.bands[static_cast<size_t> ( slot )];
        const float x0 = frequencyToX ( band.leftFreqHz ) + 1.0f;
        const float x1 = frequencyToX ( band.rightFreqHz ) - 1.0f;
        if ( ! bp.enabled || x1 - x0 < 6.0f )
            continue;

        const juce::Colour colour = bandColours[slot];
        const bool emphasised = ( selectedSlots >> slot & 1 ) != 0
                                || ( hover.target == Target::threshold && hover.slot == slot );

        const float thrY = levelToY ( bp.threshold );
        const float level = smoothedLevel[static_cast<size_t> ( slot )];
        const float lvlY = levelToY ( level );

        // Which side of the threshold makes this band act?
        //   downward compression / upward expansion -> above it
        //   upward compression / downward expansion -> below it
        const bool upward = bp.range > 0.0f;
        const bool actsAbove = ( bp.expandMode == upward );
        const bool hasRange = std::abs ( bp.range ) >= 0.05f && bp.ratio > 1.0f;
        const bool active = hasRange && level > kLevelFloorDB + 1.0f
                            && ( actsAbove ? level > bp.threshold : level < bp.threshold );

        if ( active )
        {
            g.setColour ( colour.interpolatedWith ( ColourPalette::gainReduction, 0.35f ).withAlpha ( 0.22f ) );
            g.fillRect ( juce::Rectangle<float>::leftTopRightBottom ( x0, std::min ( thrY, lvlY ), x1, std::max ( thrY, lvlY ) ) );
        }

        if ( level > kLevelFloorDB + 1.0f )
        {
            g.setColour ( colour.withAlpha ( active ? 0.95f : 0.55f ) );
            g.fillRect ( juce::Rectangle<float> ( x0, lvlY - 1.0f, x1 - x0, 2.0f ) );
        }

        g.setColour ( colour.brighter ( 0.3f ).withAlpha ( emphasised ? 1.0f : 0.75f ) );
        fillDashedLine ( g, juce::Line<float> ( x0, thrY, x1, thrY ), 6.0f, 4.0f, emphasised ? 2.0f : 1.25f );

        // Value label at the right end of the line
        g.setFont ( pfs::Fonts::getBody ( 10.0f ) );
        juce::String text = "THR " + pfs::ValueText::fixed ( bp.threshold, 1 ) + " dBFS";
        if ( ! hasRange )
            text << ( bp.ratio <= 1.0f ? "  (ratio 1:1)" : "  (range 0)" );
        auto& cache = thresholdLabelCache[static_cast<size_t> ( slot )];
        if ( cache.text != text )
        {
            cache.text = text;
            cache.width = juce::roundToInt ( juce::GlyphArrangement::getStringWidth ( g.getCurrentFont(), text ) ) + 8;
        }
        const auto textW = static_cast<float> ( cache.width );
        const float right = juce::jmin ( x1, static_cast<float> ( getWidth() ) - 40.0f );
        if ( right - x0 <= textW + 4.0f )
            continue;

        auto label = juce::Rectangle<float> ( right - textW - 2.0f, thrY - 15.0f, textW, 13.0f );
        if ( label.getY() < 2.0f )
            label.setY ( thrY + 3.0f );
        thresholdLabels[static_cast<size_t> ( slot )] = label;

        g.setColour ( ColourPalette::background.withAlpha ( 0.7f ) );
        g.fillRoundedRectangle ( label, 3.0f );
        g.setColour ( colour.brighter ( 0.4f ) );
        g.drawText ( text, label, juce::Justification::centred, false );
    }
}

// Each band's range (from its output level to the most it may do) and, inside
// it, what it is doing now. The curves are the real ones, slopes included.
void MultibandDisplay::drawBandCurves ( juce::Graphics& g )
{
    for ( const auto& band : bands )
    {
        const int slot = band.slotIndex;
        const auto& bp = params.bands[static_cast<size_t> ( slot )];
        if ( ! bp.enabled )
            continue;

        const juce::Colour colour = bandColours[slot];
        const float still = staticGainDb ( slot );
        const bool emphasised = ( hover.target == Target::range && hover.slot == slot )
                                || ( drag == Drag::range && ( selectedSlots >> slot & 1 ) != 0 );

        juce::Path limit;
        addCurve ( limit, band, still + bp.range, true );
        juce::Path area ( limit );
        addCurve ( area, band, still, false );
        area.closeSubPath();
        g.setColour ( colour.withAlpha ( 0.17f ) );
        g.fillPath ( area );
        g.setColour ( colour.withAlpha ( emphasised ? 0.9f : 0.5f ) );
        g.strokePath ( limit, juce::PathStrokeType ( emphasised ? 2.0f : 1.0f ) );

        if ( const float gr = smoothedGR[static_cast<size_t> ( slot )]; std::abs ( gr ) >= 0.1f )
        {
            juce::Path working;
            addCurve ( working, band, still + gr, true );
            addCurve ( working, band, still, false );
            working.closeSubPath();
            g.setColour ( colour.interpolatedWith ( ColourPalette::gainReduction, 0.5f ).withAlpha ( 0.30f ) );
            g.fillPath ( working );
        }

        juce::Path level;
        addCurve ( level, band, still, true );
        g.setColour ( colour.withAlpha ( 0.85f ) );
        g.strokePath ( level, juce::PathStrokeType ( 1.5f ) );
    }
}

// The gain of all bands together, right now.
void MultibandDisplay::drawOutputCurve ( juce::Graphics& g )
{
    if ( bands.empty() )
        return;

    juce::Path curve;
    const int steps = juce::jmax ( 120, getWidth() / 3 );
    for ( int i = 0; i <= steps; ++i )
    {
        const float x = static_cast<float> ( i * getWidth() ) / static_cast<float> ( steps );
        const float freq = xToFrequency ( x );
        float dB = 0.0f;
        for ( const auto& band : bands )
            if ( params.bands[static_cast<size_t> ( band.slotIndex )].enabled )
                dB += curveDb ( band, staticGainDb ( band.slotIndex ) + smoothedGR[static_cast<size_t> ( band.slotIndex )], freq );
        const float y = dbToY ( dB );
        if ( i == 0 )
            curve.startNewSubPath ( x, y );
        else
            curve.lineTo ( x, y );
    }
    g.setColour ( liveCurveColour.withAlpha ( 0.95f ) );
    g.strokePath ( curve, juce::PathStrokeType ( 2.0f ) );
}

void MultibandDisplay::drawEdges ( juce::Graphics& g )
{
    const auto h = static_cast<float> ( getHeight() );
    const auto edge = [&] ( const Hit& hit, float freq, bool shared )
    {
        if ( freq <= Constants::kMinFrequency + 0.5f || freq >= Constants::kMaxFrequency - 0.5f )
            return;
        const bool dragged = drag == Drag::edge && dragHit == hit;
        const bool hovered = hover == hit;
        g.setColour ( dragged ? bandColours[hit.slot].brighter ( 0.6f )
                              : hovered ? bandColours[hit.slot].brighter ( 0.3f ) : ColourPalette::crossoverLine );
        const float x = frequencyToX ( freq );
        const float thickness = dragged || hovered ? 2.0f : 1.5f;
        if ( shared )
            g.drawLine ( x, 0.0f, x, h, thickness );
        else
            fillDashedLine ( g, juce::Line<float> ( x, 0.0f, x, h ), 6.0f, 4.0f, thickness );
    };

    for ( size_t i = 0; i < bands.size(); ++i )
    {
        if ( i == 0 || ! isShared ( i - 1 ) )
            edge ( { Target::edge, bands[i].slotIndex, true }, bands[i].leftFreqHz, false );
        edge ( { Target::edge, bands[i].slotIndex, false }, bands[i].rightFreqHz, isShared ( i ) );
    }
}

// What the selected band listens to, if that is not the band itself.
void MultibandDisplay::drawTriggerRange ( juce::Graphics& g )
{
    const auto* band = findBand ( primarySlot );
    if ( band == nullptr )
        return;
    const auto& bp = params.bands[static_cast<size_t> ( primarySlot )];
    if ( bp.scMode != Constants::Free )
        return;

    const float x0 = frequencyToX ( std::min ( bp.scFreqLo, bp.scFreqHi ) ), x1 = frequencyToX ( std::max ( bp.scFreqLo, bp.scFreqHi ) );
    const float y = static_cast<float> ( getHeight() ) - kScaleHeight - 4.0f;
    g.setColour ( bandColours[primarySlot].withAlpha ( 0.9f ) );
    g.fillRect ( x0, y, x1 - x0, 2.0f );
    for ( float x : { x0, x1 } )
        g.fillRect ( x - 1.0f, y - 4.0f, 2.0f, 10.0f );
}

void MultibandDisplay::drawDots ( juce::Graphics& g )
{
    for ( const auto& band : bands )
    {
        const auto centre = dotOf ( band );
        const bool enabled = params.bands[static_cast<size_t> ( band.slotIndex )].enabled;
        const bool selected = ( selectedSlots >> band.slotIndex & 1 ) != 0;
        const float radius = kDotRadius + ( hover.target == Target::dot && hover.slot == band.slotIndex ? 2.0f : 0.0f );
        const auto circle = juce::Rectangle<float> ( radius * 2.0f, radius * 2.0f ).withCentre ( centre );

        g.setColour ( enabled ? bandColours[band.slotIndex] : ColourPalette::textDim.darker ( 0.5f ) );
        g.fillEllipse ( circle );
        g.setColour ( ColourPalette::controlDotInner.withAlpha ( enabled ? 1.0f : 0.5f ) );
        g.fillEllipse ( circle.reduced ( radius * 0.45f ) );
        if ( selected )
        {
            g.setColour ( ColourPalette::textBright );
            g.drawEllipse ( circle.expanded ( 3.0f ), 1.5f );
        }
    }
}

std::optional<MultibandDisplay::BandButtons> MultibandDisplay::buttonsOf ( const Band& band ) const
{
    const float x0 = frequencyToX ( band.leftFreqHz ), x1 = frequencyToX ( band.rightFreqHz );
    if ( x1 - x0 < kButtonWidth * 2.0f + 6.0f )
        return {};
    const float x = ( x0 + x1 ) * 0.5f;
    return BandButtons { { x - kButtonWidth - 1.0f, kButtonTop, kButtonWidth, kButtonHeight },
                         { x + 1.0f, kButtonTop, kButtonWidth, kButtonHeight } };
}

void MultibandDisplay::drawBandButtons ( juce::Graphics& g )
{
    g.setFont ( pfs::Fonts::getBold ( 9.0f ) );
    const auto button = [&g] ( juce::Rectangle<float> area, const char* text, bool on, juce::Colour colour )
    {
        g.setColour ( ColourPalette::buttonBackground );
        g.fillRoundedRectangle ( area, 3.0f );
        if ( on )
        {
            g.setColour ( colour.withAlpha ( 0.3f ) );
            g.fillRoundedRectangle ( area, 3.0f );
        }
        g.setColour ( on ? colour : ColourPalette::buttonInactive );
        g.drawText ( text, area, juce::Justification::centred, false );
    };

    for ( const auto& band : bands )
        if ( const auto buttons = buttonsOf ( band ) )
        {
            const auto& bp = params.bands[static_cast<size_t> ( band.slotIndex )];
            button ( buttons->solo, "S", bp.solo, bandColours[band.slotIndex] );
            button ( buttons->mute, "M", bp.mute, ColourPalette::gainReduction );
        }
}

std::optional<MultibandDisplay::EdgeButtons> MultibandDisplay::buttonsOf ( const Hit& edge ) const
{
    const int position = positionOf ( edge.slot );
    if ( position < 0 )
        return {};
    const auto& band = bands[static_cast<size_t> ( position )];
    EdgeButtons b;
    b.shared = ! edge.leftEdge && isShared ( static_cast<size_t> ( position ) );
    const float width = b.shared ? 72.0f : 30.0f;
    const float x = frequencyToX ( edge.leftEdge ? band.leftFreqHz : band.rightFreqHz );
    b.all = { juce::jlimit ( 2.0f, juce::jmax ( 2.0f, static_cast<float> ( getWidth() ) - width - 2.0f ), x - width * 0.5f ), kEdgeButtonTop, width, 16.0f };
    // Off the threshold labels, which sit at the right end of their bands
    for ( const auto& label : thresholdLabels )
        if ( ! label.isEmpty() && b.all.expanded ( 2.0f ).intersects ( label ) )
            b.all.setY ( label.getBottom() + 5.0f );
    auto area = b.all;
    if ( b.shared )
    {
        b.split = area.removeFromLeft ( 20.0f );
        area.removeFromLeft ( 1.0f );
        b.unsnap = area.removeFromLeft ( 20.0f );
        area.removeFromLeft ( 1.0f );
    }
    b.slope = area;
    return b;
}

void MultibandDisplay::drawEdgeButtons ( juce::Graphics& g )
{
    const bool onButton = hover.target == Target::split || hover.target == Target::unsnap || hover.target == Target::slope;
    if ( ( hover.target != Target::edge && ! onButton ) || ( drag != Drag::none && drag != Drag::edge ) )
        return;
    const auto buttons = buttonsOf ( hover );
    if ( ! buttons )
        return;

    const auto* band = findBand ( hover.slot );
    g.setFont ( pfs::Fonts::getBold ( 10.0f ) );
    const auto background = [&] ( juce::Rectangle<float> area, Target target )
    {
        g.setColour ( ColourPalette::panelTop );
        g.fillRoundedRectangle ( area, 3.0f );
        g.setColour ( ColourPalette::textDim.withAlpha ( hover.target == target ? 1.0f : 0.4f ) );
        g.drawRoundedRectangle ( area.reduced ( 0.5f ), 3.0f, 1.0f );
        g.setColour ( ColourPalette::textBright );
    };
    if ( buttons->shared )
    {
        background ( buttons->split, Target::split );
        g.drawText ( "+", buttons->split, juce::Justification::centred, false );
        background ( buttons->unsnap, Target::unsnap );
        const auto c = buttons->unsnap.getCentre();
        g.drawArrow ( { c.x - 1.5f, c.y, c.x - 7.0f, c.y }, 1.0f, 5.0f, 3.5f );
        g.drawArrow ( { c.x + 1.5f, c.y, c.x + 7.0f, c.y }, 1.0f, 5.0f, 3.5f );
    }
    background ( buttons->slope, Target::slope );
    g.drawText ( slopeNames[juce::jlimit ( 0, 5, hover.leftEdge ? band->leftSlope : band->rightSlope )],
                 buttons->slope, juce::Justification::centred, false );
}

void MultibandDisplay::drawHoverPreview ( juce::Graphics& g )
{
    if ( hover.target != Target::gap || drag == Drag::marquee )
        return;
    const auto edges = newBandAt ( xToFrequency ( mousePos.x ) );
    if ( ! edges )
        return;

    const auto h = static_cast<float> ( getHeight() );
    const float x0 = frequencyToX ( edges->first ), x1 = frequencyToX ( edges->second );
    g.setColour ( ColourPalette::hoverPreviewFill );
    g.fillRect ( x0, 0.0f, x1 - x0, h );
    g.setColour ( ColourPalette::hoverPreviewLine );
    for ( float x : { x0, x1 } )
        fillDashedLine ( g, juce::Line<float> ( x, 0.0f, x, h ), 4.0f, 4.0f, 1.0f );
    g.setColour ( ColourPalette::hoverPreviewDot );
    g.fillEllipse ( juce::Rectangle<float> ( 8.0f, 8.0f ).withCentre ( { mousePos.x, dbToY ( 0.0f ) } ) );
}

juce::Rectangle<float> MultibandDisplay::rangeButtonArea() const { return { 4.0f, 4.0f, 62.0f, 16.0f }; }

void MultibandDisplay::drawAxisLabels ( juce::Graphics& g )
{
    g.setFont ( pfs::Fonts::getBody ( 10.0f ) );
    const float h = static_cast<float> ( getHeight() );

    // Frequencies along the bottom: more of them the further it is zoomed in
    g.setColour ( hover.target == Target::scale ? ColourPalette::textBright : ColourPalette::axisText );
    float lastRight = -100.0f;
    for ( float decade = 10.0f; decade < 20001.0f; decade *= 10.0f )
        for ( int i = 1; i < 10; ++i )
        {
            const float freq = decade * static_cast<float> ( i );
            const bool minor = i != 1 && i != 2 && i != 5;
            if ( freq <= 20.0f || freq > 20000.0f || ( minor && viewHi - viewLo > 0.5 ) )
                continue;
            const float x = frequencyToX ( freq );
            if ( x < 0.0f || x > static_cast<float> ( getWidth() ) + 1.0f || x - 24.0f < lastRight )
                continue;
            auto area = juce::Rectangle<float> ( x - 30.0f, h - 14.0f, 60.0f, 14.0f );
            auto just = juce::Justification::centred;
            if ( area.getRight() > static_cast<float> ( getWidth() ) - 2.0f )   // keep 20 kHz inside
            {
                area = area.withRightX ( static_cast<float> ( getWidth() ) - 4.0f );
                just = juce::Justification::centredRight;
            }
            const auto text = freq < 1000.0f ? juce::String ( juce::roundToInt ( freq ) ) + " Hz"
                                             : juce::String ( juce::roundToInt ( freq / 1000.0f ) ) + " kHz";
            g.drawText ( text, area, just, false );
            lastRight = x + 24.0f;
        }

    // Level (dBFS) on the right: the scale of the spectrum, the band level bars
    // and the threshold lines. Tinted, so it is not taken for the gain scale.
    g.setColour ( ColourPalette::thresholdLine.withAlpha ( 0.75f ) );
    for ( float dB = 0.0f; dB >= Constants::kAnalyzerMinDB + 10.0f; dB -= 12.0f )
    {
        const float y = levelToY ( dB );
        const auto area = juce::Rectangle<float> ( static_cast<float> ( getWidth() ) - 56.0f, juce::jlimit ( 2.0f, juce::jmax ( 2.0f, h - 30.0f ), y - 7.0f ), 52.0f, 14.0f );
        g.drawText ( dB > -1.0f ? "0 dBFS" : juce::String ( juce::roundToInt ( dB ) ), area, juce::Justification::centredRight, false );
        g.drawHorizontalLine ( juce::roundToInt ( y ), static_cast<float> ( getWidth() - 4 ), static_cast<float> ( getWidth() ) );
    }

    // Gain on the left, just above the grid lines so the curves do not run
    // through the labels
    g.setColour ( ColourPalette::axisText );
    const float step = extentDb <= 4.0f ? 1.0f : extentDb <= 7.0f ? 2.0f : extentDb <= 14.0f ? 3.0f : extentDb <= 32.0f ? 6.0f : 12.0f;
    for ( float dB = std::ceil ( -extentDb / step ) * step; dB <= extentDb; dB += step )
        if ( const float y = dbToY ( dB ) - 15.0f; y > 20.0f && y < h - 28.0f )
            g.drawText ( juce::String ( juce::roundToInt ( dB ) ) + " dB", juce::Rectangle<float> ( 4.0f, y, 44.0f, 14.0f ), juce::Justification::centredLeft, false );

    // The menu for that scale
    const auto button = rangeButtonArea();
    const int range = processor.getViewSettings().displayRange;
    g.setColour ( ColourPalette::panelTop.withAlpha ( 0.85f ) );
    g.fillRoundedRectangle ( button, 3.0f );
    g.setColour ( hover.target == Target::rangeMenu ? ColourPalette::textBright : ColourPalette::textDim );
    const juce::String plusMinus = juce::String::charToString ( 0x00b1 );
    g.drawText ( range == 0 ? "Auto " + plusMinus + juce::String ( juce::roundToInt ( extentDb ) ) : plusMinus + juce::String ( range ) + " dB",
                 button, juce::Justification::centred, false );
}

void MultibandDisplay::drawTooltip ( juce::Graphics& g )
{
    if ( tooltip.isEmpty() )
        return;
    g.setFont ( pfs::Fonts::getBody ( 11.0f ) );
    const float w = juce::GlyphArrangement::getStringWidth ( g.getCurrentFont(), tooltip ) + 12.0f;
    const auto mouse = getMouseXYRelative().toFloat();
    const auto area = juce::Rectangle<float> ( mouse.x - w * 0.5f, mouse.y - 30.0f, w, 18.0f )
                          .constrainedWithin ( getLocalBounds().toFloat().reduced ( 2.0f ) );
    g.setColour ( ColourPalette::panelTop.withAlpha ( 0.92f ) );
    g.fillRoundedRectangle ( area, 3.0f );
    g.setColour ( ColourPalette::textBright );
    g.drawText ( tooltip, area, juce::Justification::centred, false );
}

//==============================================================================
// Hit testing
//==============================================================================

std::optional<std::pair<float, float>> MultibandDisplay::newBandAt ( float freq ) const
{
    const float half = std::exp2 ( Constants::kDefaultBandWidthOctaves * 0.5f );
    float lo = juce::jmax ( Constants::kMinFrequency, freq / half ), hi = juce::jmin ( Constants::kMaxFrequency, freq * half );
    for ( const auto& band : bands )
    {
        if ( freq >= band.leftFreqHz && freq <= band.rightFreqHz )
            return {};
        if ( band.rightFreqHz <= freq )
            lo = juce::jmax ( lo, band.rightFreqHz );
        else
            hi = juce::jmin ( hi, band.leftFreqHz );
    }
    if ( bands.size() >= static_cast<size_t> ( Constants::kMaxBands ) || std::log2 ( hi / lo ) < Constants::kMinBandWidthOctaves )
        return {};
    return std::pair { lo, hi };
}

MultibandDisplay::Hit MultibandDisplay::hitTest ( juce::Point<float> pos ) const
{
    if ( rangeButtonArea().contains ( pos ) )
        return { Target::rangeMenu };

    // The buttons of the edge that shows them. The way down to them counts, too.
    if ( hover.target == Target::edge || hover.target == Target::split || hover.target == Target::unsnap || hover.target == Target::slope )
        if ( const auto buttons = buttonsOf ( hover ); buttons && buttons->all.contains ( pos ) )
        {
            const auto target = ! buttons->shared || pos.x >= buttons->slope.getX() ? Target::slope
                                : pos.x < buttons->unsnap.getX() ? Target::split : Target::unsnap;
            return { target, hover.slot, hover.leftEdge };
        }

    for ( const auto& band : bands )
        if ( const auto buttons = buttonsOf ( band ) )
        {
            if ( buttons->solo.contains ( pos ) ) return { Target::solo, band.slotIndex };
            if ( buttons->mute.contains ( pos ) ) return { Target::mute, band.slotIndex };
        }

    if ( pos.y > static_cast<float> ( getHeight() ) - kScaleHeight )
        return { Target::scale };

    // Right on a dot wins; near one, threshold lines and edges go first
    for ( const auto& band : bands )
        if ( pos.getDistanceFrom ( dotOf ( band ) ) <= kDotRadius + 1.0f )
            return { Target::dot, band.slotIndex };

    Hit closest;
    float distance = kEdgeHitDistance;
    for ( size_t i = 0; i < bands.size(); ++i )
        for ( bool left : { true, false } )
        {
            const float freq = left ? bands[i].leftFreqHz : bands[i].rightFreqHz;
            if ( ( left && i > 0 && isShared ( i - 1 ) ) || freq <= Constants::kMinFrequency + 0.5f || freq >= Constants::kMaxFrequency - 0.5f )
                continue;
            if ( const float d = std::abs ( pos.x - frequencyToX ( freq ) ); d < distance )
            {
                distance = d;
                closest = { Target::edge, bands[i].slotIndex, left };
            }
        }
    if ( closest.target == Target::edge )
        return closest;

    const float freq = xToFrequency ( pos.x );
    for ( const auto& band : bands )
    {
        if ( freq < band.leftFreqHz || freq > band.rightFreqHz )
            continue;
        const int slot = band.slotIndex;
        const auto& bp = params.bands[static_cast<size_t> ( slot )];
        if ( bp.enabled )
        {
            if ( std::abs ( pos.y - levelToY ( bp.threshold ) ) < 5.0f || thresholdLabels[static_cast<size_t> ( slot )].contains ( pos ) )
                return { Target::threshold, slot };
            if ( pos.getDistanceFrom ( dotOf ( band ) ) <= kDotRadius + 5.0f )
                return { Target::dot, slot };
            if ( std::abs ( pos.y - dbToY ( curveDb ( band, staticGainDb ( slot ) + bp.range, freq ) ) ) < 6.0f )
                return { Target::range, slot };
        }
        return { Target::band, slot };
    }
    return { Target::gap };
}

void MultibandDisplay::updateCursor()
{
    using Cursor = juce::MouseCursor;
    auto cursor = Cursor::NormalCursor;
    switch ( hover.target )
    {
        case Target::edge:      cursor = Cursor::LeftRightResizeCursor; break;
        case Target::scale:     cursor = Cursor::DraggingHandCursor; break;
        case Target::dot:       cursor = Cursor::UpDownLeftRightResizeCursor; break;
        case Target::threshold:
        case Target::range:     cursor = Cursor::UpDownResizeCursor; break;
        case Target::band:
        case Target::solo:
        case Target::mute:
        case Target::split:
        case Target::unsnap:
        case Target::slope:
        case Target::rangeMenu: cursor = Cursor::PointingHandCursor; break;
        case Target::gap:       cursor = newBandAt ( xToFrequency ( mousePos.x ) ) ? Cursor::CrosshairCursor : Cursor::NormalCursor; break;
        case Target::none:      break;
    }
    setMouseCursor ( cursor );
}

//==============================================================================
// Selection
//==============================================================================

void MultibandDisplay::selectSlot ( int slot ) { setSelection ( slot >= 0 ? 1 << slot : 0, slot ); }

void MultibandDisplay::setSelection ( int slotMask, int primary )
{
    if ( primary < 0 || ( slotMask >> primary & 1 ) == 0 )
    {
        primary = -1;
        for ( int slot = 0; slot < Constants::kMaxBands && primary < 0; ++slot )
            if ( ( slotMask >> slot & 1 ) != 0 )
                primary = slot;
    }
    if ( slotMask == selectedSlots && primary == primarySlot )
        return;
    selectedSlots = slotMask;
    primarySlot = primary;
    repaint();
    if ( onSelectionChanged && drag != Drag::marquee )      // then when it is done: the panel would be in the way
        onSelectionChanged();
}

void MultibandDisplay::deleteSelectedBands()
{
    if ( selectedSlots == 0 )
        return;
    endDrag();
    auto& undo = processor.getParameterUndo();
    undo.beginStep();
    for ( int slot = 0; slot < Constants::kMaxBands; ++slot )
        if ( ( selectedSlots >> slot & 1 ) != 0 )
            bandManager.removeBand ( bandManager.getPositionOfSlot ( slot ) );
    undo.endStep();
    refresh();
    setSelection ( 0, -1 );
}

//==============================================================================
// Edits
//==============================================================================

void MultibandDisplay::beginDrag ( Drag type )
{
    endDrag();
    drag = type;
    dragStart = bands;
    dragStartTime = juce::Time::getMillisecondCounter();
    axisChosen = horizontal = false;

    dragStartValues.clear();
    for ( int slot = 0; slot < Constants::kMaxBands; ++slot )
        for ( const auto& suffix : { BandID::outputGain, BandID::threshold, BandID::range } )
        {
            const auto id = ParameterIDs::bandParam ( slot, suffix );
            dragStartValues[id] = processor.getAPVTS().getRawParameterValue ( id )->load();
        }

    if ( type != Drag::marquee && type != Drag::scale && type != Drag::spectrum && type != Drag::gap )
    {
        processor.getParameterUndo().beginStep();
        stepOpen = true;
    }
}

void MultibandDisplay::endDrag()
{
    if ( stepOpen )
        processor.getParameterUndo().endStep();
    stepOpen = false;
    drag = Drag::none;
    wheelStepEnds = 0;
    tooltip.clear();
    if ( spectrumHeld )
    {
        spectrumHeld = false;
        updateFrozen();
    }
}

void MultibandDisplay::shiftSelected ( const juce::String& suffix, float amount )
{
    for ( int slot = 0; slot < Constants::kMaxBands; ++slot )
        if ( ( selectedSlots >> slot & 1 ) != 0 )
        {
            const auto id = ParameterIDs::bandParam ( slot, suffix );
            auto* param = processor.getAPVTS().getParameter ( id );
            const auto& range = param->getNormalisableRange();
            processor.getParameterUndo().write ( *param, param->convertTo0to1 ( juce::jlimit ( range.start, range.end, dragStartValues[id] + amount ) ) );
        }
}

void MultibandDisplay::setSelected ( const juce::String& suffix, float value )
{
    processor.getParameterUndo().performAsOneStep ( [&]
    {
        for ( int slot = 0; slot < Constants::kMaxBands; ++slot )
            if ( ( selectedSlots >> slot & 1 ) != 0 )
            {
                auto* param = processor.getAPVTS().getParameter ( ParameterIDs::bandParam ( slot, suffix ) );
                const auto& range = param->getNormalisableRange();
                processor.getParameterUndo().write ( *param, param->convertTo0to1 ( juce::jlimit ( range.start, range.end, value ) ) );
            }
    } );
}

void MultibandDisplay::toggleListening ( const juce::String& suffix, int slot, bool exclusive )
{
    auto& undo = processor.getParameterUndo();
    undo.performAsOneStep ( [&]
    {
        auto& apvts = processor.getAPVTS();
        if ( exclusive )
            for ( int other = 0; other < Constants::kMaxBands; ++other )
                if ( other != slot )
                    undo.write ( *apvts.getParameter ( ParameterIDs::bandParam ( other, suffix ) ), 0.0f );
        auto* param = apvts.getParameter ( ParameterIDs::bandParam ( slot, suffix ) );
        undo.write ( *param, exclusive || param->getValue() < 0.5f ? 1.0f : 0.0f );
    } );
}

void MultibandDisplay::changeWidth ( const std::vector<Band>& from, float octaves )
{
    const float factor = std::exp2 ( octaves * 0.5f );
    for ( const auto& band : from )
    {
        const int position = bandManager.getPositionOfSlot ( band.slotIndex );
        if ( ( selectedSlots >> band.slotIndex & 1 ) == 0 || position < 0 )
            continue;
        // An end that reaches the edge of the spectrum stays there. Neither
        // edge may cross the middle.
        const float centre = centreOf ( band ), half = std::exp2 ( Constants::kMinBandWidthOctaves * 0.5f );
        if ( band.leftFreqHz > Constants::kMinFrequency + 0.5f )
            bandManager.setBandEdge ( position, true, juce::jmin ( band.leftFreqHz / factor, centre / half ) );
        if ( band.rightFreqHz < Constants::kMaxFrequency - 0.5f )
            bandManager.setBandEdge ( position, false, juce::jmax ( band.rightFreqHz * factor, centre * half ) );
    }
    refresh();
}

void MultibandDisplay::createBand ( float freq )
{
    const int slot = bandManager.addBand ( freq );
    refresh();
    if ( slot >= 0 )
        selectSlot ( slot );
}

void MultibandDisplay::nudgeSelected ( float dB, float octaves )
{
    if ( selectedSlots == 0 )
        return;
    beginDrag ( Drag::dot );
    if ( dB != 0.0f )
        shiftSelected ( BandID::outputGain, dB );
    if ( octaves != 0.0f )
        bandManager.moveBands ( dragStart, selectedSlots, octaves, false );
    endDrag();
    refresh();
}

//==============================================================================
// Mouse
//==============================================================================

void MultibandDisplay::mouseMove ( const juce::MouseEvent& e )
{
    refresh();
    mousePos = e.position;
    mouseInside = true;
    hover = hitTest ( mousePos );
    updateCursor();
    repaint();
}

void MultibandDisplay::mouseExit ( const juce::MouseEvent& )
{
    mouseInside = false;
    if ( drag == Drag::none )
        hover = {};
    repaint();
}

void MultibandDisplay::mouseDown ( const juce::MouseEvent& e )
{
    closeEditor();
    endDrag();
    grabKeyboardFocus();
    refresh();
    mousePos = e.position;
    hover = hitTest ( mousePos );
    dragHit = hover;

    if ( e.mods.isPopupMenu() )
    {
        if ( hover.target == Target::edge || hover.target == Target::slope )
            showSlopeMenu ( hover );
        else if ( hover.slot >= 0 )
        {
            if ( ( selectedSlots >> hover.slot & 1 ) == 0 )
                selectSlot ( hover.slot );
            showBandMenu ( hover.slot );
        }
        else if ( hover.target == Target::rangeMenu || hover.target == Target::gap )
            showRangeMenu();
        return;
    }

    switch ( hover.target )
    {
        case Target::rangeMenu: showRangeMenu(); return;
        case Target::slope:     showSlopeMenu ( hover ); return;
        case Target::split:
            if ( const int slot = bandManager.splitEdge ( positionOf ( hover.slot ) ); slot >= 0 )
            {
                refresh();
                selectSlot ( slot );
            }
            return;
        case Target::unsnap:
            bandManager.unsnapEdge ( positionOf ( hover.slot ) );
            refresh();
            return;
        case Target::solo:
        case Target::mute:
        {
            const bool solo = hover.target == Target::solo;
            toggleListening ( solo ? BandID::solo : BandID::mute, hover.slot, e.mods.isCommandDown() || e.mods.isCtrlDown() );
            drag = solo ? Drag::solo : Drag::mute;      // may turn out to be a hold
            dragStartTime = juce::Time::getMillisecondCounter();
            return;
        }
        case Target::scale:
            dragViewLo = viewLo;
            dragViewHi = viewHi;
            beginDrag ( Drag::scale );
            return;
        case Target::edge:
            beginDrag ( Drag::edge );
            return;
        case Target::gap:
        case Target::none:
            marqueeBase = e.mods.isCommandDown() || e.mods.isCtrlDown() || e.mods.isShiftDown() ? selectedSlots : 0;
            beginDrag ( Drag::gap );
            return;
        case Target::band:
        case Target::dot:
        case Target::threshold:
        case Target::range:
            break;
    }

    // On a band: Cmd/Ctrl adds or removes it, Shift selects everything between
    const int bit = 1 << hover.slot;
    const bool add = e.mods.isCommandDown() || e.mods.isCtrlDown();
    wasSelected = ( selectedSlots & bit ) != 0;
    marqueeBase = 0;
    if ( add )
    {
        // On the dot it may become a drag of the width: removing waits for mouseUp
        marqueeBase = selectedSlots;
        if ( ! wasSelected || hover.target != Target::dot )
            setSelection ( selectedSlots ^ bit, wasSelected ? -1 : hover.slot );
        if ( hover.target == Target::dot )
            beginDrag ( Drag::width );
        return;
    }
    if ( e.mods.isShiftDown() && hover.target == Target::band && primarySlot >= 0 )
    {
        const int a = positionOf ( primarySlot ), b = positionOf ( hover.slot );
        int mask = 0;
        for ( int i = juce::jmin ( a, b ); i <= juce::jmax ( a, b ); ++i )
            mask |= 1 << bands[static_cast<size_t> ( i )].slotIndex;
        setSelection ( mask, primarySlot );
    }
    else if ( ( selectedSlots & bit ) == 0 )
        selectSlot ( hover.slot );
    else
        setSelection ( selectedSlots, hover.slot );

    if ( hover.target == Target::dot )
        beginDrag ( Drag::dot );
    else if ( hover.target == Target::threshold )
        beginDrag ( Drag::threshold );
    else if ( hover.target == Target::range )
        beginDrag ( Drag::range );
    else
    {
        // Hold to capture: freeze the analyser and label its peaks
        beginDrag ( Drag::spectrum );
        spectrumHeld = true;
        updateFrozen();
    }
}

void MultibandDisplay::mouseDrag ( const juce::MouseEvent& e )
{
    const auto offset = e.position - e.mouseDownPosition;
    const float fine = e.mods.isShiftDown() ? 0.2f : 1.0f;
    const float octavesPerPixel = std::log2 ( Constants::kMaxFrequency / Constants::kMinFrequency )
                                  * static_cast<float> ( viewHi - viewLo ) / static_cast<float> ( juce::jmax ( 1, getWidth() ) );
    const auto valueOf = [this] ( const juce::String& suffix )
    {
        return processor.getAPVTS().getRawParameterValue ( ParameterIDs::bandParam ( dragHit.slot, suffix ) )->load();
    };

    switch ( drag )
    {
        case Drag::gap:
        case Drag::spectrum:
            if ( offset.getDistanceFromOrigin() > 5.0f )
            {
                if ( drag == Drag::spectrum && ! e.mods.isShiftDown() )
                    marqueeBase &= ~( 1 << dragHit.slot );
                beginDrag ( Drag::marquee );
            }
            break;

        case Drag::edge:
        {
            const int position = bandManager.getPositionOfSlot ( dragHit.slot );
            const auto start = std::find_if ( dragStart.begin(), dragStart.end(), [this] ( const Band& b ) { return b.slotIndex == dragHit.slot; } );
            if ( position < 0 || start == dragStart.end() )
                break;
            const float from = dragHit.leftEdge ? start->leftFreqHz : start->rightFreqHz;
            bandManager.setBandEdge ( position, dragHit.leftEdge, from * std::exp2 ( offset.x * fine * octavesPerPixel ) );
            refresh();
            if ( const auto* band = findBand ( dragHit.slot ) )
                tooltip = FrequencyUtils::formatFrequency ( dragHit.leftEdge ? band->leftFreqHz : band->rightFreqHz );
            break;
        }

        case Drag::dot:
        {
            // Up and down for the level or left and right for the frequency,
            // whichever comes first; Alt does both at once.
            const bool both = e.mods.isAltDown();
            if ( ! both && ! axisChosen )
            {
                if ( offset.getDistanceFromOrigin() < 4.0f )
                    break;
                axisChosen = true;
                horizontal = std::abs ( offset.x ) > std::abs ( offset.y );
            }
            tooltip.clear();
            if ( both || horizontal )
            {
                bandManager.moveBands ( dragStart, selectedSlots, offset.x * fine * octavesPerPixel );
                refresh();
                if ( const auto* band = findBand ( dragHit.slot ) )
                    tooltip = FrequencyUtils::formatFrequency ( centreOf ( *band ) ) + ( both ? "  " : "" );
            }
            if ( both || ! horizontal )
            {
                shiftSelected ( BandID::outputGain, -offset.y * fine * 2.0f * extentDb / static_cast<float> ( juce::jmax ( 1, getHeight() ) ) );
                tooltip << signedDb ( valueOf ( BandID::outputGain ) );
            }
            break;
        }

        case Drag::width:
            if ( ! axisChosen && ! wasSelected )
                selectSlot ( dragHit.slot );
            axisChosen = true;      // it is a drag, not a click
            changeWidth ( dragStart, ( offset.x - offset.y ) * fine * 2.0f * octavesPerPixel );
            if ( const auto* band = findBand ( dragHit.slot ) )
                tooltip = juce::String ( std::log2 ( band->rightFreqHz / band->leftFreqHz ), 2 ) + " octaves";
            break;

        case Drag::threshold:
            shiftSelected ( BandID::threshold, ( yToLevel ( e.position.y ) - yToLevel ( e.mouseDownPosition.y ) ) * fine );
            break;

        case Drag::range:
            shiftSelected ( BandID::range, ( yToDb ( e.position.y ) - yToDb ( e.mouseDownPosition.y ) ) * fine );
            tooltip = "Range " + signedDb ( valueOf ( BandID::range ) );
            break;

        case Drag::marquee:
        {
            // From where the button went down to the mouse
            mousePos = e.mouseDownPosition;
            const juce::Rectangle<float> area ( e.mouseDownPosition, e.position );
            int mask = marqueeBase;
            for ( const auto& band : bands )
                if ( const float x = dotOf ( band ).x; x >= area.getX() && x <= area.getRight() )
                    mask |= 1 << band.slotIndex;
            setSelection ( mask, primarySlot );
            break;
        }

        case Drag::scale:
        {
            // Sideways moves along the scale, up and down zooms
            const double width = dragViewHi - dragViewLo;
            const double zoomed = juce::jlimit ( 0.1, 1.0, width * std::exp2 ( offset.y * 0.01 ) );
            const double part = e.mouseDownPosition.x / juce::jmax ( 1, getWidth() );
            const double lo = dragViewLo + part * ( width - zoomed ) - offset.x / juce::jmax ( 1, getWidth() ) * zoomed;
            setView ( lo, lo + zoomed );
            break;
        }

        case Drag::solo:
        case Drag::mute:
        case Drag::none:
            break;
    }

    refresh();
    repaint();
}

void MultibandDisplay::mouseUp ( const juce::MouseEvent& e )
{
    const auto was = drag;
    const bool held = juce::Time::getMillisecondCounter() - dragStartTime > kHoldMs;
    const int slot = dragHit.slot;
    const bool toggled = was == Drag::width && ! axisChosen && wasSelected;
    endDrag();
    if ( toggled )
        setSelection ( selectedSlots & ~( 1 << slot ), -1 );

    if ( ( was == Drag::solo || was == Drag::mute ) && held )
        toggleListening ( was == Drag::solo ? BandID::solo : BandID::mute, slot, false );   // held: only for a moment
    else if ( was == Drag::marquee && onSelectionChanged )
        onSelectionChanged();
    else if ( was == Drag::gap )
    {
        if ( newBandAt ( xToFrequency ( e.position.x ) ) )
            createBand ( xToFrequency ( e.position.x ) );
        else
            setSelection ( 0, -1 );
    }

    refresh();
    mousePos = e.position;
    hover = mouseInside || getLocalBounds().toFloat().contains ( e.position ) ? hitTest ( mousePos ) : Hit {};
    updateCursor();
    repaint();
}

void MultibandDisplay::mouseDoubleClick ( const juce::MouseEvent& e )
{
    endDrag();
    if ( dragHit.target == Target::scale )
        setView ( 0.0, 1.0 );
    else
        typeFor ( dragHit, e.position );
}

void MultibandDisplay::mouseWheelMove ( const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel )
{
    const float amount = ( std::abs ( wheel.deltaY ) > std::abs ( wheel.deltaX ) ? wheel.deltaY : wheel.deltaX ) * ( wheel.isReversed ? -1.0f : 1.0f );
    refresh();
    const auto hit = hitTest ( e.position );
    if ( hit.target == Target::scale || hit.slot < 0 || drag != Drag::none )
    {
        if ( hit.target == Target::scale )
            zoom ( std::exp2 ( amount * 2.0f ), e.position.x );
        if ( wheelStepEnds == 0 )
            return;
    }

    // The width of the band under the mouse, or of all selected ones
    if ( wheelStepEnds == 0 )
    {
        if ( ( selectedSlots >> hit.slot & 1 ) == 0 )
            selectSlot ( hit.slot );
        beginDrag ( Drag::width );
    }
    wheelStepEnds = juce::Time::getMillisecondCounter() + 400;      // turning on is the same undo step
    changeWidth ( bands, amount * ( e.mods.isShiftDown() ? 0.2f : 1.0f ) );
    if ( const auto* band = findBand ( primarySlot ) )
        tooltip = juce::String ( std::log2 ( band->rightFreqHz / band->leftFreqHz ), 2 ) + " octaves";
}

//==============================================================================
// Keyboard and typing
//==============================================================================

bool MultibandDisplay::keyPressed ( const juce::KeyPress& key )
{
    refresh();
    const auto code = key.getKeyCode();
    const float fine = key.getModifiers().isShiftDown() ? 0.2f : 1.0f;
    if ( key == juce::KeyPress ( 'a', juce::ModifierKeys::commandModifier, 0 ) )
    {
        int all = 0;
        for ( const auto& band : bands )
            all |= 1 << band.slotIndex;
        setSelection ( all, primarySlot );
        return true;
    }
    if ( findBand ( primarySlot ) == nullptr )
        return false;
    if ( code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey ) { deleteSelectedBands(); return true; }
    if ( code == juce::KeyPress::escapeKey ) { setSelection ( 0, -1 ); return true; }
    if ( code == juce::KeyPress::returnKey ) { typeFrequency ( primarySlot ); return true; }
    if ( code == juce::KeyPress::upKey )     { nudgeSelected ( 0.5f * fine, 0.0f ); return true; }
    if ( code == juce::KeyPress::downKey )   { nudgeSelected ( -0.5f * fine, 0.0f ); return true; }
    if ( code == juce::KeyPress::leftKey )   { nudgeSelected ( 0.0f, -fine / 12.0f ); return true; }
    if ( code == juce::KeyPress::rightKey )  { nudgeSelected ( 0.0f, fine / 12.0f ); return true; }
    if ( code == juce::KeyPress::tabKey )
    {
        const int count = static_cast<int> ( bands.size() );
        const int next = ( positionOf ( primarySlot ) + ( key.getModifiers().isShiftDown() ? count - 1 : 1 ) ) % count;
        selectSlot ( bands[static_cast<size_t> ( next )].slotIndex );
        return true;
    }
    return false;
}

void MultibandDisplay::closeEditor()
{
    // The editor may be calling us: let it finish first
    if ( editor != nullptr )
    {
        editor->onFocusLost = nullptr;
        editor->setVisible ( false );
        juce::MessageManager::callAsync ( [old = std::shared_ptr<juce::TextEditor> ( std::move ( editor ) )] {} );
    }
}

void MultibandDisplay::typeValue ( juce::Point<float> where, const juce::String& text, std::function<void ( const juce::String& )> apply )
{
    closeEditor();
    editor = std::make_unique<juce::TextEditor>();
    editor->setFont ( pfs::Fonts::getMono ( 13.0f ) );
    editor->setJustification ( juce::Justification::centred );
    editor->setColour ( juce::TextEditor::backgroundColourId, ColourPalette::background );
    editor->setColour ( juce::TextEditor::textColourId, ColourPalette::textBright );
    editor->setColour ( juce::TextEditor::outlineColourId, ColourPalette::knobIndicator );
    editor->setColour ( juce::TextEditor::focusedOutlineColourId, ColourPalette::knobIndicator );
    editor->setText ( text, false );
    editor->onReturnKey = [this, apply = std::move ( apply )]
    {
        const auto typed = editor->getText().trim();
        closeEditor();
        if ( typed.isNotEmpty() )
            apply ( typed );
        refresh();
    };
    editor->onEscapeKey = editor->onFocusLost = [this] { closeEditor(); };
    addAndMakeVisible ( *editor );
    editor->setBounds ( juce::Rectangle<int> ( 90, 22 ).withCentre ( where.toInt() ).constrainedWithin ( getLocalBounds() ) );
    editor->selectAll();
    editor->grabKeyboardFocus();
}

void MultibandDisplay::typeFrequency ( int slot )
{
    const auto* band = findBand ( slot );
    if ( band == nullptr )
        return;
    const float centre = centreOf ( *band );
    typeValue ( dotOf ( *band ).translated ( 0.0f, -24.0f ), FrequencyUtils::formatFrequency ( centre ), [this, centre] ( const juce::String& text )
    {
        if ( const auto freq = FrequencyUtils::parseFrequency ( text, centre ) )
            nudgeSelected ( 0.0f, std::log2 ( juce::jlimit ( Constants::kMinFrequency, Constants::kMaxFrequency, *freq ) / centre ) );
    } );
}

void MultibandDisplay::typeFor ( const Hit& hit, juce::Point<float> where )
{
    const auto* band = findBand ( hit.slot );
    if ( band == nullptr )
        return;

    const auto number = [&] ( const juce::String& suffix )
    {
        const float value = processor.getAPVTS().getRawParameterValue ( ParameterIDs::bandParam ( hit.slot, suffix ) )->load();
        typeValue ( where, pfs::ValueText::fixed ( value, 1 ), [this, suffix] ( const juce::String& text )
        {
            if ( text.containsAnyOf ( "0123456789" ) )
                setSelected ( suffix, text.getFloatValue() );
        } );
    };

    if ( hit.target == Target::dot )            number ( BandID::outputGain );
    else if ( hit.target == Target::threshold ) number ( BandID::threshold );
    else if ( hit.target == Target::range )     number ( BandID::range );
    else if ( hit.target == Target::edge )
    {
        const float current = hit.leftEdge ? band->leftFreqHz : band->rightFreqHz;
        typeValue ( where, FrequencyUtils::formatFrequency ( current ), [this, hit, current] ( const juce::String& text )
        {
            if ( const auto freq = FrequencyUtils::parseFrequency ( text, current ) )
                bandManager.setBandEdge ( bandManager.getPositionOfSlot ( hit.slot ), hit.leftEdge, *freq );
        } );
    }
}

//==============================================================================
// Menus
//==============================================================================

void MultibandDisplay::showRangeMenu()
{
    auto& view = processor.getViewSettings();
    juce::Component::SafePointer<MultibandDisplay> safe ( this );
    juce::PopupMenu menu;
    menu.addSectionHeader ( "Gain scale" );
    menu.addItem ( "Automatic", true, view.displayRange == 0, [&view] { view.displayRange = 0; } );
    for ( int range : { 3, 6, 12, 30 } )
        menu.addItem ( juce::String::charToString ( 0x00b1 ) + juce::String ( range ) + " dB", true, view.displayRange == range,
                       [&view, range] { view.displayRange = range; } );
    menu.addSeparator();
    menu.addItem ( "Show the whole spectrum", viewHi - viewLo < 0.999, false, [safe] { if ( safe != nullptr ) safe->setView ( 0.0, 1.0 ); } );
    menu.showMenuAsync ( juce::PopupMenu::Options().withMousePosition() );
}

void MultibandDisplay::showSlopeMenu ( const Hit& edge )
{
    const auto* band = findBand ( edge.slot );
    if ( band == nullptr )
        return;
    const int current = edge.leftEdge ? band->leftSlope : band->rightSlope;
    juce::Component::SafePointer<MultibandDisplay> safe ( this );
    juce::PopupMenu menu;
    menu.addSectionHeader ( "Slope of this edge" );
    for ( int slope = 0; slope < Constants::NumSlopes; ++slope )
        menu.addItem ( juce::String ( slopeNames[slope] ) + " dB/oct", true, slope == current, [safe, edge, slope]
        {
            if ( safe != nullptr )
                safe->bandManager.setEdgeSlope ( safe->bandManager.getPositionOfSlot ( edge.slot ), edge.leftEdge, slope );
        } );
    menu.addSeparator();
    menu.addItem ( "Use it for all edges", [safe, current]
    {
        if ( safe == nullptr )
            return;
        auto& undo = safe->processor.getParameterUndo();
        undo.performAsOneStep ( [&]
        {
            for ( int i = 0; i < safe->bandManager.getNumActiveBands(); ++i )
                for ( bool left : { true, false } )
                    safe->bandManager.setEdgeSlope ( i, left, current );
        } );
    } );
    menu.showMenuAsync ( juce::PopupMenu::Options().withMousePosition() );
}

void MultibandDisplay::showBandMenu ( int slot )
{
    const auto& bp = params.bands[static_cast<size_t> ( slot )];
    juce::Component::SafePointer<MultibandDisplay> safe ( this );
    const auto item = [safe] ( juce::PopupMenu& menu, const juce::String& text, bool ticked, std::function<void ( MultibandDisplay& )> action, bool enabled = true )
    {
        menu.addItem ( text, enabled, ticked, [safe, action = std::move ( action )] { if ( safe != nullptr ) action ( *safe ); } );
    };
    const auto toggle = [&] ( juce::PopupMenu& menu, const juce::String& text, const juce::String& suffix, bool on, bool shownInverted = false )
    {
        item ( menu, text, on != shownInverted, [suffix, on] ( MultibandDisplay& d ) { d.setSelected ( suffix, on ? 0.0f : 1.0f ); } );
    };

    juce::PopupMenu menu;
    toggle ( menu, "Bypass", BandID::enabled, bp.enabled, true );
    toggle ( menu, "Expand", BandID::mode, bp.expandMode );
    toggle ( menu, "Automatic gain", BandID::autoGain, bp.autoGain );
    toggle ( menu, "Mid/side", BandID::stereoMode, bp.stereoMode == 1 );
    menu.addSeparator();
    toggle ( menu, "Solo", BandID::solo, bp.solo );
    toggle ( menu, "Mute", BandID::mute, bp.mute );
    toggle ( menu, "Listen to the trigger", BandID::audition, bp.audition );
    menu.addSeparator();
    item ( menu, "Type its frequency...", false, [slot] ( MultibandDisplay& d ) { d.typeFrequency ( slot ); } );

    juce::PopupMenu copy;
    for ( size_t i = 0; i < bands.size(); ++i )
        if ( const int target = bands[i].slotIndex; target != slot )
            item ( copy, "Band " + juce::String ( static_cast<int> ( i ) + 1 ), false,
                   [slot, target] ( MultibandDisplay& d ) { d.processor.getPresetManager().copyBand ( slot, target ); } );
    menu.addSubMenu ( "Copy settings to", copy, bands.size() > 1 );
    item ( menu, "Unsnap", false, [slot] ( MultibandDisplay& d )
    {
        d.processor.getParameterUndo().performAsOneStep ( [&]
        {
            const int position = d.bandManager.getPositionOfSlot ( slot );
            d.bandManager.unsnapEdge ( position );
            d.bandManager.unsnapEdge ( position - 1 );
        } );
    } );
    menu.addSeparator();
    item ( menu, "Select all", false, [] ( MultibandDisplay& d ) { d.keyPressed ( juce::KeyPress ( 'a', juce::ModifierKeys::commandModifier, 0 ) ); } );
    item ( menu, "Delete", false, [] ( MultibandDisplay& d ) { d.deleteSelectedBands(); } );
    menu.showMenuAsync ( juce::PopupMenu::Options().withMousePosition() );
}
