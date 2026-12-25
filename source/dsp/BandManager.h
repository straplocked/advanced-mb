/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "Band.h"
#include "../utils/Constants.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <functional>
#include <vector>

/**
 * The bands: which of the 6 parameter slots (band0..band5) are in use, and
 * where their edges are.
 *
 * All of it lives in parameters (used, lo_freq, hi_freq, lo_slope, hi_slope),
 * so hosts can automate the edges and undo, presets and sessions cover them.
 * This class turns those values into an ordered, non-overlapping layout, for
 * the message thread (getActiveBands) and for the audio thread
 * (readRegionSnapshot), and edits them.
 *
 * Region model: N bands give up to 2N+1 regions (bands plus the gaps around
 * them). An edit that takes several parameters is guarded by a sequence
 * number, so the audio thread never works with half of it.
 */
class BandManager
{
public:
    BandManager() = default;

    void init (juce::AudioProcessorValueTreeState& apvts);

    /** How edits reach the parameters. The processor routes them through its
        undo history; without one they are plain gestures. */
    std::function<void (juce::RangedAudioParameter&, float normalised)> writeParameter;
    /** Runs an edit as one undo step (optional). */
    std::function<void (const std::function<void()>&)> asOneStep;
    /** Settings for a new band, e.g. the user's default one (optional). */
    std::function<void (int slot)> onBandAdded;

    /** While one of these exists, the audio thread keeps the layout it has. */
    class ScopedLayoutChange
    {
    public:
        explicit ScopedLayoutChange (BandManager& m) : manager (m)
        {
            if (manager.openEdits.fetch_add (1, std::memory_order_acq_rel) == 0)
                manager.version.fetch_add (1, std::memory_order_acq_rel);
            std::atomic_thread_fence (std::memory_order_release);
        }
        ~ScopedLayoutChange()
        {
            if (manager.openEdits.load (std::memory_order_acquire) == 1)
                manager.version.fetch_add (1, std::memory_order_release);
            manager.openEdits.fetch_sub (1, std::memory_order_acq_rel);
        }

    private:
        BandManager& manager;
        JUCE_DECLARE_NON_COPYABLE (ScopedLayoutChange)
    };

    //==========================================================================
    // Edits (message thread)

    /** Adds a band about 2 octaves wide around a frequency, or as wide as the
        gap there allows. Returns its slot, or -1 if all are in use or the
        frequency is inside a band. */
    int addBand (float freqHz);

    /** Removes the band at a position in the list ordered by frequency.
        Returns its slot, or -1. */
    int removeBand (int bandPosition);

    /** Moves one edge. If the next band shares it, both move. */
    void setBandEdge (int bandPosition, bool isLeftEdge, float newFreqHz);

    /** Slope index of one edge, for both bands if they share it. */
    void setEdgeSlope (int bandPosition, bool isLeftEdge, int slopeIndex);

    /** Replaces the layout by n adjacent bands (slots 0..n-1, low to high) with
        the given n-1 crossovers. */
    void setAdjacentBands (int n, const float* crossoverFreqs, int slopeIndex = Constants::Slope24);

    /** Moves the bands in slotMask by `octaves` from where they are in `start`
        (the layout when the drag began). Bands that share an edge with them
        follow with that edge; others are pushed aside. Stops at the ends of the
        spectrum. A band that gets close to another one or to an end snaps to it,
        unless snap is off. */
    void moveBands (const std::vector<Band>& start, int slotMask, float octaves, bool snap = true);

    /** Puts a new band between two that share an edge. Returns its slot or -1. */
    int splitEdge (int leftBandPosition);

    /** Leaves a small gap between two bands that share an edge. */
    void unsnapEdge (int leftBandPosition);

    static bool sharesEdge (const Band& left, const Band& right)
    {
        return std::abs (left.rightFreqHz - right.leftFreqHz) < kSharedHz;
    }

    //==========================================================================
    // Message thread

    /** The bands ordered by frequency, as the parameters are now. */
    const std::vector<Band>& getActiveBands() const;
    const std::vector<Region>& getRegions() const;
    int getNumRegions() const { return static_cast<int> (getRegions().size()); }
    int getPositionOfSlot (int slot) const;

    //==========================================================================
    // Any thread

    int getNumActiveBands() const { return readLayout().numBands; }
    int getSlotForPosition (int position) const;
    int getNumRegionsAtomic() const;

    /** The regions for the engine. False while an edit is under way: keep the
        previous ones then. */
    bool readRegionSnapshot (int& numRegions,
                             std::array<int, Constants::kMaxRegions>& slotMap,
                             std::array<float, Constants::kMaxRegionCrossovers>& freqs,
                             std::array<int, Constants::kMaxRegionCrossovers>& slopes) const noexcept;

    /** Writes the layout the way versions before 4 stored it, for them to read. */
    void writeToState (juce::ValueTree& state) const;

private:
    static constexpr float kSharedHz = 0.5f;

    struct Layout
    {
        int numBands = 0;
        std::array<Band, Constants::kMaxBands> bands {};
    };

    /** Bands in order and without overlaps, whatever the parameters say (they
        may be automated one by one). */
    Layout readLayout() const noexcept;
    static int makeRegions (const Layout& layout, std::array<Region, Constants::kMaxRegions>& regions,
                            std::array<int, Constants::kMaxRegionCrossovers>& slopes) noexcept;

    /** An edit: one undo step, invisible to the audio thread until it is done. */
    void edit (const std::function<void()>& change);
    void set (int slot, const juce::String& suffix, float value);
    void setEdges (int slot, float lo, float hi);
    void writeBandCount();
    void resetSlotToDefaults (int slotIndex);
    int findFreeSlot() const;
    int addBandBetween (float lo, float hi);

    struct SlotParameters
    {
        std::atomic<float>* used = nullptr;
        std::atomic<float>* lo = nullptr;
        std::atomic<float>* hi = nullptr;
        std::atomic<float>* loSlope = nullptr;
        std::atomic<float>* hiSlope = nullptr;
    };
    std::array<SlotParameters, Constants::kMaxBands> slots;
    juce::AudioProcessorValueTreeState* apvtsPtr = nullptr;

    mutable std::vector<Band> activeBands;      // refreshed by the getters
    mutable std::vector<Region> regions;

    std::atomic<unsigned int> version { 0 };    // odd while an edit is under way
    std::atomic<int> openEdits { 0 };
};
