#pragma once

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "Animation.h"
#include "Layout.h"
#include "MediaService.h"
#include "Renderer.h"
#include "Settings.h"
#include "Taskbar.h"
#include "Theme.h"

class App {
public:
    App();
    ~App();

    int Run(HINSTANCE instance, int showCommand);

private:
    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK NotifyWndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static void CALLBACK WinEventProc(HWINEVENTHOOK hook, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD thread,
                                      DWORD time);

    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT NotifyWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    bool ParseCommandLine();
    bool Init();
    void Shutdown();

    // The visible widget window is built by CreateWidgetWindow and attached as a
    // child of Shell_TrayWnd (falling back to a top-most popup). The process also
    // owns a hidden notify window (see RecreateWidget) so the
    // widget can be rebuilt when Explorer restarts and destroys the taskbar.
    bool CreateWidgetWindow();
    void RecreateWidget();
    void ScheduleWidgetRecreation();

    // Messages / lifecycle
    void OnTimer(UINT_PTR id);
    void OnAnimTick();
    void OnMediaSnapshot(std::unique_ptr<MediaSnapshot> snapshot);
    void OnTrayCallback(WPARAM wParam, LPARAM lParam);
    void OnTaskbarCreated();
    void OnForegroundChanged();
    void OnSettingChange();
    void OnDisplayChange();

    // Placement and z-order
    bool AttachToTaskbar(HWND shell);
    bool IsAttachedToTaskbar() const;
    void UpdateTaskbar(bool force);
    void HideWidget();
    void EnsureZOrder();
    void ApplyPreferredMode(LayoutMode mode, bool save);
    void ApplyAutoLayout(bool save);
    void CycleMode();

    // Animation and rendering
    void KickAnimation();
    void StopAnimTimer();
    void SnapVisuals();
    bool StepAnimations(float dt);
    void RenderNow(float dtAnim);
    void StartDib(int width, int height);
    void ReleaseDib();
    ui::Layout CurrentLayout() const;
    float CurrentWidthDip() const;
    float DipScale() const { return scale_ > 0.05f ? scale_ : 1.0f; }

    // Input
    void OnMouseMove(int x, int y);
    void OnMouseLeave();
    void OnLButtonDown(int x, int y);
    void OnLButtonUp(int x, int y);
    void OnRButtonUp(int x, int y);
    void OnMButtonUp(int x, int y);
    void OnCaptureChanged();
    int HitButton(float dipX, float dipY) const;
    bool HitClickableRegion(float dipX, float dipY) const;
    bool HitTextRegion(float dipX, float dipY) const;
    void UpdateHoverFromPoint(int x, int y);
    void PerformButton(int button);
    void TogglePlayback();
    void SkipTrack(int delta);

    // Tooltip with the full track info when the text is ellipsized.
    void CreateTooltip();
    void DestroyTooltip();
    TOOLINFOW MakeToolInfo(const wchar_t* text) const;
    void UpdateTooltip();
    void HideTooltip();

    // Settings / theme / tray
    bool AnimationsEnabled() const { return settings_.animations && systemAnimations_; }
    void RefreshPalette();
    void RefreshSystemAnimations();
    void UpdateIdleIconMode();
    float CurrentProgress() const;
    double ExtrapolatedTimelinePosition(std::chrono::steady_clock::time_point now) const;
    void SaveSettings();
    void RecordSettingsStamp();
    void CheckSettingsFile();
    void ReloadSettingsFromDisk();
    void AddTrayIcon();
    void RemoveTrayIcon();
    void ShowContextMenu(POINT screenPoint);
    void HandleMenuCommand(UINT command);
    void OpenSettingsFile();
    void ApplyMediaSnapshot(const MediaSnapshot& snapshot);

    // Demo mode
    void InitDemo();
    void DemoTogglePlay();
    void DemoSkip(int delta);
    bool LoadAssetFile(const wchar_t* fileName, std::vector<uint8_t>* out) const;

    // ---- state -------------------------------------------------------------
    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;        // visible widget window (owned by the taskbar)
    HWND notifyHwnd_ = nullptr;  // hidden top-level window that outlives Explorer restarts
    bool shuttingDown_ = false;
    HANDLE singleInstanceMutex_ = nullptr;

    UINT msgTaskbarCreated_ = 0;
    UINT msgTray_ = 0;
    UINT msgMediaSnapshot_ = 0;
    UINT msgZOrder_ = 0;

    HICON iconBig_ = nullptr;
    HICON iconSmall_ = nullptr;
    HICON trayIcon_ = nullptr;
    bool trayAdded_ = false;

    HDC memDc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ oldBitmap_ = nullptr;
    void* dibBits_ = nullptr;
    int dibWidth_ = 0;
    int dibHeight_ = 0;
    bool loggedUpdateError_ = false;

    std::filesystem::path settingsPath_;
    std::filesystem::path logPath_;
    Settings settings_;
    std::wstring settingsStamp_;  // last write time + size, empty when unknown

    bool demo_ = false;
    bool idlePreview_ = false;
    int demoIndex_ = 0;
    std::vector<std::shared_ptr<const ArtworkImage>> demoArtwork_;

    OccupancyMonitor occupancy_;
    std::unique_ptr<MediaService> media_;
    Renderer renderer_;
    HWINEVENTHOOK winEventHook_ = nullptr;

    bool animFrameSkip_ = false;  // waveform-only frames are painted at ~30 fps
    bool systemLight_ = false;
    bool systemAnimations_ = true;
    D2D1_COLOR_F systemAccent_{};
    Palette palette_{};
    std::vector<MediaSessionInfo> sessions_;

    // Track / playback
    TrackState track_{};
    std::wstring oldTitle_;
    std::wstring oldArtist_;
    anim::Tween trackFade_{};
    float trackFadeValue_ = 1.0f;
    float playPulse_ = 0.0f;
    std::chrono::steady_clock::time_point timelineStamp_{};

    // Taskbar placement
    HWND shellWnd_ = nullptr;
    bool attachedToTaskbar_ = false;  // widget is a WS_CHILD of Shell_TrayWnd
    bool attachFailureLogged_ = false;
    float scale_ = 1.0f;
    float heightDip_ = 44.0f;
    int heightPx_ = 44;
    int topPx_ = 0;
    int anchorRightPx_ = 0;
    int lastPixelWidth_ = 0;
    int lastPixelHeight_ = 0;
    bool visible_ = false;
    bool userHidden_ = false;

    // Modes and animations
    LayoutMode preferredMode_ = LayoutMode::Expanded;
    LayoutMode effectiveMode_ = LayoutMode::Expanded;
    bool autoLayout_ = false;  // runtime "auto" density selection (settings.layout == "auto")
    // Idle Icon behaviour collapses to Mini while idle and restores the user's
    // preferred mode when a track appears.
    bool idleIconMode_ = false;
    LayoutMode savedPreferredMode_ = LayoutMode::Expanded;
    bool savedAutoLayout_ = false;
    anim::Tween modeTween_{};
    float modeMix_ = 0.0f;
    float modeTargetMix_ = 0.0f;
    anim::Tween chevronTween_{};
    float chevronRotation_ = 0.0f;
    anim::ButtonAnimation prevAnim_{};
    anim::ButtonAnimation playAnim_{};
    anim::ButtonAnimation nextAnim_{};
    anim::ButtonAnimation chevronAnim_{};
    anim::Waveform waveform_{};
    float panelHover_ = 0.0f;
    bool panelHoverTarget_ = false;

    bool comInitialized_ = false;
    bool animTimerRunning_ = false;
    std::chrono::steady_clock::time_point lastAnimTick_{};

    // Mouse
    int hoverButton_ = -1;
    bool hoverClickable_ = false;
    int pressedButton_ = -1;
    bool pressedClickable_ = false;
    bool leftDown_ = false;
    bool mouseTracking_ = false;

    // Tooltip
    HWND tooltip_ = nullptr;
    bool tooltipShown_ = false;
    bool textHover_ = false;
    std::wstring tooltipText_;
};
