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
#include "../../utils/FrequencyUtils.h"
#include <pfs_core/pfs_core.h>
#include "../../parameters/ParameterIDs.h"

//==============================================================================
namespace
{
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
}

//==============================================================================
MultibandDisplay::MultibandDisplay()
{
    setOpaque ( true );
    smoothedLevel.fill ( kLevelFloorDB );

    spectrumFrequencies.resize ( kSpectrumPoints );
    for ( int i = 0; i < kSpectrumPoints; ++i )
        spectrumFrequencies[static_cast<size_t> ( i )] =
            MathUtils::normalizedToFrequency ( static_cast<float> ( i ) / static_cast<float> ( kSpectrumPoints - 1 ) );

    visualiserPre.prepare ( kSpectrumPoints, Constants::kAnalyzerMinDB, Constants::kAnalyzerMaxDB );
    visualiserPost.prepare ( kSpectrumPoints, Constants::kAnalyzerMinDB, Constants::kAnalyzerMaxDB );

    // Raw FFT frames arrive here unsmoothed, so smooth them for display
    visualiserPre.setSmoothing ( 0.75f );
    visualiserPost.setSmoothing ( 0.75f );
}

MultibandDisplay::~MultibandDisplay()
{
    stopTimer();
}

//==============================================================================
void MultibandDisplay::setProcessor ( AdvancedMBProcessor* p )
{
    processor = p;

    if ( processor != nullptr )
        startTimerHz ( Constants::kUITimerHz );
    else
        stopTimer();
}

//==============================================================================
// Coordinate helpers
//==============================================================================

float MultibandDisplay::frequencyToX ( float freq ) const
{
    return MathUtils::frequencyToX ( freq, static_cast<float> ( getWidth() ) );
}

float MultibandDisplay::xToFrequency ( float x ) const
{
    return MathUtils::xToFrequency ( x, static_cast<float> ( getWidth() ) );
}

float MultibandDisplay::dbToY ( float dB ) const
{
    return MathUtils::gainToY ( dB, static_cast<float> ( getHeight() ), minDB, maxDB );
}

float MultibandDisplay::spectrumDbToY ( float dBFS ) const
{
    return MathUtils::gainToY ( dBFS, static_cast<float> ( getHeight() ),
                                Constants::kAnalyzerMinDB, Constants::kAnalyzerMaxDB );
}

float MultibandDisplay::yToDb ( float y ) const
{
    return MathUtils::yToGain ( y, static_cast<float> ( getHeight() ), minDB, maxDB );
}

//==============================================================================
// Timer
//==============================================================================

void MultibandDisplay::timerCallback()
{
    if ( clashMonitor != nullptr && isShowing() )    // a hidden window should not keep all tracks analysing
        clashMonitor->update();

    // Smooth per-band GR values for visualization
    if ( processor != nullptr && bandManager != nullptr )
    {
        const auto& bands = bandManager->getActiveBands();

        for ( int b = 0; b < static_cast<int> ( bands.size() ); ++b )
        {
            int slot = bands[static_cast<size_t> ( b )].slotIndex;
            float rawGR = processor->getBandGainReduction ( slot );

            // Asymmetric smoothing: fast when the gain change grows (cut or
            // boost), slow when it falls back towards 0 dB
            auto& gr = smoothedGR[static_cast<size_t> ( slot )];
            float alpha = ( std::abs ( rawGR ) > std::abs ( gr ) )
                            ? kGRSmoothingAttack : kGRSmoothingRelease;
            gr += ( rawGR - gr ) * alpha;

            // Detector level: fast rise, slower fall, like a peak meter
            auto& lvl = smoothedLevel[static_cast<size_t> ( slot )];
            float rawLevel = juce::jmax ( kLevelFloorDB, processor->getBandDetectorLevel ( slot ) );
            lvl += ( rawLevel - lvl ) * ( rawLevel > lvl ? 0.6f : 0.15f );
        }
    }

    updateSpectrum();
    updateDisplayRange();
    repaint();
}

//==============================================================================
// Paint
//==============================================================================

void MultibandDisplay::paint ( juce::Graphics& g )
{
    drawBackground ( g );
    drawGrid ( g );
    drawBandRegions ( g );   // translucent band tints sit behind the spectrum
    drawSpectrum ( g );
    drawClashes ( g );
    drawThresholds ( g );
    drawGainReduction ( g );
    drawRangeRegions ( g );
    drawOutputCurve ( g );
    drawCrossovers ( g );
    drawBandControlDots ( g );
    drawBandButtons ( g );
    drawHoverPreview ( g );
    drawAxisLabels ( g );
}

void MultibandDisplay::drawClashes ( juce::Graphics& g )
{
    if ( clashMonitor == nullptr || processor == nullptr )
        return;

    const pfs::ClashOverlay::Axes axes {
        getLocalBounds().toFloat(),
        [this] ( float hz ) { return frequencyToX ( hz ); },
        [this] ( float db ) { return spectrumDbToY ( db ); }
    };
    const auto colours = ColourPalette::clashColours();
    if ( processor->getTrackLink().isShownOnGraph() )
        pfs::ClashOverlay::paint ( g, *clashMonitor, axes, colours );
    if ( getSelectedClash )
        if ( const auto* clash = getSelectedClash() )
            pfs::ClashOverlay::paintSelection ( g, *clash, axes, colours );
}

void MultibandDisplay::resized()
{
    // Nothing extra needed - coordinate helpers use live getWidth/Height.
}

//==============================================================================
// Layer 1 - Background
//==============================================================================

void MultibandDisplay::drawBackground ( juce::Graphics& g )
{
    g.fillAll ( ColourPalette::curveArea );
}

//==============================================================================
// Layer 2 - Grid
//==============================================================================

void MultibandDisplay::drawGrid ( juce::Graphics& g )
{
    const auto w = static_cast<float> ( getWidth() );
    const auto h = static_cast<float> ( getHeight() );

    // Frequency grid lines (log-spaced)
    const float freqLines[] = { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f,
                                 2000.0f, 5000.0f, 10000.0f, 20000.0f };

    for ( auto freq : freqLines )
    {
        float x = frequencyToX ( freq );
        bool major = ( freq == 100.0f || freq == 1000.0f || freq == 10000.0f );
        g.setColour ( major ? ColourPalette::gridLineStrong : ColourPalette::gridLine );
        g.drawVerticalLine ( juce::roundToInt ( x ), 0.0f, h );
    }

    // dB grid lines (horizontal)
    for ( float dB = minDB; dB <= maxDB; dB += 6.0f )
    {
        float y = dbToY ( dB );
        bool major = ( dB == 0.0f || dB == -12.0f || dB == -24.0f || dB == -48.0f );
        g.setColour ( major ? ColourPalette::gridLineStrong : ColourPalette::gridLine );
        g.drawHorizontalLine ( juce::roundToInt ( y ), 0.0f, w );
    }
}

//==============================================================================
// Layer 3 - Spectrum analyser
//==============================================================================

void MultibandDisplay::updateSpectrum()
{
    const float dt = 1.0f / static_cast<float> ( Constants::kUITimerHz );

    if ( processor == nullptr )
        return;

    auto feed = [this] ( FFTProcessor& fft, pfs::SpectrumVisualiser& vis )
    {
        auto& buf = fft.getMagnitudeBuffer();
        if ( ! buf.swapRead() )
            return;

        const double sr = fft.getSampleRate();
        if ( sr <= 0.0 )
            return;

        const int fftSize = FFTProcessor::getFFTSize ( buf.getReadPointer() );
        const float binWidth = static_cast<float> ( sr / static_cast<double> ( fftSize ) );
        pfs::SpectrumVisualiser::resampleBins ( buf.getReadPointer(), fftSize / 2 + 1, binWidth,
                                                spectrumFrequencies, Constants::kAnalyzerMinDB,
                                                spectrumScratch );
        vis.pushFrame ( spectrumScratch.data(), static_cast<int> ( spectrumScratch.size() ) );
        vis.pushRawBins ( buf.getReadPointer(), fftSize / 2 + 1, binWidth );
    };

    const int mode = processor->getParameterAttachment().getAnalyzerMode();
    const bool showPre  = ( mode == Constants::AnalyzerPre  || mode == Constants::AnalyzerPrePost );
    const bool showPost = ( mode == Constants::AnalyzerPost || mode == Constants::AnalyzerPrePost );

    if ( showPre )  feed ( processor->getPreFFT(),  visualiserPre );
    else            visualiserPre.clear();

    if ( showPost ) feed ( processor->getPostFFT(), visualiserPost );
    else            visualiserPost.clear();

    visualiserPre.tick ( dt );
    visualiserPost.tick ( dt );
}

void MultibandDisplay::setSpectrumGrab ( bool held )
{
    if ( spectrumGrabHeld == held )
        return;

    spectrumGrabHeld = held;
    visualiserPre.setFrozen ( held );
    visualiserPost.setFrozen ( held );
    repaint();
}

pfs::SpectrumVisualiser::Style MultibandDisplay::preStyle() const
{
    pfs::SpectrumVisualiser::Style st;
    st.accent = ColourPalette::spectrumPre.withAlpha ( 1.0f );
    st.fillTopAlpha = 0.22f;
    st.strokeAlpha = 0.35f;
    st.strokeWidth = 1.0f;
    st.trails = false;
    st.peakHold = false;
    return st;
}

pfs::SpectrumVisualiser::Style MultibandDisplay::postStyle() const
{
    pfs::SpectrumVisualiser::Style st;
    st.badgeOffset = { 56.0f, 8.0f };   // clear of the dB scale on the left
    st.accent = ColourPalette::spectrumPost.withAlpha ( 1.0f );
    return st;
}

void MultibandDisplay::drawSpectrum ( juce::Graphics& g )
{
    if ( processor == nullptr )
        return;

    auto area = getLocalBounds().toFloat();
    visualiserPre.paint ( g, area, preStyle() );
    visualiserPost.paint ( g, area, postStyle() );

    // While the mouse is held, label the loudest peaks of whichever
    // spectrum is shown (post preferred)
    const auto& labelled = visualiserPost.hasAnyData() ? visualiserPost : visualiserPre;
    labelled.paintFrozenOverlay ( g, area, postStyle(), [this] ( int i )
    {
        return spectrumFrequencies[static_cast<size_t> ( juce::jlimit ( 0, kSpectrumPoints - 1, i ) )];
    } );
}

//==============================================================================
// Layer 4 - Band regions (coloured fills between crossovers)
//==============================================================================

void MultibandDisplay::drawBandRegions ( juce::Graphics& g )
{
    if ( processor == nullptr || bandManager == nullptr )
        return;

    const int numBands = bandManager->getNumActiveBands();
    const auto& bands = bandManager->getActiveBands();

    if ( numBands < 1 )
        return;

    const float h = static_cast<float> ( getHeight() );

    for ( int b = 0; b < numBands; ++b )
    {
        float x0 = frequencyToX ( bands[static_cast<size_t> ( b )].leftFreqHz );
        float x1 = frequencyToX ( bands[static_cast<size_t> ( b )].rightFreqHz );

        juce::Colour fill = bandFillColours[bands[static_cast<size_t> ( b )].slotIndex % Constants::kMaxBands];

        if ( b == selectedBand )
            fill = fill.brighter ( 0.3f );

        g.setColour ( fill );
        g.fillRect ( x0, 0.0f, x1 - x0, h );
    }
}

//==============================================================================
// Layer 4a - Per-band threshold line and detector level
//
// Drawn on the analyser's dBFS axis so the threshold sits where the music
// is: the solid bar is the band's own detector level (what the threshold is
// compared against) and the dashed line is the threshold. When the band is
// working, the gap between them fills in, so you can see at a glance whether
// the threshold is doing anything.
//==============================================================================

void MultibandDisplay::drawThresholds ( juce::Graphics& g )
{
    if ( processor == nullptr || bandManager == nullptr )
        return;

    auto params = processor->getParameterAttachment().getCurrentParameters();
    const auto& bands = bandManager->getActiveBands();
    const int numBands = static_cast<int> ( bands.size() );

    for ( auto& r : thresholdLabelRects )
        r = {};

    for ( int b = 0; b < numBands; ++b )
    {
        const auto& band = bands[static_cast<size_t> ( b )];
        const int slot = band.slotIndex;

        if ( slot < 0 || slot >= Constants::kMaxBands || ! params.bands[slot].enabled )
            continue;

        const auto& bp = params.bands[slot];
        const float x0 = frequencyToX ( band.leftFreqHz ) + 1.0f;
        const float x1 = frequencyToX ( band.rightFreqHz ) - 1.0f;

        if ( x1 - x0 < 6.0f )
            continue;

        const juce::Colour bandCol = bandColours[slot % Constants::kMaxBands];
        const bool emphasised = ( b == selectedBand || b == hoveredThreshold || b == draggingThresholdBand );

        const float thrY = spectrumDbToY ( bp.threshold );
        const float level = smoothedLevel[static_cast<size_t> ( slot )];
        const float lvlY = spectrumDbToY ( level );

        // Which side of the threshold makes this band act?
        //   downward compression / upward expansion -> above it
        //   upward compression / downward expansion -> below it
        const bool upward = bp.range > 0.0f;
        const bool actsAbove = ( bp.expandMode == upward );
        const bool hasRange = std::abs ( bp.range ) >= 0.05f && bp.ratio > 1.0f;
        const bool active = hasRange && level > kLevelFloorDB + 1.0f
                            && ( actsAbove ? level > bp.threshold : level < bp.threshold );

        // 1. Fill between threshold and level while the band is working
        if ( active )
        {
            auto fillRect = juce::Rectangle<float>::leftTopRightBottom (
                x0, std::min ( thrY, lvlY ), x1, std::max ( thrY, lvlY ) );
            g.setColour ( bandCol.interpolatedWith ( ColourPalette::gainReduction, 0.35f ).withAlpha ( 0.22f ) );
            g.fillRect ( fillRect );
        }

        // 2. Detector level bar
        if ( level > kLevelFloorDB + 1.0f )
        {
            g.setColour ( bandCol.withAlpha ( active ? 0.95f : 0.55f ) );
            g.fillRect ( juce::Rectangle<float> ( x0, lvlY - 1.0f, x1 - x0, 2.0f ) );
        }

        // 3. Threshold line (dashed), thicker when hovered / dragged / selected
        const float thickness = emphasised ? 2.0f : 1.25f;
        const float dashes[] = { 6.0f, 4.0f };
        g.setColour ( bandCol.brighter ( 0.3f ).withAlpha ( emphasised ? 1.0f : 0.75f ) );
        fillDashedLine ( g, juce::Line<float> ( x0, thrY, x1, thrY ), dashes[0], dashes[1], thickness );

        // 4. Value label at the right end of the line
        g.setFont ( pfs::Fonts::getBody ( 10.0f ) );
        juce::String text = "THR " + pfs::ValueText::fixed (bp.threshold, 1) + " dBFS";
        if ( ! hasRange )
            text << ( bp.ratio <= 1.0f ? "  (ratio 1:1)" : "  (range 0)" );
        auto& cache = thresholdLabelCache[static_cast<size_t> ( slot )];
        if ( cache.text != text )
        {
            cache.text = text;
            cache.width = juce::roundToInt ( juce::GlyphArrangement::getStringWidth ( g.getCurrentFont(), text ) ) + 8;
        }
        const int textW = cache.width;

        if ( x1 - x0 > static_cast<float> ( textW ) + 4.0f )
        {
            auto labelRect = juce::Rectangle<float> ( x1 - static_cast<float> ( textW ) - 2.0f,
                                                      thrY - 15.0f, static_cast<float> ( textW ), 13.0f );
            if ( labelRect.getY() < 2.0f )
                labelRect.setY ( thrY + 3.0f );

            if ( b < Constants::kMaxBands )
                thresholdLabelRects[static_cast<size_t> ( b )] = labelRect;

            g.setColour ( ColourPalette::background.withAlpha ( 0.7f ) );
            g.fillRoundedRectangle ( labelRect, 3.0f );
            g.setColour ( bandCol.brighter ( 0.4f ) );
            g.drawText ( text, labelRect, juce::Justification::centred, false );
        }
    }
}

int MultibandDisplay::thresholdLineAtPoint ( juce::Point<float> point ) const
{
    if ( processor == nullptr || bandManager == nullptr )
        return -1;

    auto params = processor->getParameterAttachment().getCurrentParameters();
    const auto& bands = bandManager->getActiveBands();
    constexpr float hitTolerance = 5.0f;

    for ( int b = 0; b < static_cast<int> ( bands.size() ); ++b )
    {
        const auto& band = bands[static_cast<size_t> ( b )];
        const int slot = band.slotIndex;

        if ( slot < 0 || slot >= Constants::kMaxBands || ! params.bands[slot].enabled )
            continue;

        if ( point.x < frequencyToX ( band.leftFreqHz ) || point.x > frequencyToX ( band.rightFreqHz ) )
            continue;

        if ( std::abs ( point.y - spectrumDbToY ( params.bands[slot].threshold ) ) < hitTolerance )
            return b;

        // The "THR" label is a grab handle too
        if ( b < Constants::kMaxBands && thresholdLabelRects[static_cast<size_t> ( b )].contains ( point ) )
            return b;
    }

    return -1;
}

void MultibandDisplay::hitThresholdOrDot ( juce::Point<float> point, int& thresholdHit, int& dotHit ) const
{
    thresholdHit = thresholdLineAtPoint ( point );
    dotHit = controlDotAtPoint ( point );

    if ( thresholdHit >= 0 && dotHit >= 0 )
    {
        const bool onDot = point.getDistanceFrom ( getControlDotCenter ( dotHit ) ) <= kControlDotRadius + 1.0f;

        if ( onDot )
            thresholdHit = -1;
        else
            dotHit = -1;
    }
}

//==============================================================================
// Layer 4b - Per-band gain reduction visualization
//==============================================================================

void MultibandDisplay::drawGainReduction ( juce::Graphics& g )
{
    if ( processor == nullptr || bandManager == nullptr )
        return;

    auto params = processor->getParameterAttachment().getCurrentParameters();
    const int numBands = bandManager->getNumActiveBands();
    const auto& bands = bandManager->getActiveBands();

    if ( numBands < 1 )
        return;

    const float zeroY = dbToY ( 0.0f );
    const int numPoints = 64;

    for ( int b = 0; b < numBands; ++b )
    {
        int slot = bands[static_cast<size_t> ( b )].slotIndex;

        if ( ! params.bands[slot].enabled )
            continue;

        float grDB = smoothedGR[static_cast<size_t> ( slot )];

        // Skip negligible gain change (less than 0.1 dB either way).
        // Cuts draw downward from 0 dB, upward compression/expansion boosts
        // draw upward.
        if ( std::abs ( grDB ) < 0.1f )
            continue;

        float x0 = frequencyToX ( bands[static_cast<size_t> ( b )].leftFreqHz );
        float x1 = frequencyToX ( bands[static_cast<size_t> ( b )].rightFreqHz );

        juce::Colour bandCol = bandColours[slot % Constants::kMaxBands];

        // Build a filled path from 0 dB down to the GR curve.
        // The GR curve uses the same sin² bell shape as the output curve.
        juce::Path grPath;

        // Forward pass: 0 dB line (left → right)
        grPath.startNewSubPath ( x0, zeroY );
        grPath.lineTo ( x1, zeroY );

        // Reverse pass: GR curve (right → left)
        for ( int i = numPoints; i >= 0; --i )
        {
            float t = static_cast<float> ( i ) / static_cast<float> ( numPoints );
            float x = x0 + t * ( x1 - x0 );
            float sinVal = std::sin ( juce::MathConstants<float>::pi * t );
            float shape = sinVal * sinVal;
            float dB = grDB * shape;   // negative = cut (down), positive = boost (up)
            float y = dbToY ( dB );
            grPath.lineTo ( x, y );
        }

        grPath.closeSubPath();

        // Fill with band-tinted amber/orange — semi-transparent
        // Blend band colour toward orange for a warm GR indicator
        juce::Colour grColour = bandCol.interpolatedWith (
            ColourPalette::gainReduction, 0.5f );
        g.setColour ( grColour.withAlpha ( 0.25f ) );
        g.fillPath ( grPath );

        // Stroke the GR curve bottom edge for definition
        juce::Path grEdge;

        for ( int i = 0; i <= numPoints; ++i )
        {
            float t = static_cast<float> ( i ) / static_cast<float> ( numPoints );
            float x = x0 + t * ( x1 - x0 );
            float sinVal = std::sin ( juce::MathConstants<float>::pi * t );
            float shape = sinVal * sinVal;
            float dB = grDB * shape;
            float y = dbToY ( dB );

            if ( i == 0 )
                grEdge.startNewSubPath ( x, y );
            else
                grEdge.lineTo ( x, y );
        }

        g.setColour ( grColour.withAlpha ( 0.6f ) );
        g.strokePath ( grEdge,
                       juce::PathStrokeType ( 1.5f, juce::PathStrokeType::curved ) );
    }
}

//==============================================================================
// Helper: get the output curve dB and range boundary dB at a band's centre
//==============================================================================

void MultibandDisplay::getBandCurveValues ( int bandPos,
                                             float& outputCurveDB,
                                             float& rangeBoundaryDB ) const
{
    outputCurveDB = 0.0f;
    rangeBoundaryDB = 0.0f;

    if ( processor == nullptr || bandManager == nullptr )
        return;

    const auto& bands = bandManager->getActiveBands();

    if ( bandPos < 0 || bandPos >= static_cast<int> ( bands.size() ) )
        return;

    int slot = bands[static_cast<size_t> ( bandPos )].slotIndex;
    auto params = processor->getParameterAttachment().getCurrentParameters();

    float grDB = processor->getBandGainReduction ( slot );
    float outDB = params.bands[slot].outputGain;
    float range = params.bands[slot].range;

    outputCurveDB = outDB + grDB;

    // Range boundary is anchored to outputGain (the dot).
    // Positive range → boundary above dot, negative → below.
    rangeBoundaryDB = outDB + range;
}

//==============================================================================
// Layer 5 - Range regions (curved fill between outDB and rangeBoundary curves)
//==============================================================================

void MultibandDisplay::drawRangeRegions ( juce::Graphics& g )
{
    if ( processor == nullptr || bandManager == nullptr )
        return;

    auto params = processor->getParameterAttachment().getCurrentParameters();
    const int numBands = bandManager->getNumActiveBands();
    const auto& bands = bandManager->getActiveBands();

    if ( numBands < 1 )
        return;

    const int numPoints = 64;

    for ( int b = 0; b < numBands; ++b )
    {
        int slot = bands[static_cast<size_t> ( b )].slotIndex;

        if ( ! params.bands[slot].enabled )
            continue;

        float outputCurveDB, rangeBoundaryDB;
        getBandCurveValues ( b, outputCurveDB, rangeBoundaryDB );

        float outDB = params.bands[slot].outputGain;

        float x0 = frequencyToX ( bands[static_cast<size_t> ( b )].leftFreqHz );
        float x1 = frequencyToX ( bands[static_cast<size_t> ( b )].rightFreqHz );

        juce::Colour bandCol = bandColours[slot % Constants::kMaxBands];

        // Build a closed path between the outDB curve and the
        // rangeBoundary curve.  The fill shows the range area — always
        // between outDB and outDB + range.  The dot sits at outDB
        // independently.
        juce::Path fillPath;

        // Forward pass: outDB curve (left → right)
        for ( int i = 0; i <= numPoints; ++i )
        {
            float t = static_cast<float> ( i ) / static_cast<float> ( numPoints );
            float x = x0 + t * ( x1 - x0 );
            float sinVal = std::sin ( juce::MathConstants<float>::pi * t );
            float shape = sinVal * sinVal;
            float dB = outDB * shape;
            float y = dbToY ( dB );

            if ( i == 0 )
                fillPath.startNewSubPath ( x, y );
            else
                fillPath.lineTo ( x, y );
        }

        // Reverse pass: rangeBoundary curve (right → left)
        for ( int i = numPoints; i >= 0; --i )
        {
            float t = static_cast<float> ( i ) / static_cast<float> ( numPoints );
            float x = x0 + t * ( x1 - x0 );
            float sinVal = std::sin ( juce::MathConstants<float>::pi * t );
            float shape = sinVal * sinVal;
            float dB = rangeBoundaryDB * shape;
            float y = dbToY ( dB );
            fillPath.lineTo ( x, y );
        }

        fillPath.closeSubPath();

        // Semi-transparent fill
        g.setColour ( bandCol.withAlpha ( 0.20f ) );
        g.fillPath ( fillPath );

        // Range boundary curve stroke
        juce::Path boundaryPath;

        for ( int i = 0; i <= numPoints; ++i )
        {
            float t = static_cast<float> ( i ) / static_cast<float> ( numPoints );
            float x = x0 + t * ( x1 - x0 );
            float sinVal = std::sin ( juce::MathConstants<float>::pi * t );
            float shape = sinVal * sinVal;
            float dB = rangeBoundaryDB * shape;
            float y = dbToY ( dB );

            if ( i == 0 )
                boundaryPath.startNewSubPath ( x, y );
            else
                boundaryPath.lineTo ( x, y );
        }

        bool isHoveredRange = ( hoveredRange == b );
        bool isDraggingRange = ( draggingRangeBand == b );
        float strokeWidth = ( isHoveredRange || isDraggingRange ) ? 2.0f : 1.0f;
        g.setColour ( bandCol.withAlpha ( isHoveredRange || isDraggingRange ? 0.7f : 0.45f ) );
        g.strokePath ( boundaryPath,
                       juce::PathStrokeType ( strokeWidth, juce::PathStrokeType::curved ) );
    }
}

//==============================================================================
// Layer 6 - Output curve (yellow/orange line — top edge of range fill)
//
// A single continuous line across the full display showing the top edge
// of the range area.  In gaps the line sits at 0 dB.  Within a band
// the line peaks at outDB + max(0, range) using a sin² bell shape.
// When range > 0, the yellow line sits above the dot; when range <= 0,
// it sits on the dot.
//==============================================================================

void MultibandDisplay::drawOutputCurve ( juce::Graphics& g )
{
    if ( processor == nullptr || bandManager == nullptr )
        return;

    const int numBands = bandManager->getNumActiveBands();
    const auto& bands = bandManager->getActiveBands();

    if ( numBands < 1 )
        return;

    auto params = processor->getParameterAttachment().getCurrentParameters();
    const float w = static_cast<float> ( getWidth() );

    // Pre-compute per-band data for fast lookup
    struct BandCurveData
    {
        float x0, x1;          // pixel bounds
        float peakDB;           // outputGain + gainReduction at centre
        int   slot;
        juce::Colour colour;
    };

    std::vector<BandCurveData> bandData;
    bandData.reserve ( static_cast<size_t> ( numBands ) );

    for ( int b = 0; b < numBands; ++b )
    {
        int slot = bands[static_cast<size_t> ( b )].slotIndex;

        if ( ! params.bands[slot].enabled )
            continue;

        float outDB = params.bands[slot].outputGain;
        float range = params.bands[slot].range;

        BandCurveData d;
        d.x0 = frequencyToX ( bands[static_cast<size_t> ( b )].leftFreqHz );
        d.x1 = frequencyToX ( bands[static_cast<size_t> ( b )].rightFreqHz );
        d.peakDB = outDB + std::max ( 0.0f, range );
        d.slot = slot;
        d.colour = bandColours[slot % Constants::kMaxBands];
        bandData.push_back ( d );
    }

    if ( bandData.empty() )
        return;

    // Build a single continuous path across the full width.
    // At each X we find which band (if any) we're in and compute
    // the interpolated dB value.
    juce::Path curvePath;
    // One point per 2 px: the curves are smooth humps, and each stroked
    // point costs (5 bands drew ~900-point paths twice every frame).
    const int steps = juce::jmax ( static_cast<int> ( w * 0.5f ), 120 );
    int currentBandIdx = -1;   // index into bandData

    for ( int i = 0; i <= steps; ++i )
    {
        float x = static_cast<float> ( i ) * w / static_cast<float> ( steps );
        float dB = 0.0f;
        int hitBand = -1;

        // Find which band this X falls in
        for ( int bi = 0; bi < static_cast<int> ( bandData.size() ); ++bi )
        {
            if ( x >= bandData[static_cast<size_t> ( bi )].x0 &&
                 x <= bandData[static_cast<size_t> ( bi )].x1 )
            {
                hitBand = bi;
                break;
            }
        }

        if ( hitBand >= 0 )
        {
            const auto& bd = bandData[static_cast<size_t> ( hitBand )];
            float range = bd.x1 - bd.x0;

            if ( range > 0.0f )
            {
                float t = ( x - bd.x0 ) / range;  // 0..1 across band
                float sinVal = std::sin ( juce::MathConstants<float>::pi * t );
                float shape = sinVal * sinVal;     // sin² bell: 0 at edges, 1 at center
                dB = bd.peakDB * shape;
            }
        }

        float y = dbToY ( dB );

        if ( i == 0 )
            curvePath.startNewSubPath ( x, y );
        else
            curvePath.lineTo ( x, y );

        currentBandIdx = hitBand;
    }

    // Stroke the curve with a gradient that picks up band colours.
    // For simplicity we use the first band's colour with full-width stroke,
    // then overlay per-band coloured segments on top.
    g.setColour ( ColourPalette::thresholdLine.withAlpha ( 0.5f ) );
    g.strokePath ( curvePath,
                   juce::PathStrokeType ( 2.0f, juce::PathStrokeType::curved ) );

    // Per-band coloured segments (clipped to band bounds)
    for ( const auto& bd : bandData )
    {
        juce::Path segPath;
        bool started = false;

        for ( int i = 0; i <= steps; ++i )
        {
            float x = static_cast<float> ( i ) * w / static_cast<float> ( steps );

            if ( x < bd.x0 || x > bd.x1 )
            {
                if ( started )
                    break;
                continue;
            }

            float range = bd.x1 - bd.x0;
            float dB = 0.0f;

            if ( range > 0.0f )
            {
                float t = ( x - bd.x0 ) / range;
                float sinVal = std::sin ( juce::MathConstants<float>::pi * t );
                dB = bd.peakDB * sinVal * sinVal;
            }

            float y = dbToY ( dB );

            if ( ! started )
            {
                segPath.startNewSubPath ( x, y );
                started = true;
            }
            else
            {
                segPath.lineTo ( x, y );
            }
        }

        g.setColour ( bd.colour.withAlpha ( 0.85f ) );
        g.strokePath ( segPath,
                       juce::PathStrokeType ( 2.5f, juce::PathStrokeType::curved ) );
    }
}

//==============================================================================
// Layer 6 - Crossover lines and handles (per-band left/right edges)
//==============================================================================

void MultibandDisplay::drawCrossovers ( juce::Graphics& g )
{
    if ( processor == nullptr || bandManager == nullptr )
        return;

    const int numBands = bandManager->getNumActiveBands();
    const auto& bands = bandManager->getActiveBands();

    const float h = static_cast<float> ( getHeight() );

    // Draw left and right edge lines for each band
    for ( int b = 0; b < numBands; ++b )
    {
        const auto& band = bands[static_cast<size_t> ( b )];
        juce::Colour bandCol = bandColours[band.slotIndex % Constants::kMaxBands];

        for ( int edge = 0; edge < 2; ++edge )
        {
            float freq = ( edge == 0 ) ? band.leftFreqHz : band.rightFreqHz;

            // Skip edges at spectrum boundaries
            if ( freq <= Constants::kMinFrequency + 0.5f ||
                 freq >= Constants::kMaxFrequency - 0.5f )
                continue;

            // Skip left edges that are shared with the previous band's right edge
            // (the right edge of the previous band already drew this line)
            bool isShared = false;
            if ( edge == 0 && b > 0 )
            {
                float prevRight = bands[static_cast<size_t> ( b - 1 )].rightFreqHz;
                isShared = std::abs ( freq - prevRight ) < 0.5f;
            }
            if ( isShared )
                continue;

            // Check if this right edge is shared with the next band's left edge
            bool isSharedRight = false;
            if ( edge == 1 && b + 1 < numBands )
            {
                float nextLeft = bands[static_cast<size_t> ( b + 1 )].leftFreqHz;
                isSharedRight = std::abs ( freq - nextLeft ) < 0.5f;
            }

            float x = frequencyToX ( freq );

            // Encode crossover index: band * 2 + edge (0=left, 1=right)
            int crossoverIdx = b * 2 + edge;

            // For shared boundaries, also check if the paired index is hovered/dragged
            int pairedIdx = -1;
            if ( isSharedRight )
                pairedIdx = ( b + 1 ) * 2 + 0; // next band's left edge

            bool isDragging = ( draggingCrossover == crossoverIdx ) ||
                              ( pairedIdx >= 0 && draggingCrossover == pairedIdx );
            bool isHovered  = ( hoveredCrossover == crossoverIdx ) ||
                              ( pairedIdx >= 0 && hoveredCrossover == pairedIdx );

            juce::Colour lineCol = ColourPalette::crossoverLine;
            if ( isDragging )
                lineCol = bandCol.brighter ( 0.6f );
            else if ( isHovered )
                lineCol = bandCol.brighter ( 0.3f );

            g.setColour ( lineCol );

            if ( isSharedRight )
            {
                // Shared boundary: draw solid line (not dashed)
                g.drawLine ( x, 0.0f, x, h, isHovered || isDragging ? 2.0f : 1.5f );
            }
            else
            {
                // Solo edge: draw dashed line
                const float dashLengths[] = { 6.0f, 4.0f };
                fillDashedLine ( g, juce::Line<float> ( x, 0.0f, x, h ),
                                 dashLengths[0], dashLengths[1], isHovered || isDragging ? 2.0f : 1.5f );
            }
        }
    }

    // Frequency tooltip during crossover drag
    if ( showingFreqTooltip && draggingCrossover >= 0 )
    {
        juce::String freqText = FrequencyUtils::formatFrequency ( tooltipFreq );
        g.setFont ( pfs::Fonts::getBody ( 11.0f ) );

        int textW = juce::roundToInt ( juce::GlyphArrangement::getStringWidth ( g.getCurrentFont(), freqText ) ) + 10;
        int textH = 18;
        int tx = juce::roundToInt ( tooltipX ) - textW / 2;
        int ty = juce::roundToInt ( tooltipY ) - textH - 8;

        // Clamp to display bounds
        tx = juce::jlimit ( 2, getWidth() - textW - 2, tx );
        ty = juce::jmax ( 2, ty );

        g.setColour ( ColourPalette::panelTop.withAlpha ( 0.9f ) );
        g.fillRoundedRectangle ( static_cast<float> ( tx ), static_cast<float> ( ty ),
                                  static_cast<float> ( textW ), static_cast<float> ( textH ), 3.0f );
        g.setColour ( ColourPalette::textBright );
        g.drawText ( freqText, tx, ty, textW, textH, juce::Justification::centred, false );
    }

    // Range tooltip during range boundary drag
    if ( showingRangeTooltip && draggingRangeBand >= 0 )
    {
        g.setFont ( pfs::Fonts::getBody ( 11.0f ) );

        int textW = juce::roundToInt ( juce::GlyphArrangement::getStringWidth ( g.getCurrentFont(), rangeTooltipText ) ) + 10;
        int textH = 18;
        int tx = juce::roundToInt ( tooltipX ) - textW / 2;
        int ty = juce::roundToInt ( tooltipY ) - textH - 8;

        tx = juce::jlimit ( 2, getWidth() - textW - 2, tx );
        ty = juce::jmax ( 2, ty );

        g.setColour ( ColourPalette::panelTop.withAlpha ( 0.9f ) );
        g.fillRoundedRectangle ( static_cast<float> ( tx ), static_cast<float> ( ty ),
                                  static_cast<float> ( textW ), static_cast<float> ( textH ), 3.0f );
        g.setColour ( ColourPalette::textBright );
        g.drawText ( rangeTooltipText, tx, ty, textW, textH, juce::Justification::centred, false );
    }
}

//==============================================================================
// Layer 9 - Band control dots (output gain handle)
//==============================================================================

juce::Point<float> MultibandDisplay::getControlDotCenter ( int bandPos ) const
{
    if ( bandManager == nullptr || processor == nullptr )
        return {};

    const auto& bands = bandManager->getActiveBands();

    if ( bandPos < 0 || bandPos >= static_cast<int> ( bands.size() ) )
        return {};

    const auto& band = bands[static_cast<size_t> ( bandPos )];
    auto params = processor->getParameterAttachment().getCurrentParameters();
    float centerFreq = std::sqrt ( band.leftFreqHz * band.rightFreqHz );
    float outputGain = params.bands[band.slotIndex].outputGain;

    return { frequencyToX ( centerFreq ), dbToY ( outputGain ) };
}

void MultibandDisplay::drawBandControlDots ( juce::Graphics& g )
{
    if ( processor == nullptr || bandManager == nullptr )
        return;

    auto params = processor->getParameterAttachment().getCurrentParameters();
    const int numBands = bandManager->getNumActiveBands();
    const auto& bands = bandManager->getActiveBands();

    if ( numBands < 1 )
        return;

    for ( int b = 0; b < numBands; ++b )
    {
        int slot = bands[static_cast<size_t> ( b )].slotIndex;

        if ( ! params.bands[slot].enabled )
            continue;

        auto center = getControlDotCenter ( b );
        juce::Colour bandCol = bandColours[slot % Constants::kMaxBands];
        float radius = kControlDotRadius;

        bool isHovered = ( hoveredControlDot == b );
        bool isDragging = ( draggingControlDot == b );

        if ( isHovered || isDragging )
            radius += 2.0f;

        // --- Filled dot ---
        // Outer circle in band colour
        g.setColour ( bandCol );
        g.fillEllipse ( center.x - radius, center.y - radius,
                        radius * 2.0f, radius * 2.0f );

        // Inner white circle
        float innerR = radius * 0.55f;
        g.setColour ( ColourPalette::controlDotInner );
        g.fillEllipse ( center.x - innerR, center.y - innerR,
                        innerR * 2.0f, innerR * 2.0f );
    }
}

//==============================================================================
// Layer 10 - S/M buttons on each band
//==============================================================================

void MultibandDisplay::getBandButtonRects ( int bandPos,
                                             juce::Rectangle<float>& soloRect,
                                             juce::Rectangle<float>& muteRect ) const
{
    if ( bandManager == nullptr )
        return;

    const auto& bands = bandManager->getActiveBands();

    if ( bandPos < 0 || bandPos >= static_cast<int> ( bands.size() ) )
        return;

    float x0 = frequencyToX ( bands[static_cast<size_t> ( bandPos )].leftFreqHz );
    float x1 = frequencyToX ( bands[static_cast<size_t> ( bandPos )].rightFreqHz );
    float bandCenterX = ( x0 + x1 ) * 0.5f;

    float totalW = kButtonWidth * 2.0f + kButtonSpacing;
    float startX = bandCenterX - totalW * 0.5f;

    soloRect = { startX, kButtonTopMargin, kButtonWidth, kButtonHeight };
    muteRect = { startX + kButtonWidth + kButtonSpacing, kButtonTopMargin,
                 kButtonWidth, kButtonHeight };
}

void MultibandDisplay::drawBandButtons ( juce::Graphics& g )
{
    if ( processor == nullptr || bandManager == nullptr )
        return;

    const int numBands = bandManager->getNumActiveBands();
    const auto& bands = bandManager->getActiveBands();

    if ( numBands < 1 )
        return;

    g.setFont ( pfs::Fonts::getBold ( 9.0f ) );

    for ( int b = 0; b < numBands; ++b )
    {
        int slot = bands[static_cast<size_t> ( b )].slotIndex;

        juce::Rectangle<float> soloRect, muteRect;
        getBandButtonRects ( b, soloRect, muteRect );

        // Check if band is too narrow for buttons
        float x0 = frequencyToX ( bands[static_cast<size_t> ( b )].leftFreqHz );
        float x1 = frequencyToX ( bands[static_cast<size_t> ( b )].rightFreqHz );
        if ( ( x1 - x0 ) < ( kButtonWidth * 2.0f + kButtonSpacing + 4.0f ) )
            continue;

        // Read parameter state
        juce::String soloID = ParameterIDs::bandParam ( slot, ParameterIDs::Band::audition );
        juce::String enabledID = ParameterIDs::bandParam ( slot, ParameterIDs::Band::enabled );

        bool isSolo = false;
        bool isMuted = false;

        if ( auto* p = processor->getAPVTS().getParameter ( soloID ) )
            isSolo = p->getValue() > 0.5f;

        if ( auto* p = processor->getAPVTS().getParameter ( enabledID ) )
            isMuted = p->getValue() < 0.5f;

        juce::Colour bandCol = bandColours[slot % Constants::kMaxBands];

        // Solo button
        g.setColour ( ColourPalette::buttonBackground );
        g.fillRoundedRectangle ( soloRect, 3.0f );
        g.setColour ( isSolo ? bandCol : ColourPalette::buttonInactive );
        g.drawText ( "S", soloRect, juce::Justification::centred, false );
        if ( isSolo )
        {
            g.setColour ( bandCol.withAlpha ( 0.3f ) );
            g.fillRoundedRectangle ( soloRect, 3.0f );
        }

        // Mute button
        g.setColour ( ColourPalette::buttonBackground );
        g.fillRoundedRectangle ( muteRect, 3.0f );
        g.setColour ( isMuted ? ColourPalette::gainReduction : ColourPalette::buttonInactive );
        g.drawText ( "M", muteRect, juce::Justification::centred, false );
        if ( isMuted )
        {
            g.setColour ( ColourPalette::gainReduction.withAlpha ( 0.3f ) );
            g.fillRoundedRectangle ( muteRect, 3.0f );
        }
    }
}

//==============================================================================
// Layer 11 - Hover preview for band creation
//==============================================================================

void MultibandDisplay::drawHoverPreview ( juce::Graphics& g )
{
    if ( ! showingHoverPreview )
        return;

    const float h = static_cast<float> ( getHeight() );
    float x0 = frequencyToX ( hoverLeftFreq );
    float x1 = frequencyToX ( hoverRightFreq );
    float cx = frequencyToX ( hoverFreq );

    // Subtle fill
    g.setColour ( ColourPalette::hoverPreviewFill );
    g.fillRect ( x0, 0.0f, x1 - x0, h );

    // Dashed boundary lines
    g.setColour ( ColourPalette::hoverPreviewLine );
    const float dashLengths[] = { 4.0f, 4.0f };
    fillDashedLine ( g, juce::Line<float> ( x0, 0.0f, x0, h ), dashLengths[0], dashLengths[1], 1.0f );
    fillDashedLine ( g, juce::Line<float> ( x1, 0.0f, x1, h ), dashLengths[0], dashLengths[1], 1.0f );

    // Dot at center on the 0 dB line
    float zeroY = dbToY ( 0.0f );
    g.setColour ( ColourPalette::hoverPreviewDot );
    g.fillEllipse ( cx - 4.0f, zeroY - 4.0f, 8.0f, 8.0f );
}

//==============================================================================
// Layer 9 - Axis labels
//==============================================================================

void MultibandDisplay::drawAxisLabels ( juce::Graphics& g )
{
    g.setFont ( pfs::Fonts::getBody ( 10.0f ) );
    g.setColour ( ColourPalette::axisText );

    const float h = static_cast<float> ( getHeight() );

    // Frequency labels along the bottom
    const float freqLabels[] = { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f,
                                  2000.0f, 5000.0f, 10000.0f, 20000.0f };

    for ( auto freq : freqLabels )
    {
        float x = frequencyToX ( freq );
        juce::String text = FrequencyUtils::formatFrequency ( freq );

        // Keep edge labels (e.g. 20 kHz) fully inside the display
        auto rect = juce::Rectangle<int> ( juce::roundToInt ( x ) - 30, juce::roundToInt ( h ) - 14, 60, 14 );
        auto just = juce::Justification::centred;
        if ( rect.getRight() > getWidth() - 2 )
        {
            rect = rect.withRightX ( getWidth() - 4 );
            just = juce::Justification::centredRight;
        }
        g.drawText ( text, rect, just, false );
    }

    // Level (dBFS) labels along the right edge: the scale of the spectrum,
    // the band level bars and the threshold lines. The left edge is the
    // band gain scale. Tinted differently so the two are not confused.
    {
        g.setColour ( ColourPalette::thresholdLine.withAlpha ( 0.75f ) );
        const int labelW = 52;
        const int lx = getWidth() - labelW - 4;

        for ( float dB = 0.0f; dB >= Constants::kAnalyzerMinDB + 10.0f; dB -= 12.0f )
        {
            float y = spectrumDbToY ( dB );
            int ty = juce::jlimit ( 2, getHeight() - 30, juce::roundToInt ( y ) - 7 );
            juce::String text = ( dB == 0.0f ) ? "0 dBFS" : juce::String ( juce::roundToInt ( dB ) );
            g.drawText ( text, lx, ty, labelW, 14, juce::Justification::centredRight, false );
            g.drawHorizontalLine ( juce::roundToInt ( y ), static_cast<float> ( getWidth() - 4 ),
                                   static_cast<float> ( getWidth() ) );
        }

        g.setColour ( ColourPalette::axisText );
    }

    // Gain (dB) labels along the left edge
    for ( float dB = minDB; dB <= maxDB; dB += 12.0f )
    {
        float y = dbToY ( dB );
        juce::String text = juce::String ( juce::roundToInt ( dB ) ) + " dB";

        // Sit just above the grid line so the band curves (which rest on the
        // 0 dB line) do not run through the label. Clamp inside the display.
        int ty = juce::jlimit ( 2, getHeight() - 30, juce::roundToInt ( y ) - 15 );
        g.drawText ( text, 4, ty, 44, 14, juce::Justification::centredLeft, false );
    }
}

//==============================================================================
// Gap and hover helpers
//==============================================================================

bool MultibandDisplay::getGapAtX ( float x, float& gapLeftHz, float& gapRightHz ) const
{
    if ( bandManager == nullptr )
    {
        gapLeftHz = Constants::kMinFrequency;
        gapRightHz = Constants::kMaxFrequency;
        return true;
    }

    float freq = xToFrequency ( x );
    const auto& bands = bandManager->getActiveBands();

    // Check if inside a user band
    for ( const auto& band : bands )
    {
        if ( freq >= band.leftFreqHz && freq <= band.rightFreqHz )
            return false;
    }

    // Find bounding gap
    gapLeftHz = Constants::kMinFrequency;
    gapRightHz = Constants::kMaxFrequency;

    for ( const auto& band : bands )
    {
        if ( band.rightFreqHz <= freq )
            gapLeftHz = std::max ( gapLeftHz, band.rightFreqHz );
        if ( band.leftFreqHz >= freq )
            gapRightHz = std::min ( gapRightHz, band.leftFreqHz );
    }

    return true;
}

void MultibandDisplay::computeHoverBand ( float freq, float gapLeftHz, float gapRightHz,
                                           float& bandLeftHz, float& bandRightHz ) const
{
    float halfWidthOctaves = Constants::kDefaultBandWidthOctaves * 0.5f;
    bandLeftHz  = freq / std::pow ( 2.0f, halfWidthOctaves );
    bandRightHz = freq * std::pow ( 2.0f, halfWidthOctaves );

    // Clamp to [20Hz, 20kHz] and gap
    bandLeftHz  = std::max ( bandLeftHz,  std::max ( gapLeftHz, Constants::kMinFrequency ) );
    bandRightHz = std::min ( bandRightHz, std::min ( gapRightHz, Constants::kMaxFrequency ) );
}

//==============================================================================
// Hit testing helpers
//==============================================================================

int MultibandDisplay::crossoverHandleAtPoint ( juce::Point<float> point ) const
{
    if ( processor == nullptr || bandManager == nullptr )
        return -1;

    const int numBands = bandManager->getNumActiveBands();
    const auto& bands = bandManager->getActiveBands();

    // Check each band's left and right edge handles
    for ( int b = 0; b < numBands; ++b )
    {
        const auto& band = bands[static_cast<size_t> ( b )];

        for ( int edge = 0; edge < 2; ++edge )
        {
            float freq = ( edge == 0 ) ? band.leftFreqHz : band.rightFreqHz;

            // Skip edges at spectrum boundaries
            if ( freq <= Constants::kMinFrequency + 0.5f ||
                 freq >= Constants::kMaxFrequency - 0.5f )
                continue;

            // For shared left edges, skip — the previous band's right edge handles it
            if ( edge == 0 && b > 0 )
            {
                float prevRight = bands[static_cast<size_t> ( b - 1 )].rightFreqHz;
                if ( std::abs ( freq - prevRight ) < 0.5f )
                    continue;
            }

            float cx = frequencyToX ( freq );

            // Hit test: horizontal distance to the line across full height
            if ( std::abs ( point.x - cx ) < kHandleHitRadius )
                return b * 2 + edge; // encode as band*2 + edge
        }
    }

    return -1;
}

int MultibandDisplay::rangeBoundaryAtPoint ( juce::Point<float> point ) const
{
    if ( processor == nullptr || bandManager == nullptr )
        return -1;

    auto params = processor->getParameterAttachment().getCurrentParameters();
    const int numBands = bandManager->getNumActiveBands();
    const auto& bands = bandManager->getActiveBands();

    if ( numBands < 1 )
        return -1;

    constexpr float hitTolerance = 8.0f;

    for ( int b = 0; b < numBands; ++b )
    {
        int slot = bands[static_cast<size_t> ( b )].slotIndex;

        if ( ! params.bands[slot].enabled )
            continue;

        float x0 = frequencyToX ( bands[static_cast<size_t> ( b )].leftFreqHz );
        float x1 = frequencyToX ( bands[static_cast<size_t> ( b )].rightFreqHz );

        if ( point.x < x0 || point.x > x1 )
            continue;

        // Compute the range boundary curve Y at the mouse's X position
        float outputCurveDB, rangeBoundaryDB;
        getBandCurveValues ( b, outputCurveDB, rangeBoundaryDB );

        float range = x1 - x0;
        if ( range <= 0.0f )
            continue;

        float t = ( point.x - x0 ) / range;
        float sinVal = std::sin ( juce::MathConstants<float>::pi * t );
        float shape = sinVal * sinVal;
        float boundaryY = dbToY ( rangeBoundaryDB * shape );

        if ( std::abs ( point.y - boundaryY ) < hitTolerance )
            return b;
    }

    return -1;
}

int MultibandDisplay::bandAtX ( float x ) const
{
    if ( processor == nullptr || bandManager == nullptr )
        return -1;

    const int numBands = bandManager->getNumActiveBands();
    const auto& bands = bandManager->getActiveBands();

    if ( numBands < 1 )
        return -1;

    for ( int b = 0; b < numBands; ++b )
    {
        float bx0 = frequencyToX ( bands[static_cast<size_t> ( b )].leftFreqHz );
        float bx1 = frequencyToX ( bands[static_cast<size_t> ( b )].rightFreqHz );

        if ( x >= bx0 && x < bx1 )
            return b;
    }

    return -1;
}

int MultibandDisplay::controlDotAtPoint ( juce::Point<float> point ) const
{
    if ( processor == nullptr || bandManager == nullptr )
        return -1;

    auto params = processor->getParameterAttachment().getCurrentParameters();
    const int numBands = bandManager->getNumActiveBands();
    const auto& bands = bandManager->getActiveBands();

    for ( int b = 0; b < numBands; ++b )
    {
        int slot = bands[static_cast<size_t> ( b )].slotIndex;

        if ( ! params.bands[slot].enabled )
            continue;

        auto center = getControlDotCenter ( b );
        float dist = point.getDistanceFrom ( center );

        if ( dist < kControlDotHitRadius )
            return b;
    }

    return -1;
}

int MultibandDisplay::smButtonAtPoint ( juce::Point<float> point, bool& isSolo ) const
{
    if ( processor == nullptr || bandManager == nullptr )
        return -1;

    const int numBands = bandManager->getNumActiveBands();
    const auto& bands = bandManager->getActiveBands();

    for ( int b = 0; b < numBands; ++b )
    {
        // Skip if band is too narrow for buttons
        float x0 = frequencyToX ( bands[static_cast<size_t> ( b )].leftFreqHz );
        float x1 = frequencyToX ( bands[static_cast<size_t> ( b )].rightFreqHz );
        if ( ( x1 - x0 ) < ( kButtonWidth * 2.0f + kButtonSpacing + 4.0f ) )
            continue;

        juce::Rectangle<float> soloRect, muteRect;
        getBandButtonRects ( b, soloRect, muteRect );

        if ( soloRect.contains ( point ) )
        {
            isSolo = true;
            return b;
        }

        if ( muteRect.contains ( point ) )
        {
            isSolo = false;
            return b;
        }
    }

    return -1;
}

//==============================================================================
// Auto-scaling dB range
//==============================================================================

void MultibandDisplay::updateDisplayRange()
{
    if ( processor == nullptr || bandManager == nullptr )
        return;

    auto params = processor->getParameterAttachment().getCurrentParameters();
    const int numBands = bandManager->getNumActiveBands();
    const auto& bands = bandManager->getActiveBands();

    // Start with symmetric defaults centered on 0 dB
    float neededMin = -36.0f;
    float neededMax = 36.0f;

    for ( int b = 0; b < numBands; ++b )
    {
        int slot = bands[static_cast<size_t> ( b )].slotIndex;

        if ( ! params.bands[slot].enabled )
            continue;

        float range = params.bands[slot].range;
        float outputGain = params.bands[slot].outputGain;
        float grDB = smoothedGR[static_cast<size_t> ( slot )];

        float rangeBoundary = outputGain + range;

        float lowestDB = std::min ( std::min ( outputGain, rangeBoundary ), grDB ) - 6.0f;
        float highestDB = std::max ( outputGain, rangeBoundary ) + 6.0f;

        neededMin = std::min ( neededMin, lowestDB );
        neededMax = std::max ( neededMax, highestDB );
    }

    // Keep 0 dB centered: take the larger absolute extent
    float extent = std::max ( std::abs ( neededMin ), std::abs ( neededMax ) );
    extent = juce::jlimit ( 24.0f, 90.0f, extent );
    targetMinDB = -extent;
    targetMaxDB = extent;

    // Smooth transition
    float alpha = 0.1f;
    minDB += ( targetMinDB - minDB ) * alpha;
    maxDB += ( targetMaxDB - maxDB ) * alpha;
}

//==============================================================================
// Cursor management
//==============================================================================

void MultibandDisplay::updateCursor()
{
    if ( hoveredCrossover >= 0 )
        setMouseCursor ( juce::MouseCursor::LeftRightResizeCursor );
    else if ( hoveredControlDot >= 0 || hoveredRange >= 0 || hoveredThreshold >= 0 )
        setMouseCursor ( juce::MouseCursor::UpDownResizeCursor );
    else if ( hoveredBand >= 0 )
        setMouseCursor ( juce::MouseCursor::PointingHandCursor );
    else if ( showingHoverPreview )
        setMouseCursor ( juce::MouseCursor::CrosshairCursor );
    else
        setMouseCursor ( juce::MouseCursor::NormalCursor );
}

//==============================================================================
// Mouse interaction
//==============================================================================

void MultibandDisplay::mouseMove ( const juce::MouseEvent& e )
{
    auto pos = e.position;

    hoveredCrossover = crossoverHandleAtPoint ( pos );
    hoveredControlDot = -1;
    hoveredThreshold = -1;
    if ( hoveredCrossover < 0 )
        hitThresholdOrDot ( pos, hoveredThreshold, hoveredControlDot );
    hoveredRange = ( hoveredCrossover < 0 && hoveredControlDot < 0 && hoveredThreshold < 0 ) ? rangeBoundaryAtPoint ( pos ) : -1;
    hoveredBand = ( hoveredCrossover < 0 && hoveredControlDot < 0 && hoveredThreshold < 0 && hoveredRange < 0 ) ? bandAtX ( pos.x ) : -1;

    // Hover preview: show when over empty space (gap)
    showingHoverPreview = false;
    if ( hoveredCrossover < 0 && hoveredControlDot < 0 && hoveredThreshold < 0 && hoveredRange < 0 && hoveredBand < 0 )
    {
        float gapLeft, gapRight;
        if ( getGapAtX ( pos.x, gapLeft, gapRight ) )
        {
            float freq = xToFrequency ( pos.x );
            float bandLeft, bandRight;
            computeHoverBand ( freq, gapLeft, gapRight, bandLeft, bandRight );

            // Only show if band would be wide enough
            float widthOctaves = std::log2 ( bandRight / bandLeft );
            if ( widthOctaves >= Constants::kMinBandWidthOctaves )
            {
                showingHoverPreview = true;
                hoverFreq = freq;
                hoverLeftFreq = bandLeft;
                hoverRightFreq = bandRight;
            }
        }
    }

    updateCursor();
    repaint();
}

void MultibandDisplay::mouseExit ( const juce::MouseEvent& )
{
    hoveredCrossover = -1;
    hoveredControlDot = -1;
    hoveredRange = -1;
    hoveredThreshold = -1;
    hoveredBand = -1;
    showingHoverPreview = false;
    setMouseCursor ( juce::MouseCursor::NormalCursor );
    repaint();
}

void MultibandDisplay::mouseDown ( const juce::MouseEvent& e )
{
    if ( processor == nullptr )
        return;

    auto pos = e.position;

    // 1. Check crossover handles first (encoded as band*2 + edge)
    int handle = crossoverHandleAtPoint ( pos );

    if ( handle >= 0 )
    {
        draggingCrossover = handle;
        draggingLeftEdge = ( handle % 2 == 0 );
        showingFreqTooltip = true;
        showingHoverPreview = false;
        return;
    }

    // 2. Check S/M buttons
    bool isSoloBtn = false;
    int btnBand = smButtonAtPoint ( pos, isSoloBtn );

    if ( btnBand >= 0 )
    {
        const auto& bands = bandManager->getActiveBands();
        int slot = bands[static_cast<size_t> ( btnBand )].slotIndex;

        juce::String paramID = isSoloBtn
            ? ParameterIDs::bandParam ( slot, ParameterIDs::Band::audition )
            : ParameterIDs::bandParam ( slot, ParameterIDs::Band::enabled );

        if ( auto* param = processor->getAPVTS().getParameter ( paramID ) )
        {
            float current = param->getValue();
            param->setValueNotifyingHost ( current > 0.5f ? 0.0f : 1.0f );
        }

        selectedBand = btnBand;

        if ( onBandSelected )
            onBandSelected ( selectedBand );

        repaint();
        return;
    }

    // 3. Check control dot (drag to change output gain)
    int thrHit = -1, dot = -1;
    hitThresholdOrDot ( pos, thrHit, dot );

    if ( dot >= 0 )
    {
        draggingControlDot = dot;
        selectedBand = dot;
        showingHoverPreview = false;

        if ( onBandSelected )
            onBandSelected ( selectedBand );

        return;
    }

    // 4. Check threshold lines (drag up/down to set the band threshold)

    if ( thrHit >= 0 )
    {
        const auto& bands = bandManager->getActiveBands();
        const int slot = bands[static_cast<size_t> ( thrHit )].slotIndex;
        auto params = processor->getParameterAttachment().getCurrentParameters();

        draggingThresholdBand = thrHit;
        selectedBand = thrHit;
        showingHoverPreview = false;
        // Keep the line under the cursor instead of jumping to it
        thresholdDragOffsetDB = params.bands[slot].threshold
                                - MathUtils::yToGain ( pos.y, static_cast<float> ( getHeight() ),
                                                       Constants::kAnalyzerMinDB, Constants::kAnalyzerMaxDB );

        if ( auto* param = processor->getAPVTS().getParameter (
                 ParameterIDs::bandParam ( slot, ParameterIDs::Band::threshold ) ) )
            param->beginChangeGesture();

        if ( onBandSelected )
            onBandSelected ( selectedBand );

        return;
    }

    // 5. Check range boundary curve
    int rangeHit = rangeBoundaryAtPoint ( pos );

    if ( rangeHit >= 0 )
    {
        draggingRangeBand = rangeHit;
        selectedBand = rangeHit;
        showingHoverPreview = false;
        showingRangeTooltip = true;

        if ( onBandSelected )
            onBandSelected ( selectedBand );

        return;
    }

    // Right-click context menu on band region
    if ( e.mods.isPopupMenu() )
    {
        int band = bandAtX ( pos.x );
        if ( band >= 0 )
            showBandContextMenu ( band );
        return;
    }

    // Left-click: select band (no toggle — panel only closes via close button or delete)
    int band = bandAtX ( pos.x );

    if ( band >= 0 )
    {
        selectedBand = band;

        if ( onBandSelected )
            onBandSelected ( selectedBand );

        // Hold-to-capture: freeze the analyser and label peaks until release
        setSpectrumGrab ( true );
        return;
    }

    // Click on empty space: create a new band
    if ( bandManager != nullptr )
    {
        float clickFreq = xToFrequency ( pos.x );
        int newSlot = bandManager->addBand ( clickFreq );

        if ( newSlot >= 0 )
        {
            const auto& bands = bandManager->getActiveBands();

            for ( int i = 0; i < static_cast<int> ( bands.size() ); ++i )
            {
                if ( bands[static_cast<size_t> ( i )].slotIndex == newSlot )
                {
                    selectedBand = i;

                    if ( onBandCreated )
                        onBandCreated ( i );

                    break;
                }
            }

            showingHoverPreview = false;
            repaint();
        }
    }
}

void MultibandDisplay::mouseDrag ( const juce::MouseEvent& e )
{
    if ( processor == nullptr )
        return;

    // Crossover dragging (per-band edge)
    if ( draggingCrossover >= 0 )
    {
        int bandPos = draggingCrossover / 2;
        bool isLeft = ( draggingCrossover % 2 == 0 );

        float newFreq = xToFrequency ( e.position.x );
        newFreq = juce::jlimit ( Constants::kMinFrequency, Constants::kMaxFrequency, newFreq );

        // Update band edge via BandManager (handles clamping)
        if ( bandManager != nullptr )
            bandManager->setBandEdge ( bandPos, isLeft, newFreq );

        tooltipFreq = newFreq;
        tooltipX = e.position.x;
        tooltipY = e.position.y;
        showingFreqTooltip = true;

        repaint();
        return;
    }

    // Control dot dragging (Y-axis → output gain)
    if ( draggingControlDot >= 0 )
    {
        float newDB = yToDb ( e.position.y );
        newDB = juce::jlimit ( Constants::kMinOutputGain, Constants::kMaxOutputGain, newDB );

        int slot = draggingControlDot;

        if ( bandManager != nullptr )
        {
            const auto& bands = bandManager->getActiveBands();

            if ( draggingControlDot < static_cast<int> ( bands.size() ) )
                slot = bands[static_cast<size_t> ( draggingControlDot )].slotIndex;
        }

        juce::String paramID = ParameterIDs::bandParam (
            slot, ParameterIDs::Band::outputGain );

        if ( auto* param = processor->getAPVTS().getParameter ( paramID ) )
            param->setValueNotifyingHost ( param->convertTo0to1 ( newDB ) );

        repaint();
        return;
    }

    // Threshold line dragging (analyser dBFS axis; Shift = fine)
    if ( draggingThresholdBand >= 0 && bandManager != nullptr )
    {
        const auto& bands = bandManager->getActiveBands();

        if ( draggingThresholdBand < static_cast<int> ( bands.size() ) )
        {
            const int slot = bands[static_cast<size_t> ( draggingThresholdBand )].slotIndex;
            const float h = static_cast<float> ( getHeight() );
            float y = e.position.y;

            if ( e.mods.isShiftDown() )
                y = e.mouseDownPosition.y + ( y - e.mouseDownPosition.y ) * 0.2f;

            float newThr = MathUtils::yToGain ( y, h, Constants::kAnalyzerMinDB, Constants::kAnalyzerMaxDB )
                           + thresholdDragOffsetDB;
            newThr = juce::jlimit ( Constants::kMinThreshold, Constants::kMaxThreshold, newThr );

            if ( auto* param = processor->getAPVTS().getParameter (
                     ParameterIDs::bandParam ( slot, ParameterIDs::Band::threshold ) ) )
                param->setValueNotifyingHost ( param->convertTo0to1 ( newThr ) );

        }

        repaint();
        return;
    }

    // Range boundary dragging
    if ( draggingRangeBand >= 0 )
    {
        int slot = draggingRangeBand;

        if ( bandManager != nullptr )
        {
            const auto& bands = bandManager->getActiveBands();

            if ( draggingRangeBand < static_cast<int> ( bands.size() ) )
                slot = bands[static_cast<size_t> ( draggingRangeBand )].slotIndex;
        }

        auto params = processor->getParameterAttachment().getCurrentParameters();

        float outDB = params.bands[slot].outputGain;

        // Mouse Y → dB at band centre (the boundary peak follows sin² shape,
        // but the user drags near the centre so we treat it as the peak value)
        float mouseDB = yToDb ( e.position.y );

        // Signed range: drag above dot → positive, below → negative
        float newRange = mouseDB - outDB;
        newRange = juce::jlimit ( Constants::kMinRange, Constants::kMaxRange, newRange );

        juce::String paramID = ParameterIDs::bandParam (
            slot, ParameterIDs::Band::range );

        if ( auto* param = processor->getAPVTS().getParameter ( paramID ) )
            param->setValueNotifyingHost ( param->convertTo0to1 ( newRange ) );

        // Update tooltip
        juce::String prefix = ( newRange >= 0.0f ) ? "+" : "";
        rangeTooltipText = "Range: " + prefix + pfs::ValueText::fixed (newRange, 1) + " dB";
        tooltipX = e.position.x;
        tooltipY = e.position.y;
        showingRangeTooltip = true;

        repaint();
    }
}

void MultibandDisplay::mouseUp ( const juce::MouseEvent& )
{
    if ( draggingThresholdBand >= 0 && processor != nullptr && bandManager != nullptr )
    {
        const auto& bands = bandManager->getActiveBands();

        if ( draggingThresholdBand < static_cast<int> ( bands.size() ) )
        {
            const int slot = bands[static_cast<size_t> ( draggingThresholdBand )].slotIndex;

            if ( auto* param = processor->getAPVTS().getParameter (
                     ParameterIDs::bandParam ( slot, ParameterIDs::Band::threshold ) ) )
                param->endChangeGesture();
        }
    }

    draggingThresholdBand = -1;
    setSpectrumGrab ( false );
    draggingCrossover = -1;
    draggingControlDot = -1;
    draggingRangeBand = -1;
    showingFreqTooltip = false;
    showingRangeTooltip = false;
    repaint();
}

//==============================================================================
// Context menu
//==============================================================================

void MultibandDisplay::showBandContextMenu ( int bandPosition )
{
    if ( processor == nullptr )
        return;

    int slot = bandPosition;

    if ( bandManager != nullptr )
    {
        const auto& bands = bandManager->getActiveBands();

        if ( bandPosition < static_cast<int> ( bands.size() ) )
            slot = bands[static_cast<size_t> ( bandPosition )].slotIndex;
    }

    auto params = processor->getParameterAttachment().getCurrentParameters();
    bool enabled = params.bands[slot].enabled;

    juce::PopupMenu menu;
    menu.addItem ( 1, enabled ? "Disable Band" : "Enable Band" );
    menu.addItem ( 2, "Audition Band" );

    menu.showMenuAsync ( juce::PopupMenu::Options(),
        [this, slot] ( int result )
        {
            if ( result == 1 )
            {
                juce::String paramID = ParameterIDs::bandParam (
                    slot, ParameterIDs::Band::enabled );

                if ( auto* param = processor->getAPVTS().getParameter ( paramID ) )
                {
                    float current = param->getValue();
                    param->setValueNotifyingHost ( current > 0.5f ? 0.0f : 1.0f );
                }
            }
            else if ( result == 2 )
            {
                juce::String paramID = ParameterIDs::bandParam (
                    slot, ParameterIDs::Band::audition );

                if ( auto* param = processor->getAPVTS().getParameter ( paramID ) )
                {
                    float current = param->getValue();
                    param->setValueNotifyingHost ( current > 0.5f ? 0.0f : 1.0f );
                }
            }
        } );
}
