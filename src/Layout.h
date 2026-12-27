#pragma once

#include <d2d1.h>

namespace ui {

constexpr float kCompactWidth = 300.0f;
constexpr float kMiniWidth = 112.0f;
// Seven narrow bars with a small gap (TZ 10.2): 7 * ~3 px + 6 * ~3.5 px.
constexpr float kWaveWidth = 44.0f;
constexpr float kCoverSize = 36.0f;
constexpr float kCornerRadius = 10.0f;
constexpr float kButtonHitSize = 32.0f;  // minimum interactive area of transport buttons

struct ModeWeights {
    float expanded = 1.0f;
    float compact = 0.0f;
    float mini = 0.0f;
};

// mix: 0 = expanded, 1 = compact, 2 = mini. Both segments are eased.
ModeWeights WeightsFromMix(float mix);
float WidthFromWeights(const ModeWeights& weights, float expandedWidthDip);
float MixFromWeights(const ModeWeights& weights);

struct Layout {
    D2D1_RECT_F panel{};
    D2D1_RECT_F cover{};
    D2D1_RECT_F textClip{};
    D2D1_RECT_F textFull{};
    D2D1_RECT_F prevButton{};
    D2D1_RECT_F playButton{};
    D2D1_RECT_F nextButton{};
    D2D1_RECT_F chevronButton{};
    D2D1_RECT_F waveRect{};
    D2D1_RECT_F extrasClip{};
    D2D1_RECT_F progressRect{};

    float separatorX[3]{};
    float separatorAlpha[3]{};
    int separatorCount = 0;

    float coverSize = kCoverSize;
    float textAlpha = 1.0f;
    float prevNextAlpha = 1.0f;
    float extrasAlpha = 1.0f;
    float waveAlpha = 0.0f;
    float progressAlpha = 0.0f;

    float prevCenterX = 0.0f;
    float playCenterX = 0.0f;
    float nextCenterX = 0.0f;
    float chevronCenterX = 0.0f;
    float centerY = 0.0f;
};

// Left-to-right (TZ section 4.1): artwork, title/artist, previous, play/pause,
// next, separator, visualizer; the collapse chevron trails at the right edge.
Layout ComputeLayout(float widthDip, float heightDip, const ModeWeights& weights, float expandedWidthDip, bool showWaveform);

}  // namespace ui
