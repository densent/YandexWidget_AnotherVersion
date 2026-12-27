#include "Animation.h"

#include <algorithm>
#include <cmath>

namespace anim {
namespace {

// Low, medium, high, short, high, medium, short -- the resting silhouette of
// the seven-bar visualizer.
constexpr std::array<float, Waveform::kBarCount> kBaseShape = {
    0.30f, 0.55f, 0.85f, 0.40f, 0.90f, 0.62f, 0.34f,
};

}  // namespace

float Clamp01(float value) {
    return std::clamp(value, 0.0f, 1.0f);
}

float Lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

float EaseInOutCubic(float t) {
    t = Clamp01(t);
    if (t < 0.5f) {
        return 4.0f * t * t * t;
    }
    const float f = -2.0f * t + 2.0f;
    return 1.0f - (f * f * f) * 0.5f;
}

float EaseOutCubic(float t) {
    t = Clamp01(t);
    const float f = 1.0f - t;
    return 1.0f - f * f * f;
}

float SmoothStep(float t) {
    t = Clamp01(t);
    return t * t * (3.0f - 2.0f * t);
}

float Damp(float current, float target, float lambda, float dt) {
    if (dt <= 0.0f) {
        return current;
    }
    return current + (target - current) * (1.0f - std::exp(-lambda * dt));
}

void Tween::Snap(float v) {
    from = to = value = v;
    elapsed = duration = 0.0f;
}

void Tween::To(float target, float seconds) {
    if (seconds <= 0.0f || std::fabs(target - value) < 0.0001f) {
        Snap(target);
        return;
    }
    from = value;
    to = target;
    elapsed = 0.0f;
    duration = seconds;
}

bool Tween::Update(float dt) {
    if (duration <= 0.0f) {
        value = to;
        return false;
    }
    elapsed += dt;
    const float t = std::clamp(elapsed / duration, 0.0f, 1.0f);
    value = from + (to - from) * EaseInOutCubic(t);
    if (t >= 1.0f) {
        value = to;
        duration = 0.0f;
        elapsed = 0.0f;
        return false;
    }
    return true;
}

bool Tween::Active() const {
    return duration > 0.0f && elapsed < duration;
}

bool ButtonAnimation::Update(float dt, bool hovered, bool pressed, bool enabled, bool animate) {
    const float targetHover = (enabled && hovered) ? 1.0f : 0.0f;
    const float targetPress = (enabled && pressed) ? 1.0f : 0.0f;
    if (!animate) {
        hover = targetHover;
        press = targetPress;
        return false;
    }
    bool active = false;
    auto approach = [&](float& value, float target, float lambda) {
        const float next = Damp(value, target, lambda, dt);
        if (std::fabs(target - next) < 0.002f) {
            value = target;
        } else {
            value = next;
            active = true;
        }
    };
    approach(hover, targetHover, 22.0f);
    approach(press, targetPress, 30.0f);
    return active;
}

void Waveform::Reset() {
    energy = 0.18f;
    phase = 0.73f;
    for (int i = 0; i < kBarCount; ++i) {
        heights[static_cast<size_t>(i)] = kPausedHeight;
    }
}

bool Waveform::Update(float dt, bool hasTrack, bool isPlaying, bool running, bool animate, float speed) {
    // While playing the bars are lively (energy 1); paused/idle settle to a low,
    // static row (energy ~0).
    const float targetEnergy = (hasTrack && isPlaying) ? 1.0f : 0.0f;
    bool active = false;

    if (!animate) {
        energy = targetEnergy;
        phase = 0.73f;
    } else {
        const bool settling = std::fabs(energy - targetEnergy) > 0.003f;
        if (settling) {
            energy = Damp(energy, targetEnergy, 5.8f, dt);
            if (std::fabs(energy - targetEnergy) <= 0.003f) {
                energy = targetEnergy;
            } else {
                active = true;
            }
        }
        if (hasTrack && isPlaying && running) {
            phase += dt * speed * 2.45f;
            active = true;
        } else if (settling) {
            phase += dt * speed * 0.9f;
        }
    }

    if (!isPlaying) {
        // Paused or idle: a static row of equal short bars (TZ 10.3). The bars
        // stay identical so the render timer can stop until playback resumes.
        const float paused = kPausedHeight * (0.72f + 0.28f * std::clamp(energy, 0.0f, 1.0f));
        for (int i = 0; i < kBarCount; ++i) {
            heights[static_cast<size_t>(i)] = paused;
        }
        return active;
    }

    const float visibility = 0.26f + 0.74f * energy;
    const float modulation = 0.80f + 0.11f * std::clamp(energy, 0.0f, 1.0f);
    for (int i = 0; i < kBarCount; ++i) {
        const float fi = static_cast<float>(i);
        const float a = std::sin(phase * 2.15f + fi * 0.91f);
        const float b = std::sin(phase * 4.35f - fi * 0.57f + 0.8f);
        const float c = std::sin(phase * 6.80f + fi * 1.63f + 2.1f);
        const float wobble = 0.80f + modulation * 0.56f * a + 0.15f * b + 0.06f * c;
        const float shape = std::clamp(kBaseShape[static_cast<size_t>(i)] * wobble, 0.05f, 1.0f);
        heights[static_cast<size_t>(i)] = std::clamp(shape * visibility, 0.05f, 1.0f);
    }
    return active;
}

}  // namespace anim
