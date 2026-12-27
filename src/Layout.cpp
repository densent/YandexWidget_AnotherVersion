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

    // Controls, from left to right (TZ 4.1): previous, play/pause, next.
    // The trailing chevron sits at the right edge. Expanded adds a separator +
    // visualizer between "next" and the chevron; when collapsing to Compact
    // and Mini the chevron, play/pause and (fading) previous/next slide right.
    // Every transport button keeps a >=32x32 DIP interactive area (play
    // 34x34) with a 2 DIP gap between neighbours.
    const float halfHit = kButtonHitSize * 0.5f;
    const float halfPlay = 17.0f;
    constexpr float kGap = 2.0f;
    l.chevronCenterX = width - pad - halfHit;
    l.chevronButton = CenteredRect(l.chevronCenterX, cy, kButtonHitSize, kButtonHitSize);

    // Compact geometry: play/pause and next sit directly left of the chevron.
    const float nextCompactCenter = l.chevronButton.left - kGap - halfHit;
    const float playCompactCenter = nextCompactCenter - halfHit - kGap - halfPlay;
    const float playMiniCenter = l.chevronButton.left - kGap - halfPlay;

    // Expanded geometry: chevron, visualizer (104 DIP), separator, next, play, prev.
    float nextExpandedCenter = nextCompactCenter;
    float playExpandedCenter = playCompactCenter;
    if (showWaveform) {
        const float waveRight = l.chevronButton.left - 8.0f;
        const float waveLeft = waveRight - kWaveWidth;
        l.waveRect = D2D1::RectF(waveLeft, cy - 12.0f, waveRight, cy + 12.0f);
        l.extrasClip = D2D1::RectF(waveLeft - 1.0f, 0.0f, waveRight + 1.0f, height);
        const float waveSeparatorX = waveLeft - 8.0f;
        l.separatorX[l.separatorCount] = waveSeparatorX;
        l.separatorAlpha[l.separatorCount] = -2.0f;  // sentinel: use extrasAlpha
        ++l.separatorCount;
        nextExpandedCenter = waveSeparatorX - 8.0f - halfHit;
        playExpandedCenter = nextExpandedCenter - halfHit - kGap - halfPlay;
    } else {
        l.waveRect = D2D1::RectF(0.0f, cy - 12.0f, 0.0f, cy + 12.0f);
        l.extrasClip = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    }

    l.nextCenterX = weights.expanded * nextExpandedCenter + weights.compact * nextCompactCenter + weights.mini * nextCompactCenter;
    l.playCenterX = weights.expanded * playExpandedCenter + weights.compact * playCompactCenter + weights.mini * playMiniCenter;
    l.prevCenterX = l.playCenterX - halfPlay - kGap - halfHit;

    l.playButton = CenteredRect(l.playCenterX, cy, 34.0f, 34.0f);
    l.nextButton = CenteredRect(l.nextCenterX, cy, kButtonHitSize, kButtonHitSize);
    l.prevButton = CenteredRect(l.prevCenterX, cy, kButtonHitSize, kButtonHitSize);

    // Soft divider between the text block and the transport controls. It fades
    // out together with previous/next when the widget reaches Mini.
    l.separatorX[l.separatorCount] = l.prevButton.left - 8.0f;
    l.separatorAlpha[l.separatorCount] = -1.0f;  // sentinel: use prevNextAlpha
    ++l.separatorCount;

    const float textLeft = l.cover.right + Lerp(10.0f, 8.0f, weights.mini);
    const float textRight = l.prevButton.left - 10.0f;
    l.textFull = D2D1::RectF(textLeft, 0.0f, std::max(textLeft, width - pad), height);
    l.textClip = D2D1::RectF(textLeft, 0.0f, std::max(textLeft, textRight), height);

    l.prevNextAlpha = Clamp01(1.0f - weights.mini);
    l.textAlpha = Clamp01(1.0f - weights.mini);
    l.extrasAlpha = showWaveform ? weights.expanded : 0.0f;
    l.waveAlpha = showWaveform ? weights.expanded : 0.0f;

    // Thin progress line along the bottom edge (Full / Standard only).
    l.progressRect = D2D1::RectF(14.0f, height - 3.4f, std::max(14.0f, width - 14.0f), height - 1.4f);
    l.progressAlpha = Clamp01(1.0f - weights.mini);

    return l;
}

}  // namespace ui
