#pragma once

#include <filesystem>
#include <string>

enum class LayoutMode : int {
    Expanded = 0,
    Compact = 1,
    Mini = 2,
};

const wchar_t* LayoutModeName(LayoutMode mode);
LayoutMode ParseLayoutMode(const std::string& value, LayoutMode fallback = LayoutMode::Expanded);

// What the widget shows when no media session provides a track.
enum class IdleBehavior : int {
    Placeholder = 0,  // full idle widget: placeholder artwork, hint text, controls
    Icon = 1,         // collapse to the compact idle pill (music tile + play)
    Hide = 2,         // hide the widget completely
};

const wchar_t* IdleBehaviorName(IdleBehavior behavior);
IdleBehavior ParseIdleBehavior(const std::string& value, IdleBehavior fallback);

struct Settings {
    // Appearance
    std::string theme = "auto";          // dark | light | auto (system theme)
    std::string accentColor = "#8B6CF6"; // #RRGGBB or "auto" (system accent)
    double panelOpacity = 0.94;          // 0.50 .. 1.00
    int expandedWidth = 380;             // DIP, 320 .. 440
    bool showWaveform = true;
    bool showProgress = true;            // thin playback progress line at the bottom

    // Behavior
    LayoutMode layout = LayoutMode::Expanded;  // preferred manual mode
    bool autoLayout = true;              // default: density follows free taskbar space
    bool rememberLayout = true;
    IdleBehavior idleBehavior = IdleBehavior::Placeholder;
    std::string session = "auto";        // "auto" or a GSMTC SourceAppUserModelId
    bool showWhenIdle = true;            // legacy mirror of idleBehavior != Hide
    bool animations = true;
    double animationSpeed = 1.0;         // 0.25 .. 3.00
    int offsetFromTray = 8;              // DIP
    int verticalMargin = 2;              // DIP, panel height = taskbar height - 2 * margin
    bool autoHideOnFullscreen = true;
    bool middleClickPlayPause = true;
    bool trayIcon = true;

    static Settings Defaults();
    static Settings Load(const std::filesystem::path& path, bool* existed = nullptr, std::string* error = nullptr);
    bool Save(const std::filesystem::path& path, std::string* error = nullptr) const;

    void Sanitize();
};
