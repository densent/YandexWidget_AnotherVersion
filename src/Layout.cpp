#include "Layout.h"

#include <algorithm>

namespace ui {
namespace {

float Lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

float Clamp01(float value) {
    return std::clamp(value, 0.0f, 1.0f);
}

float Smooth(float t) {
    t = Clamp01(t);
    return t * t * (3.0f - 2.0f * t);
}

D2D1_RECT_F CenteredRect(float cx, float cy, float width, float height) {
    return D2D1::RectF(cx - width * 0.5f, cy - height * 0.5f, cx + width * 0.5f, cy + height * 0.5f);
}

}  // namespace

ModeWeights WeightsFromMix(float mix) {
    ModeWeights w{};
    mix = std::clamp(mix, 0.0f, 2.0f);
    if (mix <= 1.0f) {
        const float t = Smooth(mix);
        w.expanded = 1.0f - t;
        w.compact = t;
        w.mini = 0.0f;
    } else {
        const float t = Smooth(mix - 1.0f);
        w.expanded = 0.0f;
        w.compact = 1.0f - t;
        w.mini = t;
    }
    return w;
}

float WidthFromWeights(const ModeWeights& weights, float expandedWidthDip) {
    return weights.expanded * expandedWidthDip + weights.compact * kCompactWidth + weights.mini * kMiniWidth;
}

float MixFromWeights(const ModeWeights& weights) {
    if (weights.mini > 0.0f) {
        return 1.0f;
    }
    return weights.compact;
}

Layout ComputeLayout(float widthDip, float heightDip, const ModeWeights& weights, float expandedWidthDip, bool showWaveform) {
    (void)expandedWidthDip;
    Layout l{};
    const float width = widthDip;
    const float height = heightDip;
    const float pad = Lerp(10.0f, 8.0f, weights.mini);
    const float cy = height * 0.5f;
    l.panel = D2D1::RectF(0.0f, 0.0f, width, height);
    l.centerY = cy;

    l.coverSize = kCoverSize - 4.0f * weights.mini;
    l.cover = D2D1::RectF(pad, cy - l.coverSize * 0.5f, pad + l.coverSize, cy + l.coverSize * 0.5f);

    // Transport controls are anchored to the right edge, so collapsing the
    // widget only consumes the free space to their left. Every button has a
    // 32x32 (play 34x34) interactive area with a 2 DIP gap between neighbours.
    // Order from left to right: previous, play/pause, next, chevron.
    l.chevronCenterX = width - pad - kButtonHitSize * 0.5f;
    l.playCenterX = l.chevronCenterX - kButtonHitSize * 0.5f - 2.0f - 17.0f;
    l.nextCenterX = l.playCenterX - 17.0f - 2.0f - kButtonHitSize * 0.5f;
    l.prevCenterX = l.nextCenterX - kButtonHitSize - 2.0f;

    l.chevronButton = CenteredRect(l.chevronCenterX, cy, kButtonHitSize, kButtonHitSize);
    l.playButton = CenteredRect(l.playCenterX, cy, 34.0f, 34.0f);
    l.nextButton = CenteredRect(l.nextCenterX, cy, kButtonHitSize, kButtonHitSize);
    l.prevButton = CenteredRect(l.prevCenterX, cy, kButtonHitSize, kButtonHitSize);

    // Extra block between the text and the transport: [text] | waveform | [prev].
    const float separatorBeforeControls = l.prevButton.left - 8.0f;
    float bound = separatorBeforeControls;
    float waveLeft = 0.0f;
    float waveRight = 0.0f;

    if (showWaveform) {
        waveRight = bound - 8.0f;
        waveLeft = waveRight - kWaveWidth;
        bound = waveLeft - 8.0f;
        l.separatorX[l.separatorCount] = bound;
        l.separatorAlpha[l.separatorCount] = 1.0f;  // scaled by extrasAlpha at draw time
        ++l.separatorCount;
    }

    l.waveRect = D2D1::RectF(waveLeft, cy - 12.0f, waveRight, cy + 12.0f);

    const float textRightExpanded = bound - 8.0f;
    const float textRightCompact = l.prevButton.left - 10.0f;
    const float textRight = Lerp(textRightCompact, textRightExpanded, weights.expanded);
    const float textLeft = l.cover.right + Lerp(10.0f, 8.0f, weights.mini);

    l.textFull = D2D1::RectF(textLeft, 0.0f, std::max(textLeft, width - pad), height);
    l.textClip = D2D1::RectF(textLeft, 0.0f, std::max(textLeft, textRight), height);
    l.extrasClip = D2D1::RectF(textRight + 5.0f, 0.0f, separatorBeforeControls, height);

    l.prevNextAlpha = Clamp01(1.0f - weights.mini);
    l.textAlpha = Clamp01(1.0f - weights.mini);
    l.extrasAlpha = weights.expanded;
    l.waveAlpha = showWaveform ? weights.expanded : 0.0f;

    // Separator immediately left of the transport controls. It does not move
    // into the mini layout, where prev/next are hidden.
    l.separatorX[l.separatorCount] = separatorBeforeControls;
    l.separatorAlpha[l.separatorCount] = -1.0f;  // sentinel: use prevNextAlpha
    ++l.separatorCount;

    return l;
}

}  // namespace ui
