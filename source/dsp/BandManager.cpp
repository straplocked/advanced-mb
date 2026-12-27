/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "BandManager.h"
#include "../parameters/ParameterIDs.h"
#include <algorithm>
#include <cmath>

namespace
{
    const float kMinWidthFactor = std::exp2 (Constants::kMinBandWidthOctaves);
    constexpr float kSnapOctaves = 0.06f;
}

//==============================================================================
void BandManager::init (juce::AudioProcessorValueTreeState& apvts)
{
    apvtsPtr = &apvts;
    for (int i = 0; i < Constants::kMaxBands; ++i)
    {
        const auto raw = [&] (const juce::String& suffix) { return apvts.getRawParameterValue (ParameterIDs::bandParam (i, suffix)); };
        slots[static_cast<size_t> (i)] = { raw (ParameterIDs::Band::used), raw (ParameterIDs::Band::loFreq), raw (ParameterIDs::Band::hiFreq),
                                           raw (ParameterIDs::Band::loSlope), raw (ParameterIDs::Band::hiSlope) };
    }
}

//==============================================================================
// Reading
//==============================================================================

BandManager::Layout BandManager::readLayout() const noexcept
{
    Layout found;
    if (apvtsPtr == nullptr)
        return found;

    for (int i = 0; i < Constants::kMaxBands; ++i)
    {
        const auto& p = slots[static_cast<size_t> (i)];
        if (p.used->load (std::memory_order_relaxed) < 0.5f)
            continue;

        Band band;
        band.slotIndex = i;
        band.leftFreqHz = p.lo->load (std::memory_order_relaxed);
        band.rightFreqHz = p.hi->load (std::memory_order_relaxed);
        band.leftSlope = static_cast<int> (p.loSlope->load (std::memory_order_relaxed));
        band.rightSlope = static_cast<int> (p.hiSlope->load (std::memory_order_relaxed));
        if (band.leftFreqHz > band.rightFreqHz)
            std::swap (band.leftFreqHz, band.rightFreqHz);

        // Insert in order of frequency
        int at = found.numBands++;
        for (; at > 0 && band.leftFreqHz < found.bands[static_cast<size_t> (at - 1)].leftFreqHz; --at)
            found.bands[static_cast<size_t> (at)] = found.bands[static_cast<size_t> (at - 1)];
        found.bands[static_cast<size_t> (at)] = band;
    }

    // Edges automated one by one may cross: the lower band keeps its place, the
    // next one gives way, and one that has no room left drops out.
    Layout result;
    float cursor = Constants::kMinFrequency;
    for (int i = 0; i < found.numBands; ++i)
    {
        auto band = found.bands[static_cast<size_t> (i)];
        band.leftFreqHz = std::max (band.leftFreqHz, cursor);
        band.rightFreqHz = std::min (std::max (band.rightFreqHz, band.leftFreqHz * 1.05f), Constants::kMaxFrequency);
        if (band.rightFreqHz < band.leftFreqHz * 1.049f)
            continue;
        cursor = band.rightFreqHz;
        result.bands[static_cast<size_t> (result.numBands++)] = band;
    }
    return result;
}

int BandManager::makeRegions (const Layout& layout, std::array<Region, Constants::kMaxRegions>& out,
                              std::array<int, Constants::kMaxRegionCrossovers>& slopes) noexcept
{
    slopes.fill (Constants::Slope24);
    int n = 0;
    float cursor = Constants::kMinFrequency;
    int slopeBefore = Constants::Slope24;       // of the band that ends at the cursor

    const auto add = [&] (Region region, int slopeOnTheLeft)
    {
        if (n > 0)
            slopes[static_cast<size_t> (n - 1)] = slopeOnTheLeft;
        out[static_cast<size_t> (n++)] = region;
    };

    for (int i = 0; i < layout.numBands; ++i)
    {
        const auto& band = layout.bands[static_cast<size_t> (i)];
        const bool gap = band.leftFreqHz > cursor + 0.1f;    // no zero-width gaps
        if (gap)
            add ({ cursor, band.leftFreqHz, -1 }, slopeBefore);
        add ({ band.leftFreqHz, band.rightFreqHz, band.slotIndex }, gap ? band.leftSlope : slopeBefore);
        cursor = band.rightFreqHz;
        slopeBefore = band.rightSlope;
    }

    if (cursor < Constants::kMaxFrequency - 0.1f)
        add ({ cursor, Constants::kMaxFrequency, -1 }, slopeBefore);
    return n;
}

const std::vector<Band>& BandManager::getActiveBands() const
{
    const auto layout = readLayout();
    activeBands.assign (layout.bands.begin(), layout.bands.begin() + layout.numBands);
    return activeBands;
}

const std::vector<Region>& BandManager::getRegions() const
{
    std::array<Region, Constants::kMaxRegions> list;
    std::array<int, Constants::kMaxRegionCrossovers> slopes {};
    const int n = makeRegions (readLayout(), list, slopes);
    regions.assign (list.begin(), list.begin() + n);
    return regions;
}

int BandManager::getPositionOfSlot (int slot) const
{
    const auto layout = readLayout();
    for (int i = 0; i < layout.numBands; ++i)
        if (layout.bands[static_cast<size_t> (i)].slotIndex == slot)
            return i;
    return -1;
}

int BandManager::getSlotForPosition (int position) const
{
    const auto layout = readLayout();
    return position >= 0 && position < layout.numBands ? layout.bands[static_cast<size_t> (position)].slotIndex : -1;
}

int BandManager::getNumRegionsAtomic() const
{
    std::array<Region, Constants::kMaxRegions> list;
    std::array<int, Constants::kMaxRegionCrossovers> slopes {};
    return makeRegions (readLayout(), list, slopes);
}

bool BandManager::readRegionSnapshot (int& numRegions,
                                      std::array<int, Constants::kMaxRegions>& slotMap,
                                      std::array<float, Constants::kMaxRegionCrossovers>& freqs,
                                      std::array<int, Constants::kMaxRegionCrossovers>& slopes) const noexcept
{
    const auto before = version.load (std::memory_order_acquire);
    if ((before & 1u) != 0u)
        return false;

    const auto layout = readLayout();
    std::atomic_thread_fence (std::memory_order_acquire);
    if (version.load (std::memory_order_relaxed) != before)
        return false;

    std::array<Region, Constants::kMaxRegions> list;
    numRegions = makeRegions (layout, list, slopes);
    for (int i = 0; i < Constants::kMaxRegions; ++i)
        slotMap[static_cast<size_t> (i)] = i < numRegions ? list[static_cast<size_t> (i)].slotIndex : -1;
    for (int i = 0; i < Constants::kMaxRegionCrossovers; ++i)
        freqs[static_cast<size_t> (i)] = i < numRegions - 1 ? list[static_cast<size_t> (i)].rightFreqHz : 1000.0f;
    return true;
}

//==============================================================================
// Editing
//==============================================================================

void BandManager::edit (const std::function<void()>& change)
{
    const auto guarded = [&]
    {
        const ScopedLayoutChange lock (*this);
        change();
    };
    if (asOneStep)
        asOneStep (guarded);
    else
        guarded();
}

void BandManager::set (int slot, const juce::String& suffix, float value)
{
    auto* param = apvtsPtr->getParameter (ParameterIDs::bandParam (slot, suffix));
    if (param == nullptr)
        return;

    const float normalised = param->convertTo0to1 (value);
    if (param->getValue() == normalised)
        return;

    if (writeParameter)
        writeParameter (*param, normalised);
    else
    {
        param->beginChangeGesture();
        param->setValueNotifyingHost (normalised);
        param->endChangeGesture();
    }
}

void BandManager::setEdges (int slot, float lo, float hi)
{
    set (slot, ParameterIDs::Band::loFreq, lo);
    set (slot, ParameterIDs::Band::hiFreq, hi);
}

void BandManager::writeBandCount()
{
    if (auto* param = apvtsPtr->getParameter (ParameterIDs::Global::numBands))
    {
        const float normalised = param->convertTo0to1 (static_cast<float> (getNumActiveBands()));
        if (writeParameter)
            writeParameter (*param, normalised);
        else
            param->setValueNotifyingHost (normalised);
    }
}

int BandManager::findFreeSlot() const
{
    for (int i = 0; i < Constants::kMaxBands; ++i)
        if (slots[static_cast<size_t> (i)].used->load() < 0.5f)
            return i;
    return -1;
}

int BandManager::addBandBetween (float lo, float hi)
{
    const int slot = findFreeSlot();
    if (slot < 0 || hi < lo * kMinWidthFactor * 0.999f)
        return -1;

    edit ([&]
    {
        resetSlotToDefaults (slot);
        setEdges (slot, lo, hi);
        set (slot, ParameterIDs::Band::loSlope, Constants::Slope24);
        set (slot, ParameterIDs::Band::hiSlope, Constants::Slope24);
        set (slot, ParameterIDs::Band::used, 1.0f);
        if (onBandAdded)
            onBandAdded (slot);
        writeBandCount();
    });
    return slot;
}

int BandManager::addBand (float freqHz)
{
    if (apvtsPtr == nullptr)
        return -1;

    const float halfWidth = std::exp2 (Constants::kDefaultBandWidthOctaves * 0.5f);
    float lo = std::max (freqHz / halfWidth, Constants::kMinFrequency);
    float hi = std::min (freqHz * halfWidth, Constants::kMaxFrequency);

    const auto bands = getActiveBands();
    for (const auto& band : bands)
    {
        if (freqHz >= band.leftFreqHz && freqHz <= band.rightFreqHz)
            return -1;
        if (band.rightFreqHz <= freqHz)
            lo = std::max (lo, band.rightFreqHz);
        else
            hi = std::min (hi, band.leftFreqHz);
    }
    return addBandBetween (lo, hi);
}

int BandManager::removeBand (int bandPosition)
{
    const int slot = apvtsPtr != nullptr ? getSlotForPosition (bandPosition) : -1;
    if (slot >= 0)
        edit ([&]
        {
            set (slot, ParameterIDs::Band::used, 0.0f);
            // A band that is gone must not keep the others silent
            set (slot, ParameterIDs::Band::solo, 0.0f);
            set (slot, ParameterIDs::Band::audition, 0.0f);
            writeBandCount();
        });
    return slot;
}

int BandManager::splitEdge (int leftBandPosition)
{
    const auto bands = getActiveBands();
    if (leftBandPosition < 0 || leftBandPosition + 1 >= static_cast<int> (bands.size()) || findFreeSlot() < 0)
        return -1;

    const auto& left = bands[static_cast<size_t> (leftBandPosition)];
    const auto& right = bands[static_cast<size_t> (leftBandPosition + 1)];
    if (! sharesEdge (left, right))
        return -1;

    // The new band takes a third of the narrower neighbour's width on each side
    const float width = std::log2 (std::min (left.rightFreqHz / left.leftFreqHz, right.rightFreqHz / right.leftFreqHz)) / 3.0f;
    if (2.0f * width < Constants::kMinBandWidthOctaves)
        return -1;
    const float lo = left.rightFreqHz * std::exp2 (-width), hi = left.rightFreqHz * std::exp2 (width);

    int slot = -1;
    edit ([&]
    {
        set (left.slotIndex, ParameterIDs::Band::hiFreq, lo);
        set (right.slotIndex, ParameterIDs::Band::loFreq, hi);
        slot = addBandBetween (lo, hi);
        set (slot, ParameterIDs::Band::loSlope, static_cast<float> (left.rightSlope));
        set (slot, ParameterIDs::Band::hiSlope, static_cast<float> (left.rightSlope));
    });
    return slot;
}

void BandManager::unsnapEdge (int leftBandPosition)
{
    const auto bands = getActiveBands();
    if (leftBandPosition < 0 || leftBandPosition + 1 >= static_cast<int> (bands.size()))
        return;

    const auto& left = bands[static_cast<size_t> (leftBandPosition)];
    const auto& right = bands[static_cast<size_t> (leftBandPosition + 1)];
    if (! sharesEdge (left, right))
        return;

    const auto room = [] (const Band& b) { return std::max (0.0f, std::log2 (b.rightFreqHz / b.leftFreqHz) - Constants::kMinBandWidthOctaves); };
    edit ([&]
    {
        set (left.slotIndex, ParameterIDs::Band::hiFreq, left.rightFreqHz * std::exp2 (-std::min (0.1f, room (left))));
        set (right.slotIndex, ParameterIDs::Band::loFreq, right.leftFreqHz * std::exp2 (std::min (0.1f, room (right))));
    });
}

void BandManager::setBandEdge (int bandPosition, bool isLeftEdge, float newFreqHz)
{
    const auto bands = getActiveBands();
    const int count = static_cast<int> (bands.size());
    if (bandPosition < 0 || bandPosition >= count)
        return;

    // The pair of bands around this edge; either may be missing
    const int rightPos = isLeftEdge ? bandPosition : bandPosition + 1;
    const int leftPos = rightPos - 1;
    const auto& band = bands[static_cast<size_t> (bandPosition)];
    const bool shared = leftPos >= 0 && rightPos < count
                        && sharesEdge (bands[static_cast<size_t> (leftPos)], bands[static_cast<size_t> (rightPos)]);

    float lowest = Constants::kMinFrequency, highest = Constants::kMaxFrequency;
    if (shared || ! isLeftEdge)
        lowest = bands[static_cast<size_t> (leftPos)].leftFreqHz * kMinWidthFactor;
    else if (leftPos >= 0)
        lowest = bands[static_cast<size_t> (leftPos)].rightFreqHz;
    if (shared || isLeftEdge)
        highest = bands[static_cast<size_t> (rightPos)].rightFreqHz / kMinWidthFactor;
    else if (rightPos < count)
        highest = bands[static_cast<size_t> (rightPos)].leftFreqHz;
    if (lowest > highest)
        return;
    const float freq = std::clamp (newFreqHz, lowest, highest);

    edit ([&]
    {
        if (shared)
        {
            set (bands[static_cast<size_t> (leftPos)].slotIndex, ParameterIDs::Band::hiFreq, freq);
            set (bands[static_cast<size_t> (rightPos)].slotIndex, ParameterIDs::Band::loFreq, freq);
            return;
        }
        set (band.slotIndex, isLeftEdge ? ParameterIDs::Band::loFreq : ParameterIDs::Band::hiFreq, freq);

        // Two bands that now meet share one slope as well
        if (leftPos >= 0 && rightPos < count && freq == (isLeftEdge ? lowest : highest))
        {
            const auto& other = bands[static_cast<size_t> (isLeftEdge ? leftPos : rightPos)];
            set (band.slotIndex, isLeftEdge ? ParameterIDs::Band::loSlope : ParameterIDs::Band::hiSlope,
                 static_cast<float> (isLeftEdge ? other.rightSlope : other.leftSlope));
        }
    });
}

void BandManager::setEdgeSlope (int bandPosition, bool isLeftEdge, int slopeIndex)
{
    const auto bands = getActiveBands();
    const int count = static_cast<int> (bands.size());
    if (bandPosition < 0 || bandPosition >= count)
        return;

    const auto slope = static_cast<float> (std::clamp (slopeIndex, 0, Constants::NumSlopes - 1));
    const int other = isLeftEdge ? bandPosition - 1 : bandPosition + 1;
    const auto& band = bands[static_cast<size_t> (bandPosition)];
    edit ([&]
    {
        set (band.slotIndex, isLeftEdge ? ParameterIDs::Band::loSlope : ParameterIDs::Band::hiSlope, slope);
        if (other >= 0 && other < count)
        {
            const auto& neighbour = bands[static_cast<size_t> (other)];
            if (isLeftEdge ? sharesEdge (neighbour, band) : sharesEdge (band, neighbour))
                set (neighbour.slotIndex, isLeftEdge ? ParameterIDs::Band::hiSlope : ParameterIDs::Band::loSlope, slope);
        }
    });
}

void BandManager::setAdjacentBands (int n, const float* crossoverFreqs, int slopeIndex)
{
    if (apvtsPtr == nullptr)
        return;

    n = std::clamp (n, 0, Constants::kMaxBands);
    edit ([&]
    {
        float left = Constants::kMinFrequency;
        for (int i = 0; i < Constants::kMaxBands; ++i)
        {
            set (i, ParameterIDs::Band::used, i < n ? 1.0f : 0.0f);
            if (i >= n)
                continue;
            const float right = i == n - 1 ? Constants::kMaxFrequency : std::clamp (crossoverFreqs[i], left, Constants::kMaxFrequency);
            setEdges (i, left, right);
            set (i, ParameterIDs::Band::loSlope, static_cast<float> (slopeIndex));
            set (i, ParameterIDs::Band::hiSlope, static_cast<float> (slopeIndex));
            left = right;
        }
        writeBandCount();
    });
}

//==============================================================================
void BandManager::moveBands (const std::vector<Band>& start, int slotMask, float octaves, bool snap)
{
    // In octaves above 20 Hz
    struct Span { double lo, hi; bool moved; };
    const double top = std::log2 (static_cast<double> (Constants::kMaxFrequency) / Constants::kMinFrequency);
    const double minWidth = Constants::kMinBandWidthOctaves;
    const auto toOctaves = [] (float hz) { return std::log2 (static_cast<double> (hz) / Constants::kMinFrequency); };

    std::vector<Span> spans;
    std::vector<bool> joined;       // [i]: band i shares its lower edge with band i-1
    for (size_t i = 0; i < start.size(); ++i)
    {
        spans.push_back ({ toOctaves (start[i].leftFreqHz), toOctaves (start[i].rightFreqHz), (slotMask >> start[i].slotIndex & 1) != 0 });
        joined.push_back (i > 0 && sharesEdge (start[i - 1], start[i]));
    }
    const size_t n = spans.size();
    if (std::none_of (spans.begin(), spans.end(), [] (const Span& s) { return s.moved; }))
        return;

    // The layout after a move by d, or false if there is no room for it
    const auto place = [&] (double d, std::vector<Span>& out)
    {
        out = spans;
        for (auto& s : out)
            if (s.moved)
            {
                s.lo += d;
                s.hi += d;
                if (s.lo < -1.0e-9 || s.hi > top + 1.0e-9)
                    return false;
            }

        // Neighbours that share an edge follow with it, down to the minimum
        // width; the others are pushed aside. First upwards, then downwards.
        for (size_t i = 1; i < n; ++i)
            if (! out[i].moved)
            {
                const double overlap = out[i - 1].hi - out[i].lo;
                if (joined[i])
                {
                    out[i].lo = out[i - 1].hi;
                    out[i].hi = std::max (out[i].hi, out[i].lo + minWidth);
                }
                else if (overlap > 0.0)
                {
                    out[i].lo += overlap;
                    out[i].hi += overlap;
                }
            }
        for (size_t i = n - 1; i-- > 0;)
            if (! out[i].moved)
            {
                const double overlap = out[i].hi - out[i + 1].lo;
                if (joined[i + 1])
                {
                    out[i].hi = out[i + 1].lo;
                    out[i].lo = std::min (out[i].lo, out[i].hi - minWidth);
                }
                else if (overlap > 0.0)
                {
                    out[i].lo -= overlap;
                    out[i].hi -= overlap;
                }
            }

        for (size_t i = 0; i < n; ++i)
            if (out[i].lo < -1.0e-9 || out[i].hi > top + 1.0e-9 || out[i].hi - out[i].lo < minWidth * 0.2
                || (i > 0 && out[i].lo < out[i - 1].hi - 1.0e-9))
                return false;
        return true;
    };

    std::vector<Span> result, attempt;
    double distance = octaves;
    if (! place (distance, result))
    {
        double possible = 0.0, impossible = distance;
        for (int i = 0; i < 20; ++i)
        {
            const double middle = 0.5 * (possible + impossible);
            (place (middle, attempt) ? possible : impossible) = middle;
        }
        distance = possible;
        if (! place (distance, result))
            return;
    }

    if (snap && octaves != 0.0f)
    {
        // The closest edge that is not joined yet decides
        double best = kSnapOctaves;
        const auto consider = [&] (double gap) { if (std::abs (gap) < std::abs (best) && std::abs (gap) > 1.0e-9) best = gap; };
        for (size_t i = 0; i < n; ++i)
        {
            if (! result[i].moved)
                continue;
            if (i == 0)
                consider (-result[i].lo);
            else if (! result[i - 1].moved && ! joined[i])
                consider (result[i - 1].hi - result[i].lo);
            if (i + 1 == n)
                consider (top - result[i].hi);
            else if (! result[i + 1].moved && ! joined[i + 1])
                consider (result[i + 1].lo - result[i].hi);
        }
        if (best != kSnapOctaves && place (distance + best, attempt))
            result = attempt;
    }

    const auto toHz = [top] (double oct)
    {
        return oct < 1.0e-6 ? Constants::kMinFrequency : oct > top - 1.0e-6 ? Constants::kMaxFrequency
                            : static_cast<float> (Constants::kMinFrequency * std::exp2 (oct));
    };
    edit ([&]
    {
        for (size_t i = 0; i < n; ++i)
        {
            setEdges (start[i].slotIndex, toHz (result[i].lo), toHz (result[i].hi));
            if (i > 0 && ! joined[i] && std::abs (result[i].lo - result[i - 1].hi) < 1.0e-6)
                set (start[i].slotIndex, ParameterIDs::Band::loSlope, static_cast<float> (start[i - 1].rightSlope));
            else
                set (start[i].slotIndex, ParameterIDs::Band::loSlope, static_cast<float> (start[i].leftSlope));
        }
    });
}

//==============================================================================
void BandManager::writeToState (juce::ValueTree& state) const
{
    const auto existing = state.getChildWithName ("BandSlotMapping");
    if (existing.isValid())
        state.removeChild (existing, nullptr);

    juce::ValueTree mapping ("BandSlotMapping");
    const auto layout = readLayout();
    for (int i = 0; i < layout.numBands; ++i)
    {
        const auto& band = layout.bands[static_cast<size_t> (i)];
        juce::ValueTree entry ("Band");
        entry.setProperty ("position",  i,                nullptr);
        entry.setProperty ("slot",      band.slotIndex,   nullptr);
        entry.setProperty ("leftFreq",  band.leftFreqHz,  nullptr);
        entry.setProperty ("rightFreq", band.rightFreqHz, nullptr);
        mapping.appendChild (entry, nullptr);
    }
    state.appendChild (mapping, nullptr);
}

//==============================================================================
void BandManager::resetSlotToDefaults (int slotIndex)
{
    // New bands start (nearly) transparent but ready to work: threshold at
    // 0 dBFS, a real ratio and a downward range. Dragging the threshold line
    // down into the band's level is then all it takes to hear compression.
    using namespace ParameterIDs::Band;
    const std::pair<juce::String, float> values[] = {
        { enabled, 1.0f },     { mode, 0.0f },       { threshold, 0.0f },
        { range, Constants::kDefaultRange },         { ratio, Constants::kDefaultRatio },
        { attack, Constants::kDefaultAttackMs },     { release, Constants::kDefaultReleaseMs },
        { adaptive, 1.0f },    { outputGain, 0.0f }, { msBalance, 0.0f },
        { knee, Constants::kDefaultKnee },           { lookahead, 0.0f },
        { stereoLink, Constants::kDefaultStereoLink }, { stereoMode, 0.0f }, { msFocus, 0.0f },
        { scMode, 0.0f },      { scExternal, 0.0f }, { scFreqLo, Constants::kDefaultSCFreqLo }, { scFreqHi, Constants::kDefaultSCFreqHi },
        { audition, 0.0f },    { solo, 0.0f },       { mute, 0.0f },         { autoGain, 0.0f }
    };
    for (const auto& [suffix, value] : values)
        set (slotIndex, suffix, value);
}
