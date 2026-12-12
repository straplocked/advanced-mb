/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include "../utils/CompressorMath.h"
#include <algorithm>
#include <cmath>

/**
 * Static gain curve for one band.
 *
 * Range follows the Pro-MB convention: its sign picks the direction and its
 * magnitude caps the amount of gain change.
 *
 *   Compress, range < 0 : downward compression (cut above threshold)
 *   Compress, range > 0 : upward compression   (boost below threshold)
 *   Expand,   range < 0 : downward expansion   (cut below threshold, gate)
 *   Expand,   range > 0 : upward expansion     (boost above threshold)
 *
 * The returned value is the signed gain change in dB.
 */
class GainComputer
{
public:
    GainComputer() = default;

    void setParameters ( float newThreshold, float newRatio, float newKnee, float newRange )
    {
        threshold = newThreshold;
        ratio = std::max ( newRatio, 1.0f );
        knee = std::max ( newKnee, 0.0f );
        range = newRange;
    }

    void setExpandMode ( bool enabled ) { expandMode = enabled; }
    bool isExpandMode() const { return expandMode; }

    /** True when a rising input level makes the gain go up (expansion). */
    bool gainRisesWithLevel() const { return expandMode; }

    /** Signed gain change in dB for a detector level in dBFS. */
    float computeGainChange ( float inputDB ) const
    {
        const float maxChange = std::abs ( range );

        if ( maxChange < 1.0e-3f || ratio <= 1.0f )
            return 0.0f;

        const bool upward = range > 0.0f;

        if ( ! expandMode )
        {
            if ( upward )
                return CompressorMath::computeUpwardGain ( inputDB, threshold, ratio, knee, maxChange );

            return CompressorMath::computeGainReduction ( inputDB, threshold, ratio, knee, maxChange );
        }

        if ( upward )
            return std::min ( expansionAmount ( inputDB - threshold ), maxChange );

        return -std::min ( expansionAmount ( threshold - inputDB ), maxChange );
    }

    /** Kept for callers that still use the old name. */
    float computeGainReduction ( float inputDB ) const { return computeGainChange ( inputDB ); }

    /**
     * Make-up gain for downward compression. Compensates half of the
     * reduction a full-scale signal would get, so lowering the threshold is
     * still clearly audible (full compensation would cancel it out).
     */
    float computeAutoMakeupGain() const
    {
        if ( expandMode || range >= 0.0f )
            return 0.0f;

        return -0.5f * computeGainChange ( 0.0f );
    }

    float getThreshold() const { return threshold; }

private:
    /** Expansion amount (positive dB) for a level `over` dB past the threshold. */
    float expansionAmount ( float over ) const
    {
        const float halfKnee = knee * 0.5f;

        if ( over <= -halfKnee )
            return 0.0f;

        if ( over >= halfKnee || knee <= 0.0f )
            return over * ( ratio - 1.0f );

        const float x = over + halfKnee;
        return ( ratio - 1.0f ) * x * x / ( 2.0f * knee );
    }

    float threshold = -20.0f;
    float ratio = 4.0f;
    float knee = 6.0f;
    float range = -30.0f;
    bool expandMode = false;
};
