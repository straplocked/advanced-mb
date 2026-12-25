/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "EnvelopeFollower.h"
#include <cmath>
#include <algorithm>

void EnvelopeFollower::prepare(double sampleRate)
{
    currentSampleRate = sampleRate;
    updateCoefficients();
}

void EnvelopeFollower::reset()
{
    currentGR = 0.0f;
    sustainedGR = 0.0f;
}

void EnvelopeFollower::setAttackMs(float ms)
{
    attackMs = std::max(ms, 0.001f);
    updateCoefficients();
}

void EnvelopeFollower::setReleaseMs(float ms)
{
    releaseMs = std::max(ms, 0.01f);
    updateCoefficients();
}

void EnvelopeFollower::setBandFrequency(float freq)
{
    bandFrequency = std::max(freq, 20.0f);
    updateCoefficients();
}

void EnvelopeFollower::updateCoefficients()
{
    if (currentSampleRate <= 0.0)
        return;

    // Apply frequency scaling: lower frequencies get longer times
    float freqScale = std::sqrt(1000.0f / bandFrequency);

    float scaledAttackMs  = attackMs  * freqScale;
    float scaledReleaseMs = releaseMs * freqScale;

    // One-pole smoothing coefficient: coeff = exp(-1 / (timeInSeconds * sampleRate))
    float attackTimeSec  = std::max(scaledAttackMs  * 0.001f, 1.0e-6f);
    float releaseTimeSec = std::max(scaledReleaseMs * 0.001f, 1.0e-6f);

    attackCoeff  = std::exp(-1.0f / (static_cast<float>(currentSampleRate) * attackTimeSec));
    releaseCoeff = std::exp(-1.0f / (static_cast<float>(currentSampleRate) * releaseTimeSec));

    const auto coeffFor = [this] (float seconds) { return std::exp(-1.0f / (static_cast<float>(currentSampleRate) * seconds)); };
    fastAttackCoeff = coeffFor(attackTimeSec * 0.4f);
    fastReleaseCoeff = coeffFor(releaseTimeSec / 3.0f);
    slowReleaseCoeff = coeffFor(releaseTimeSec * 2.0f);
    sustainCoeff = coeffFor(0.2f);
}

float EnvelopeFollower::processSample(float targetGR)
{
    // One-pole attack/release smoothing of the signed gain change (dB).
    // "Attack" is the move that follows a rising input level: the gain goes
    // down for compressors (downward and upward) and up for expanders.
    const bool movingUp = targetGR > currentGR;
    const bool attacking = movingUp == attackIsUpward;
    float coeff = attacking ? attackCoeff : releaseCoeff;

    if (adaptive)
    {
        sustainedGR = sustainCoeff * sustainedGR + (1.0f - sustainCoeff) * currentGR;
        if (attacking)
        {
            const float distance = std::min(std::abs(targetGR - currentGR) / 12.0f, 1.0f);
            coeff = attackCoeff + distance * (fastAttackCoeff - attackCoeff);
        }
        else
        {
            const float now = std::max(std::abs(currentGR), 1.0e-3f);
            const float steady = std::min(std::abs(sustainedGR) / now, 1.0f);
            coeff = fastReleaseCoeff + steady * (slowReleaseCoeff - fastReleaseCoeff);
        }
    }

    currentGR = coeff * currentGR + (1.0f - coeff) * targetGR;
    return currentGR;
}
