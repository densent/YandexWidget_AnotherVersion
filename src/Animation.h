#pragma once

#include <array>

namespace anim {

constexpr float kPi = 3.14159265358979323846f;

float Clamp01(float value);
float Lerp(float a, float b, float t);
float EaseInOutCubic(float t);
float EaseOutCubic(float t);
float SmoothStep(float t);
float Damp(float current, float target, float lambda, float dt);

// A tiny time-based tween. The UI owns all storyboards and drives them from the
// render timer, so no external animation runtime is required.
struct Tween {
    float from = 0.0f;
    float to = 0.0f;
    float value = 0.0f;
    float elapsed = 0.0f;
    float duration = 0.0f;

    void Snap(float v);
    void To(float target, float seconds);
    bool Update(float dt);
    bool Active() const;
};

struct ButtonAnimation {
    float hover = 0.0f;
    float press = 0.0f;

    bool Update(float dt, bool hovered, bool pressed, bool enabled, bool animate);
};

// Lightweight synthesised waveform. It does not touch audio samples: it shapes
// a deterministic set of bars into a lively equalizer while music is playing.
class Waveform {
public:
    static constexpr int kBarCount = 26;

    void Reset();
    bool Update(float dt, bool hasTrack, bool isPlaying, bool animate, float speed);

    std::array<float, kBarCount> heights{};
    float energy = 0.18f;
    float phase = 0.73f;
};

}  // namespace anim
