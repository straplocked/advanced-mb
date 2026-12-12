/*
 * PFS shared spectrum visualiser (Advanced EQ / Compressor / MB)
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * This file is kept identical across the Advanced plugin repositories.
 * Spec: advanced-vst-design-system/handoff/specs/analyzer.md
 * If you change it, copy it to the other plugins too.
 */
#pragma once

#include <juce_graphics/juce_graphics.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace pfs
{

/**
 * UI-thread spectrum visualiser with the house analyser look:
 *
 *  - gradient-filled spectrum body with a crisp top edge
 *  - fading "ghost" trails of recent frames, so movement reads at a glance
 *  - slow-falling peak-hold line
 *  - freeze (hold-to-capture) with labelled peaks (frequency + note name)
 *
 * Feed it log-spaced dB values (one per display point, display point i sits at
 * x = i / (n - 1) across the area) once per new FFT frame, call tick() once per
 * UI timer tick, and paint() it into any rectangle. No allocation after
 * prepare(); everything runs on the message thread.
 */
class SpectrumVisualiser
{
public:
    struct Style
    {
        juce::Colour accent        { 0xff7aff3a };  // tokens: accent lime
        juce::Colour peakColour    { 0xff8a8a8a };  // tokens: fg-dim
        juce::Colour labelColour   { 0xfff5f5f5 };  // tokens: fg
        float fillTopAlpha    = 0.30f;
        float fillBottomAlpha = 0.02f;
        float strokeAlpha     = 0.90f;
        float strokeWidth     = 1.25f;
        float trailAlpha      = 0.22f;   // alpha of the newest trail; older ones fade to 0
        float peakAlpha       = 0.45f;
        bool  fill            = true;
        bool  trails          = true;
        bool  peakHold        = true;
    };

    struct Peak
    {
        int   index = 0;
        float dB    = 0.0f;
    };

    static constexpr int kNumTrails = 6;

    void prepare (int numDisplayPoints, float minDB, float maxDB)
    {
        numPoints = juce::jmax (2, numDisplayPoints);
        dbMin = minDB;
        dbMax = maxDB;

        levels.assign ((size_t) numPoints, dbMin);
        peaks.assign ((size_t) numPoints, dbMin);
        for (auto& t : trails)
            t.assign ((size_t) numPoints, dbMin);

        trailHead = 0;
        trailCount = 0;
        trailTimer = 0.0f;
        hasData = false;
    }

    /** Extra smoothing applied here: 0 = none (data is pre-smoothed),
     *  up to 0.99 = very slow release. Attack is always fast. */
    void setSmoothing (float releaseCoeff) { smoothing = juce::jlimit (0.0f, 0.99f, releaseCoeff); }

    /** Push one new frame of log-spaced dB values (length must be numPoints). */
    void pushFrame (const float* dB, int n)
    {
        if (frozen || dB == nullptr)
            return;

        n = juce::jmin (n, numPoints);

        for (int i = 0; i < n; ++i)
        {
            const float target = juce::jlimit (dbMin, dbMax, dB[i]);
            float& cur = levels[(size_t) i];

            if (! hasData || smoothing <= 0.0f)
                cur = target;
            else if (target > cur)
                cur += (1.0f - smoothing * 0.5f) * (target - cur);
            else
                cur += (1.0f - smoothing) * (target - cur);
        }

        hasData = true;
    }

    /** Advance peak-hold decay and trail capture. Call once per UI tick. */
    void tick (float dtSeconds)
    {
        if (frozen || ! hasData)
            return;

        // Peak hold: jump up, fall at a steady rate
        const float fall = kPeakFallDbPerSec * dtSeconds;
        for (int i = 0; i < numPoints; ++i)
        {
            float& p = peaks[(size_t) i];
            p = juce::jmax (levels[(size_t) i], p - fall, dbMin);
        }

        // Trails: snapshot every kTrailInterval seconds
        trailTimer += dtSeconds;
        if (trailTimer >= kTrailInterval)
        {
            trailTimer = 0.0f;
            trailHead = (trailHead + 1) % kNumTrails;
            trails[(size_t) trailHead] = levels;
            trailCount = juce::jmin (trailCount + 1, kNumTrails);
        }
    }

    void setFrozen (bool shouldFreeze) { frozen = shouldFreeze; }
    bool isFrozen() const { return frozen; }

    /** Clears levels to silence (e.g. when the analyser is switched off). */
    void clear() { prepare (numPoints, dbMin, dbMax); }

    int getNumPoints() const { return numPoints; }
    bool hasAnyData() const { return hasData; }
    const std::vector<float>& getLevels() const { return levels; }
    const std::vector<float>& getPeakHold() const { return peaks; }

    /** Trail by age: 0 = newest. Returns nullptr if not captured yet. */
    const std::vector<float>* getTrail (int age) const
    {
        if (age < 0 || age >= trailCount)
            return nullptr;
        return &trails[(size_t) ((trailHead - age + kNumTrails) % kNumTrails)];
    }

    /** Alpha multiplier for a trail of the given age (newest = 1). */
    static float trailFade (int age)
    {
        const float t = 1.0f - (float) (age + 1) / (float) (kNumTrails + 1);
        return t * t;
    }

    /** Normalised Y (0 = top, 1 = bottom) for a dB value. */
    float dbToNormY (float dB) const
    {
        return 1.0f - (juce::jlimit (dbMin, dbMax, dB) - dbMin) / (dbMax - dbMin);
    }

    /** Strongest local maxima, at least minSpacing points apart and
     *  minProminenceDb above the floor. Sorted loudest first. */
    std::vector<Peak> findPeaks (int maxPeaks, float minAboveFloorDb = 30.0f, int minSpacing = 12) const
    {
        std::vector<Peak> found;
        const float floorDb = dbMin + minAboveFloorDb;

        for (int i = 1; i < numPoints - 1; ++i)
        {
            const float v = levels[(size_t) i];
            if (v < floorDb || v < levels[(size_t) (i - 1)] || v < levels[(size_t) (i + 1)])
                continue;
            found.push_back ({ i, v });
        }

        std::sort (found.begin(), found.end(), [] (const Peak& a, const Peak& b) { return a.dB > b.dB; });

        std::vector<Peak> result;
        for (const auto& p : found)
        {
            bool tooClose = false;
            for (const auto& r : result)
                if (std::abs (r.index - p.index) < minSpacing)
                    tooClose = true;

            if (! tooClose)
                result.push_back (p);

            if ((int) result.size() >= maxPeaks)
                break;
        }
        return result;
    }

    //==========================================================================
    // Software painting

    /** Paints trails, body and peak hold into `area`. */
    void paint (juce::Graphics& g, juce::Rectangle<float> area, const Style& style) const
    {
        if (! hasData || area.isEmpty())
            return;

        if (style.trails && ! frozen)
        {
            for (int age = trailCount - 1; age >= 0; --age)
                if (auto* t = getTrail (age))
                {
                    g.setColour (style.accent.withAlpha (style.trailAlpha * trailFade (age)));
                    g.strokePath (makeLine (*t, area), juce::PathStrokeType (1.0f));
                }
        }

        auto line = makeLine (levels, area);

        if (style.fill)
        {
            juce::Path fillPath (line);
            fillPath.lineTo (area.getRight(), area.getBottom());
            fillPath.lineTo (area.getX(), area.getBottom());
            fillPath.closeSubPath();

            juce::ColourGradient grad (style.accent.withAlpha (style.fillTopAlpha), 0.0f, area.getY(),
                                       style.accent.withAlpha (style.fillBottomAlpha), 0.0f, area.getBottom(),
                                       false);
            g.setGradientFill (grad);
            g.fillPath (fillPath);
        }

        g.setColour (style.accent.withAlpha (style.strokeAlpha));
        g.strokePath (line, juce::PathStrokeType (style.strokeWidth, juce::PathStrokeType::curved,
                                                  juce::PathStrokeType::rounded));

        if (style.peakHold)
        {
            g.setColour (style.peakColour.withAlpha (style.peakAlpha));
            g.strokePath (makeLine (peaks, area), juce::PathStrokeType (1.0f));
        }
    }

    /** Draws the "HOLD" badge and labelled peaks while frozen.
     *  freqForIndex maps a display point index to Hz. */
    template <typename FreqForIndex>
    void paintFrozenOverlay (juce::Graphics& g, juce::Rectangle<float> area, const Style& style,
                             FreqForIndex&& freqForIndex, int maxPeaks = 5) const
    {
        if (! frozen || ! hasData || area.isEmpty())
            return;

        // Badge
        auto badge = juce::Rectangle<float> (area.getX() + 8.0f, area.getY() + 8.0f, 46.0f, 16.0f);
        g.setColour (style.accent.withAlpha (0.18f));
        g.fillRoundedRectangle (badge, 3.0f);
        g.setColour (style.accent);
        g.drawRoundedRectangle (badge, 3.0f, 1.0f);
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.drawText ("HOLD", badge, juce::Justification::centred, false);

        // Peaks
        g.setFont (juce::FontOptions (10.0f));
        for (const auto& p : findPeaks (maxPeaks))
        {
            const float x = area.getX() + (float) p.index / (float) (numPoints - 1) * area.getWidth();
            const float y = area.getY() + dbToNormY (p.dB) * area.getHeight();

            g.setColour (style.accent);
            g.fillEllipse (x - 3.0f, y - 3.0f, 6.0f, 6.0f);
            g.setColour (style.accent.withAlpha (0.35f));
            g.drawVerticalLine ((int) x, y + 4.0f, area.getBottom());

            const auto text = formatFrequency (freqForIndex (p.index)) + "  " + noteName (freqForIndex (p.index))
                            + "  " + juce::String (p.dB, 1) + " dB";
            const float w = 118.0f;
            auto label = juce::Rectangle<float> (x - w * 0.5f, y - 22.0f, w, 15.0f)
                             .constrainedWithin (area.reduced (2.0f));
            g.setColour (juce::Colours::black.withAlpha (0.65f));
            g.fillRoundedRectangle (label, 3.0f);
            g.setColour (style.labelColour);
            g.drawText (text, label, juce::Justification::centred, false);
        }
    }

    //==========================================================================
    // Helpers

    /** Resamples linear FFT bins (dB) onto log-spaced display frequencies. */
    static void resampleBins (const float* binsDb, int numBins, float binWidthHz,
                              const std::vector<float>& displayFreqs, float floorDb,
                              std::vector<float>& out)
    {
        out.resize (displayFreqs.size());
        for (size_t i = 0; i < displayFreqs.size(); ++i)
        {
            const float binPos = displayFreqs[i] / binWidthHz;
            const int lo = (int) binPos;
            const float frac = binPos - (float) lo;

            if (lo < 0 || numBins < 2)
                out[i] = floorDb;
            else if (lo + 1 >= numBins)
                out[i] = binsDb[numBins - 1];
            else
                out[i] = binsDb[lo] * (1.0f - frac) + binsDb[lo + 1] * frac;
        }
    }

    static juce::String formatFrequency (float hz)
    {
        if (hz >= 1000.0f)
            return juce::String (hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + " kHz";
        return juce::String (juce::roundToInt (hz)) + " Hz";
    }

    static juce::String noteName (float hz)
    {
        if (hz <= 0.0f)
            return {};
        static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const int midi = juce::roundToInt (69.0f + 12.0f * std::log2 (hz / 440.0f));
        if (midi < 0)
            return {};
        return juce::String (names[midi % 12]) + juce::String (midi / 12 - 1);
    }

private:
    juce::Path makeLine (const std::vector<float>& data, juce::Rectangle<float> area) const
    {
        juce::Path p;
        p.preallocateSpace (numPoints * 3);
        for (int i = 0; i < numPoints; ++i)
        {
            const float x = area.getX() + (float) i / (float) (numPoints - 1) * area.getWidth();
            const float y = area.getY() + dbToNormY (data[(size_t) i]) * area.getHeight();
            if (i == 0)
                p.startNewSubPath (x, y);
            else
                p.lineTo (x, y);
        }
        return p;
    }

    static constexpr float kPeakFallDbPerSec = 9.0f;
    static constexpr float kTrailInterval = 0.05f;   // 20 snapshots/s -> trails span ~0.3 s

    int numPoints = 2;
    float dbMin = -100.0f, dbMax = 6.0f;
    float smoothing = 0.0f;
    bool frozen = false;
    bool hasData = false;

    std::vector<float> levels, peaks;
    std::array<std::vector<float>, kNumTrails> trails;
    int trailHead = 0, trailCount = 0;
    float trailTimer = 0.0f;
};

} // namespace pfs
