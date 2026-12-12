/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "LinkwitzRileyFilter.h"
#include <algorithm>
#include <cmath>

namespace
{
    constexpr double kPi = 3.14159265358979323846;
}

LinkwitzRileyFilter::LinkwitzRileyFilter()
{
    configureTopology();
    updateCoefficients();
}

void LinkwitzRileyFilter::prepare (double sampleRate)
{
    currentSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;
    updateCoefficients();
    reset();
}

void LinkwitzRileyFilter::primeDC (double x) noexcept
{
    reset();
    // DC steady state of a TPT section with input x: lp == x, bp == 0, so the
    // low-pass integrator holds x and the band-pass integrator holds 0. Every
    // LP section sees x; only the first HP section does (its output is 0).
    for (int r = 0; r < repeats; ++r)
        for (int i = 0; i < numProto; ++i)
        {
            if (proto[(size_t) i].firstOrder)
                lpS1[(size_t) r][(size_t) i] = x;
            else
                lpS2[(size_t) r][(size_t) i] = x;
        }

    if (numProto > 0)
    {
        if (proto[0].firstOrder)
            hpS1[0][0] = x;
        else
            hpS2[0][0] = x;
    }
    needsPrime = false;
}

void LinkwitzRileyFilter::reset()
{
    needsPrime = false;
    for (auto* a : { &lpS1, &lpS2, &hpS1, &hpS2 })
        for (auto& r : *a)
            r.fill (0.0);
}

void LinkwitzRileyFilter::setFrequency (float freq)
{
    if (frequency != freq)
    {
        frequency = freq;
        updateCoefficients();
    }
}

void LinkwitzRileyFilter::setSlope (int newSlopeIndex)
{
    if (newSlopeIndex < 0 || newSlopeIndex > 5)
        newSlopeIndex = 3;

    if (slopeIndex != newSlopeIndex)
    {
        slopeIndex = newSlopeIndex;
        configureTopology();
        updateCoefficients();
        // Topology changed: old integrator states belong to different sections.
        reset();
    }
}

void LinkwitzRileyFilter::configureTopology()
{
    auto setProto = [this] (std::initializer_list<std::pair<bool, double>> secs)
    {
        numProto = 0;
        for (auto& s : secs)
        {
            proto[(size_t) numProto].firstOrder = s.first;
            proto[(size_t) numProto].q = s.second;
            ++numProto;
        }
    };

    switch (slopeIndex)
    {
        case 0: // 6 dB/oct: complementary first-order pair, lp + hp == x
            setProto ({ { true, 0.5 } });
            repeats = 1; hpSign = 1.0;
            numAp = 0;
            break;

        case 1: // LR2 = BW1^2, lp - hp is a first-order allpass
            setProto ({ { true, 0.5 } });
            repeats = 2; hpSign = -1.0;
            numAp = 1; apSections[0] = 0;
            break;

        case 2: // BW3 (odd order, not LR): lp + hp == AP2(Q=1)
            setProto ({ { true, 0.5 }, { false, 1.0 } });
            repeats = 1; hpSign = 1.0;
            numAp = 1; apSections[0] = 1;
            break;

        case 4: // LR6 = BW3^2, lp - hp == AP1 * AP2(Q=1)
            setProto ({ { true, 0.5 }, { false, 1.0 } });
            repeats = 2; hpSign = -1.0;
            numAp = 2; apSections[0] = 0; apSections[1] = 1;
            break;

        case 5: // LR8 = BW4^2, lp + hp == AP2(Q1) * AP2(Q2)
            setProto ({ { false, 0.5411961001461970 }, { false, 1.3065629648763766 } });
            repeats = 2; hpSign = 1.0;
            numAp = 2; apSections[0] = 0; apSections[1] = 1;
            break;

        case 3:
        default: // LR4 = BW2^2, lp + hp == AP2(Q=0.7071)
            setProto ({ { false, 0.7071067811865476 } });
            repeats = 2; hpSign = 1.0;
            numAp = 1; apSections[0] = 0;
            break;
    }
}

void LinkwitzRileyFilter::computeSection (Section& s, double g) noexcept
{
    s.g = g;
    if (s.firstOrder)
    {
        s.G = g / (1.0 + g);
        s.k = s.a1 = s.a2 = s.a3 = 0.0;
    }
    else
    {
        s.k = 1.0 / s.q;
        s.a1 = 1.0 / (1.0 + g * (g + s.k));
        s.a2 = g * s.a1;
        s.a3 = g * s.a2;
        s.G = 0.0;
    }
}

void LinkwitzRileyFilter::updateCoefficients()
{
    const double f = std::clamp ((double) frequency, 5.0, currentSampleRate * 0.49);
    const double g = std::tan (kPi * f / currentSampleRate);

    for (int i = 0; i < numProto; ++i)
        computeSection (proto[(size_t) i], g);
}

void LinkwitzRileyFilter::processSample (float input, float& lpOut, float& hpOut) noexcept
{
    if (needsPrime)
        primeDC ((double) input);

    double lp = (double) input;
    double hp = (double) input;

    for (int r = 0; r < repeats; ++r)
    {
        auto& l1 = lpS1[(size_t) r];
        auto& l2 = lpS2[(size_t) r];
        auto& h1 = hpS1[(size_t) r];
        auto& h2 = hpS2[(size_t) r];

        for (int i = 0; i < numProto; ++i)
        {
            const auto& s = proto[(size_t) i];

            if (s.firstOrder)
            {
                // low-pass branch
                {
                    double v = (lp - l1[(size_t) i]) * s.G;
                    double y = v + l1[(size_t) i];
                    l1[(size_t) i] = y + v;
                    lp = y;
                }
                // high-pass branch
                {
                    double v = (hp - h1[(size_t) i]) * s.G;
                    double y = v + h1[(size_t) i];
                    h1[(size_t) i] = y + v;
                    hp = hp - y;
                }
            }
            else
            {
                {
                    double& ic1 = l1[(size_t) i];
                    double& ic2 = l2[(size_t) i];
                    double v3 = lp - ic2;
                    double v1 = s.a1 * ic1 + s.a2 * v3;
                    double v2 = ic2 + s.a2 * ic1 + s.a3 * v3;
                    ic1 = 2.0 * v1 - ic1;
                    ic2 = 2.0 * v2 - ic2;
                    lp = v2;
                }
                {
                    double& ic1 = h1[(size_t) i];
                    double& ic2 = h2[(size_t) i];
                    double x = hp;
                    double v3 = x - ic2;
                    double v1 = s.a1 * ic1 + s.a2 * v3;
                    double v2 = ic2 + s.a2 * ic1 + s.a3 * v3;
                    ic1 = 2.0 * v1 - ic1;
                    ic2 = 2.0 * v2 - ic2;
                    hp = x - s.k * v1 - v2;
                }
            }
        }
    }

    lpOut = (float) lp;
    hpOut = (float) (hp * hpSign);
}

void LinkwitzRileyFilter::process (const float* input, float* lpOutput, float* hpOutput, int numSamples) noexcept
{
    for (int i = 0; i < numSamples; ++i)
        processSample (input[i], lpOutput[i], hpOutput[i]);
}

float LinkwitzRileyFilter::processAllpass (float input, AllpassState& st) const noexcept
{
    double x = (double) input;

    if (st.needsPrime)
    {
        // DC steady state: every allpass section passes x unchanged.
        st.reset();
        for (int n = 0; n < numAp; ++n)
        {
            const auto idx = (size_t) apSections[(size_t) n];
            if (proto[idx].firstOrder)
                st.s1[idx] = x;
            else
                st.s2[idx] = x;
        }
    }

    for (int n = 0; n < numAp; ++n)
    {
        const auto idx = (size_t) apSections[(size_t) n];
        const auto& s = proto[idx];

        if (s.firstOrder)
        {
            double v = (x - st.s1[idx]) * s.G;
            double y = v + st.s1[idx];
            st.s1[idx] = y + v;
            x = 2.0 * y - x; // lp - hp
        }
        else
        {
            double& ic1 = st.s1[idx];
            double& ic2 = st.s2[idx];
            double v3 = x - ic2;
            double v1 = s.a1 * ic1 + s.a2 * v3;
            double v2 = ic2 + s.a2 * ic1 + s.a3 * v3;
            ic1 = 2.0 * v1 - ic1;
            ic2 = 2.0 * v2 - ic2;
            x = x - 2.0 * s.k * v1;
        }
    }

    return (float) x;
}
