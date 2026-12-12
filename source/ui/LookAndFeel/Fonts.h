/*
 * Advanced MB - Open-source multiband compressor plugin
 * Copyright (C) 2024-2026 Advanced MB contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <juce_graphics/juce_graphics.h>
#include "BinaryData.h"

/**
 * @brief Centralized font management for embedded typefaces.
 *
 * Readability rules (shared by all Advanced plugins):
 *  - Body text is Space Grotesk *Medium* (a static instance). The old bundled
 *    file was the variable font, whose default instance is Light 300, so every
 *    label rendered in Light.
 *  - Bold is the real Bold instance, not a synthetic emboldening.
 *  - Numeric readouts use JetBrains Mono Medium so values keep a fixed width.
 *  - All sizes pass through scaled(): +12 % over the original layout sizes,
 *    never below kMinHeight, so small labels stay legible on Retina.
 */
class Fonts
{
public:
    static constexpr float kScale     = 1.12f;
    static constexpr float kMinHeight = 10.5f;

    static float scaled (float height) noexcept
    {
        return juce::jmax (kMinHeight, height * kScale);
    }

    static juce::Typeface::Ptr getSpaceGroteskTypeface()
    {
        static auto typeface = juce::Typeface::createSystemTypefaceFor (
            BinaryData::SpaceGroteskMedium_ttf,
            BinaryData::SpaceGroteskMedium_ttfSize);
        return typeface;
    }

    static juce::Typeface::Ptr getSpaceGroteskBoldTypeface()
    {
        static auto typeface = juce::Typeface::createSystemTypefaceFor (
            BinaryData::SpaceGroteskBold_ttf,
            BinaryData::SpaceGroteskBold_ttfSize);
        return typeface;
    }

    static juce::Typeface::Ptr getMonoTypeface()
    {
        static auto typeface = juce::Typeface::createSystemTypefaceFor (
            BinaryData::JetBrainsMonoMedium_ttf,
            BinaryData::JetBrainsMonoMedium_ttfSize);
        return typeface;
    }

    static juce::Typeface::Ptr getAudiowideTypeface()
    {
        static auto typeface = juce::Typeface::createSystemTypefaceFor (
            BinaryData::AudiowideRegular_ttf,
            BinaryData::AudiowideRegular_ttfSize);
        return typeface;
    }

    /** Body font (Space Grotesk Medium) at the given layout size. */
    static juce::Font getBody (float height)
    {
        return juce::Font (juce::FontOptions (getSpaceGroteskTypeface()).withHeight (scaled (height)));
    }

    /** Bold body font (Space Grotesk Bold, a real bold instance). */
    static juce::Font getBold (float height)
    {
        return juce::Font (juce::FontOptions (getSpaceGroteskBoldTypeface()).withHeight (scaled (height)));
    }

    /** Fixed-width font for numeric values (JetBrains Mono Medium). */
    static juce::Font getMono (float height)
    {
        // Mono glyphs are wider; 0.92 keeps values inside the same boxes.
        return juce::Font (juce::FontOptions (getMonoTypeface()).withHeight (scaled (height) * 0.92f));
    }

    /** Title/branding font (Audiowide) at the given size. */
    static juce::Font getTitle (float height)
    {
        return juce::Font (juce::FontOptions (getAudiowideTypeface()).withHeight (height));
    }
};
