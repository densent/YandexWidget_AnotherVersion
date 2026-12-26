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

struct Settings {
    // Appearance
    std::string theme = "dark";          // dark | light | auto
    std::string accentColor = "#8B6CF6";
    std::string brandColor = "#FFDB4D";
    double panelOpacity = 0.94;          // 0.50 .. 1.00
    int expandedWidth = 660;             // DIP, 580 .. 900
    bool showWaveform = true;

    // Behavior
    LayoutMode layout = LayoutMode::Expanded;
    bool rememberLayout = true;
    bool animations = true;
    double animationSpeed = 1.0;         // 0.25 .. 3.00
    int offsetFromTray = 8;              // DIP
    int verticalMargin = 2;              // DIP, panel height = taskbar height - 2 * margin
    bool autoHideOnFullscreen = true;
    bool showWhenIdle = true;
    bool trayIcon = true;

    static Settings Defaults();
    static Settings Load(const std::filesystem::path& path, bool* existed = nullptr, std::string* error = nullptr);
    bool Save(const std::filesystem::path& path, std::string* error = nullptr) const;

    void Sanitize();
};
