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

D2D1_COLOR_F ResolveAccent(const Settings& settings, D2D1_COLOR_F systemAccent) {
    const D2D1_COLOR_F fallback = ColorRgba(0.545f, 0.424f, 0.965f, 1.0f);  // #8B6CF6
    if (settings.accentColor == "auto") {
        return WithAlpha(systemAccent, 1.0f);
    }
    D2D1_COLOR_F accent = fallback;
    if (!ParseHexColor(settings.accentColor, accent)) {
        return fallback;
    }
    return accent;
}

Palette ResolvePalette(const Settings& settings, bool systemLight, D2D1_COLOR_F systemAccent) {
    const bool light = settings.theme == "light" || (settings.theme == "auto" && systemLight);
    const D2D1_COLOR_F accent = ResolveAccent(settings, systemAccent);

    Palette p{};
    p.light = light;
    const float opacity = static_cast<float>(std::clamp(settings.panelOpacity, 0.5, 1.0));

    if (!light) {
        // Neutral dark material close to the Windows 11 dark taskbar: no own
        // acrylic/mica layer, just a translucent taskbar-toned pill.
        p.panelTop = WithAlpha(ColorRgba(0.176f, 0.176f, 0.184f), 0.86f * opacity);     // ~#2D2D2F
        p.panelBottom = WithAlpha(ColorRgba(0.118f, 0.118f, 0.125f), 0.90f * opacity);  // ~#1E1E20
        p.panelGlowLeft = WithAlpha(accent, 0.0f);
        p.panelTintRight = WithAlpha(accent, 0.0f);
        p.panelSheen = ColorRgba(1.0f, 1.0f, 1.0f, 0.035f);
        p.borderTop = ColorRgba(1.0f, 1.0f, 1.0f, 0.16f);
        p.borderMiddle = ColorRgba(1.0f, 1.0f, 1.0f, 0.055f);
        p.borderBottom = ColorRgba(1.0f, 1.0f, 1.0f, 0.04f);

        p.textPrimary = ColorRgba(1.0f, 1.0f, 1.0f, 1.0f);          // #FFFFFF
        p.textSecondary = ColorRgba(0.722f, 0.722f, 0.722f, 1.0f);  // #B8B8B8
        p.textMuted = ColorRgba(0.56f, 0.56f, 0.56f, 1.0f);
        p.icon = ColorRgba(1.0f, 1.0f, 1.0f, 0.98f);
        p.iconDisabled = WithAlpha(p.icon, 0.40f);
        p.divider = ColorRgba(1.0f, 1.0f, 1.0f, 0.13f);
        p.hover = ColorRgba(1.0f, 1.0f, 1.0f, 0.08f);    // White 8%
        p.pressed = ColorRgba(1.0f, 1.0f, 1.0f, 0.15f);  // White 12-16%

        p.accentDeep = accent;
        p.accentBright = Lighten(accent, 0.32f);

        p.placeholderTop = ColorRgba(0.235f, 0.235f, 0.245f, 1.0f);
        p.placeholderBottom = ColorRgba(0.145f, 0.145f, 0.153f, 1.0f);
        p.placeholderGlow = WithAlpha(Lighten(accent, 0.1f), 0.16f);
        p.placeholderGlyph = ColorRgba(1.0f, 1.0f, 1.0f, 0.90f);
    } else {
        // Neutral light material close to the Windows 11 light taskbar.
        p.panelTop = WithAlpha(ColorRgba(0.965f, 0.965f, 0.969f), 0.86f * opacity);     // ~#F6F6F7
        p.panelBottom = WithAlpha(ColorRgba(0.886f, 0.886f, 0.894f), 0.90f * opacity);  // ~#E2E2E4
        p.panelGlowLeft = WithAlpha(accent, 0.0f);
        p.panelTintRight = WithAlpha(accent, 0.0f);
        p.panelSheen = ColorRgba(1.0f, 1.0f, 1.0f, 0.22f);
        p.borderTop = ColorRgba(1.0f, 1.0f, 1.0f, 0.72f);
        p.borderMiddle = ColorRgba(0.0f, 0.0f, 0.0f, 0.075f);
        p.borderBottom = ColorRgba(0.0f, 0.0f, 0.0f, 0.065f);

        p.textPrimary = ColorRgba(0.125f, 0.125f, 0.125f, 1.0f);    // #202020
        p.textSecondary = ColorRgba(0.376f, 0.376f, 0.376f, 1.0f);  // #606060
        p.textMuted = ColorRgba(0.48f, 0.48f, 0.48f, 1.0f);
        p.icon = ColorRgba(0.125f, 0.125f, 0.125f, 0.98f);
        p.iconDisabled = WithAlpha(p.icon, 0.40f);
        p.divider = ColorRgba(0.0f, 0.0f, 0.0f, 0.10f);
        p.hover = ColorRgba(0.0f, 0.0f, 0.0f, 0.05f);    // Black 5%
        p.pressed = ColorRgba(0.0f, 0.0f, 0.0f, 0.095f); // Black 8-10%

        p.accentDeep = MixColor(accent, ColorRgba(0.12f, 0.10f, 0.42f, 1.0f), 0.18f);
        p.accentBright = Lighten(accent, 0.10f);

        p.placeholderTop = ColorRgba(0.898f, 0.902f, 0.914f, 1.0f);
        p.placeholderBottom = ColorRgba(0.780f, 0.788f, 0.808f, 1.0f);
        p.placeholderGlow = WithAlpha(accent, 0.12f);
        p.placeholderGlyph = ColorRgba(0.125f, 0.125f, 0.125f, 0.86f);
    }
    return p;
}
