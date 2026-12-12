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

#include <pfs_core/pfs_core.h>
#include "../LookAndFeel/ColourPalette.h"
#include "HelpTextDatabase.h"

/** Contextual help overlay: the shared pfs::HelpOverlay with this plugin's help text and colours. */
class HelpOverlay : public pfs::HelpOverlay
{
public:
    HelpOverlay() : pfs::HelpOverlay (&HelpText::getHelpText, makeStyle()) {}

private:
    static Style makeStyle()
    {
        Style s;
        s.text       = ColourPalette::textBright;
        s.fillTop    = ColourPalette::controlBar.withAlpha (0.92f);
        s.fillBottom = ColourPalette::panelBottom.withAlpha (0.88f);
        s.bevelLight = ColourPalette::bevelLight;
        s.bevelDark  = ColourPalette::bevelDark;
        s.outline    = ColourPalette::gridLine.withAlpha (0.5f);
        s.dimBackground = juce::Colour (0x60000000);
        return s;
    }
};
