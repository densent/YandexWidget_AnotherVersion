#pragma once

#include <d2d1.h>

#include <string>
#include <string_view>

#include "Settings.h"

struct Palette {
    bool light = false;

    D2D1_COLOR_F panelTop{};
    D2D1_COLOR_F panelBottom{};
    D2D1_COLOR_F panelGlowLeft{};
    D2D1_COLOR_F panelTintRight{};
    D2D1_COLOR_F panelSheen{};
    D2D1_COLOR_F borderTop{};
    D2D1_COLOR_F borderMiddle{};
    D2D1_COLOR_F borderBottom{};

    D2D1_COLOR_F textPrimary{};
    D2D1_COLOR_F textSecondary{};
    D2D1_COLOR_F textMuted{};
    D2D1_COLOR_F icon{};
    D2D1_COLOR_F iconDisabled{};
    D2D1_COLOR_F divider{};
    D2D1_COLOR_F hover{};
    D2D1_COLOR_F pressed{};

    D2D1_COLOR_F accentDeep{};
    D2D1_COLOR_F accentBright{};

    D2D1_COLOR_F placeholderTop{};
    D2D1_COLOR_F placeholderBottom{};
    D2D1_COLOR_F placeholderGlow{};
    D2D1_COLOR_F placeholderGlyph{};
};

bool ParseHexColor(std::string_view text, D2D1_COLOR_F& out);
D2D1_COLOR_F ColorRgba(float r, float g, float b, float a = 1.0f);
D2D1_COLOR_F WithAlpha(D2D1_COLOR_F color, float alpha);
D2D1_COLOR_F MixColor(D2D1_COLOR_F a, D2D1_COLOR_F b, float t);
D2D1_COLOR_F Lighten(D2D1_COLOR_F color, float amount);
D2D1_COLOR_F Darken(D2D1_COLOR_F color, float amount);

// Resolves settings.accentColor ("#RRGGBB" or "auto" -> system accent).
D2D1_COLOR_F ResolveAccent(const Settings& settings, D2D1_COLOR_F systemAccent);
Palette ResolvePalette(const Settings& settings, bool systemLight, D2D1_COLOR_F systemAccent);
