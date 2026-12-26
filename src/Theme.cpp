#include "Theme.h"

#include <algorithm>
#include <cmath>

namespace {

int HexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

float ColorChannel(int value) {
    return static_cast<float>(value) / 255.0f;
}

}  // namespace

bool ParseHexColor(std::string_view text, D2D1_COLOR_F& out) {
    if (text.size() != 7 || text.front() != '#') {
        return false;
    }
    int rgb[3]{};
    for (int i = 0; i < 3; ++i) {
        const int hi = HexValue(text[1 + i * 2]);
        const int lo = HexValue(text[2 + i * 2]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        rgb[i] = hi * 16 + lo;
    }
    out = ColorRgba(ColorChannel(rgb[0]), ColorChannel(rgb[1]), ColorChannel(rgb[2]), 1.0f);
    return true;
}

D2D1_COLOR_F ColorRgba(float r, float g, float b, float a) {
    return D2D1::ColorF(r, g, b, a);
}

D2D1_COLOR_F WithAlpha(D2D1_COLOR_F color, float alpha) {
    color.a = std::clamp(alpha, 0.0f, 1.0f);
    return color;
}

D2D1_COLOR_F MixColor(D2D1_COLOR_F a, D2D1_COLOR_F b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return ColorRgba(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t);
}

D2D1_COLOR_F Lighten(D2D1_COLOR_F color, float amount) {
    return MixColor(color, ColorRgba(1.0f, 1.0f, 1.0f, color.a), amount);
}

D2D1_COLOR_F Darken(D2D1_COLOR_F color, float amount) {
    return MixColor(color, ColorRgba(0.0f, 0.0f, 0.0f, color.a), amount);
}

Palette ResolvePalette(const Settings& settings, bool systemLight) {
    const bool light = settings.theme == "light" || (settings.theme == "auto" && systemLight);
    D2D1_COLOR_F accent = ColorRgba(0.545f, 0.424f, 0.965f, 1.0f);
    D2D1_COLOR_F brand = ColorRgba(1.0f, 0.859f, 0.302f, 1.0f);
    if (!ParseHexColor(settings.accentColor, accent)) {
        accent = ColorRgba(0.545f, 0.424f, 0.965f, 1.0f);
    }
    if (!ParseHexColor(settings.brandColor, brand)) {
        brand = ColorRgba(1.0f, 0.859f, 0.302f, 1.0f);
    }

    Palette p{};
    p.light = light;
    const float opacity = static_cast<float>(std::clamp(settings.panelOpacity, 0.5, 1.0));

    if (!light) {
        p.panelTop = WithAlpha(ColorRgba(0.208f, 0.294f, 0.541f), 0.95f * opacity);       // #354A8A
        p.panelBottom = WithAlpha(ColorRgba(0.071f, 0.122f, 0.263f), 0.97f * opacity);    // #121F43
        p.panelGlowLeft = ColorRgba(0.37f, 0.57f, 1.0f, 0.18f);
        p.panelTintRight = ColorRgba(0.03f, 0.07f, 0.20f, 0.28f);
        p.panelSheen = ColorRgba(1.0f, 1.0f, 1.0f, 0.075f);
        p.borderTop = ColorRgba(0.74f, 0.82f, 1.0f, 0.52f);
        p.borderMiddle = ColorRgba(0.64f, 0.74f, 1.0f, 0.18f);
        p.borderBottom = ColorRgba(0.55f, 0.66f, 0.96f, 0.24f);

        p.textPrimary = ColorRgba(0.969f, 0.980f, 1.0f, 1.0f);    // #F7FAFF
        p.textSecondary = ColorRgba(0.725f, 0.776f, 0.882f, 1.0f);  // #B9C6E1
        p.textMuted = ColorRgba(0.55f, 0.61f, 0.76f, 1.0f);
        p.icon = ColorRgba(0.965f, 0.975f, 1.0f, 1.0f);
        p.iconDisabled = WithAlpha(p.icon, 0.30f);
        p.divider = ColorRgba(0.82f, 0.88f, 1.0f, 0.17f);
        p.hover = ColorRgba(1.0f, 1.0f, 1.0f, 0.115f);
        p.pressed = ColorRgba(1.0f, 1.0f, 1.0f, 0.19f);

        p.accentDeep = WithAlpha(accent, 1.0f);
        p.accentBright = Lighten(accent, 0.50f);

        p.placeholderTop = ColorRgba(0.22f, 0.31f, 0.60f, 1.0f);
        p.placeholderBottom = ColorRgba(0.10f, 0.15f, 0.33f, 1.0f);
        p.placeholderGlow = WithAlpha(Lighten(accent, 0.15f), 0.42f);
        p.placeholderGlyph = MixColor(brand, ColorRgba(1.0f, 1.0f, 1.0f, 1.0f), 0.12f);
    } else {
        p.panelTop = WithAlpha(ColorRgba(0.980f, 0.988f, 1.0f), 0.95f * opacity);
        p.panelBottom = WithAlpha(ColorRgba(0.875f, 0.910f, 0.985f), 0.97f * opacity);
        p.panelGlowLeft = ColorRgba(0.48f, 0.38f, 0.96f, 0.13f);
        p.panelTintRight = ColorRgba(0.35f, 0.47f, 0.78f, 0.14f);
        p.panelSheen = ColorRgba(1.0f, 1.0f, 1.0f, 0.52f);
        p.borderTop = ColorRgba(1.0f, 1.0f, 1.0f, 0.88f);
        p.borderMiddle = ColorRgba(0.42f, 0.53f, 0.76f, 0.36f);
        p.borderBottom = ColorRgba(0.42f, 0.53f, 0.76f, 0.30f);

        p.textPrimary = ColorRgba(0.075f, 0.106f, 0.204f, 1.0f);    // #131B34
        p.textSecondary = ColorRgba(0.325f, 0.380f, 0.494f, 1.0f);  // #53617E
        p.textMuted = ColorRgba(0.45f, 0.50f, 0.62f, 1.0f);
        p.icon = ColorRgba(0.086f, 0.129f, 0.247f, 1.0f);
        p.iconDisabled = WithAlpha(p.icon, 0.28f);
        p.divider = ColorRgba(0.10f, 0.17f, 0.34f, 0.16f);
        p.hover = ColorRgba(0.06f, 0.11f, 0.24f, 0.085f);
        p.pressed = ColorRgba(0.06f, 0.11f, 0.24f, 0.15f);

        p.accentDeep = MixColor(accent, ColorRgba(0.18f, 0.12f, 0.62f, 1.0f), 0.22f);
        p.accentBright = Lighten(accent, 0.28f);

        p.placeholderTop = ColorRgba(0.78f, 0.84f, 0.98f, 1.0f);
        p.placeholderBottom = ColorRgba(0.60f, 0.69f, 0.91f, 1.0f);
        p.placeholderGlow = WithAlpha(accent, 0.25f);
        p.placeholderGlyph = MixColor(brand, ColorRgba(0.45f, 0.31f, 0.0f, 1.0f), 0.40f);
    }
    return p;
}
