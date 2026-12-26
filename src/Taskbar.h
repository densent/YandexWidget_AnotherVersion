#pragma once

#include <windows.h>

#include <memory>
#include <string>

struct TaskbarInfo {
    bool valid = false;
    bool horizontal = true;
    bool autoHide = false;
    bool quiet = false;  // fullscreen / presentation / busy desktop
    HWND shell = nullptr;
    RECT rect{};
    int trayLeft = 0;
    int lastAppRight = 0;
    UINT dpi = 96;
    float scale = 1.0f;
    bool occupancyFromUia = false;
};

// Queries the taskbar geometry every few seconds on a background thread using
// UI Automation: the rightmost application button and the leftmost tray icon.
class OccupancyMonitor {
public:
    OccupancyMonitor();
    ~OccupancyMonitor();

    OccupancyMonitor(const OccupancyMonitor&) = delete;
    OccupancyMonitor& operator=(const OccupancyMonitor&) = delete;

    void Start();
    void Stop();

    bool Get(HWND shell, const RECT& taskbar, int& lastAppRight, int& trayLeft) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Fast UI-thread query: finds Shell_TrayWnd, reads its geometry/DPI and merges
// the latest occupancy snapshot. Safe to call from timers.
bool QueryTaskbar(OccupancyMonitor* occupancy, TaskbarInfo& info);
bool IsSystemLightTheme();

namespace launcher {

bool IsYandexMusicRunning();
void OpenOrActivateYandexMusic();

}  // namespace launcher

namespace autostart {

bool IsEnabled();
void SetEnabled(bool enabled);

}  // namespace autostart
