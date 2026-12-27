#include "App.h"

#include "Log.h"
#include "Util.h"

#include <windowsx.h>

#include <objbase.h>

// Windows.UI.ViewManagement.UISettings provides the system accent colour.
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <winrt/base.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string_view>

namespace {

constexpr wchar_t kWindowClass[] = L"YandexWidgetAnotherVersionWindow";
constexpr wchar_t kNotifyClass[] = L"YandexWidgetAnotherVersionNotify";
constexpr wchar_t kSingleInstanceMutex[] = L"Local\\YandexWidget_AnotherVersion_SingleInstance";
constexpr UINT kTrayIconId = 1;
constexpr int kIconResourceId = 101;

constexpr UINT kMsgTray = WM_APP + 1;
constexpr UINT kMsgMediaSnapshot = WM_APP + 2;
constexpr UINT kMsgZOrder = WM_APP + 3;
// Posted to the message queue (hwnd == nullptr) when the widget window is
// destroyed by the shell (Explorer restart) so it can be rebuilt.
constexpr UINT kMsgRecreateWidget = WM_APP + 4;

constexpr UINT_PTR kAnimTimerId = 1;
constexpr UINT_PTR kSlowTimerId = 2;
constexpr UINT_PTR kTooltipTimerId = 3;
constexpr UINT kAnimIntervalMs = 15;
constexpr UINT kSlowIntervalMs = 1000;
constexpr UINT kTooltipDelayMs = 400;

constexpr wchar_t kIdleTitleText[] = L"\u041d\u0438\u0447\u0435\u0433\u043e \u043d\u0435 \u0438\u0433\u0440\u0430\u0435\u0442";
constexpr wchar_t kIdleArtistText[] = L"\u0417\u0430\u043f\u0443\u0441\u0442\u0438\u0442\u0435 \u042f\u043d\u0434\u0435\u043a\u0441 \u041c\u0443\u0437\u044b\u043a\u0443";

constexpr UINT kMenuExpanded = 1;
constexpr UINT kMenuCompact = 2;
constexpr UINT kMenuMini = 3;
constexpr UINT kMenuTogglePlay = 4;
constexpr UINT kMenuPrev = 5;
constexpr UINT kMenuNext = 6;
constexpr UINT kMenuAuto = 7;
constexpr UINT kMenuOpenMusic = 10;
constexpr UINT kMenuOpenSettings = 11;
constexpr UINT kMenuAutostart = 12;
constexpr UINT kMenuToggleVisible = 13;
constexpr UINT kMenuExit = 14;
constexpr UINT kMenuSessionAuto = 20;
constexpr UINT kMenuSessionBase = 100;
constexpr UINT kMenuSessionMax = 90;

// Extra free space required before auto layout upgrades to a wider density.
// Shrinking happens immediately when the current mode stops fitting.
constexpr float kAutoHysteresisDip = 14.0f;

constexpr wchar_t kTrayTooltip[] = L"\u042f\u043d\u0434\u0435\u043a\u0441 \u041c\u0443\u0437\u044b\u043a\u0430 \u2014 \u0432\u0438\u0434\u0436\u0435\u0442";

struct DemoTrack {
    const wchar_t* title;
    const wchar_t* artist;
    const wchar_t* file;
    double positionSec;
    double durationSec;
};

constexpr DemoTrack kDemoTracks[] = {
    {L"Midnight City", L"M83", L"demo_cover_1.png", 57.0, 243.0},
    {L"Instant Crush", L"Daft Punk", L"demo_cover_2.png", 128.0, 337.0},
    {L"Nightcall", L"Kavinsky", L"demo_cover_3.png", 41.0, 258.0},
    // Long metadata to preview ellipsis + tooltip in every layout.
    {L"Nightcall (Live at Coachella 2024 \u2014 Extended Club Remix) [Remastered]",
     L"Kavinsky, The Midnight Orchestra & Friends", L"demo_cover_3.png", 92.0, 412.0},
};
constexpr int kDemoTrackCount = static_cast<int>(std::size(kDemoTracks));

App* g_app = nullptr;

// System accent colour for accentColor == "auto". Falls back to the Windows
// default blue when UISettings is unavailable.
D2D1_COLOR_F QuerySystemAccent() {
    try {
        winrt::Windows::UI::ViewManagement::UISettings ui;
        const auto color = ui.GetColorValue(winrt::Windows::UI::ViewManagement::UIColorType::Accent);
        return ColorRgba(static_cast<float>(color.R) / 255.0f, static_cast<float>(color.G) / 255.0f,
                         static_cast<float>(color.B) / 255.0f, 1.0f);
    } catch (...) {
        return ColorRgba(0.0f, 0.471f, 0.831f, 1.0f);  // #0078D4
    }
}

}  // namespace

App::App() = default;

App::~App() {
    Shutdown();
}

int App::Run(HINSTANCE instance, int /*showCommand*/) {
    instance_ = instance;
    g_app = this;

    if (!ParseCommandLine()) {
        return 0;
    }

    if (!logPath_.empty()) {
        Log::Init(logPath_.wstring());
    }
    Log::Info(L"YandexWidget starting");
    if (demo_) {
        Log::Info(L"Demo mode enabled");
    } else if (idlePreview_) {
        Log::Info(L"Idle preview enabled");
    }

    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    comInitialized_ = SUCCEEDED(comResult);

    singleInstanceMutex_ = CreateMutexW(nullptr, TRUE, kSingleInstanceMutex);
    if (singleInstanceMutex_ == nullptr || GetLastError() == ERROR_ALREADY_EXISTS) {
        Log::Info(L"Another instance is already running; exiting");
        if (singleInstanceMutex_ != nullptr) {
            CloseHandle(singleInstanceMutex_);
            singleInstanceMutex_ = nullptr;
        }
        if (comInitialized_) {
            CoUninitialize();
            comInitialized_ = false;
        }
        Log::Shutdown();
        g_app = nullptr;
        return 0;
    }

    if (!Init()) {
        Log::Error(L"Initialization failed");
        Shutdown();
        return 1;
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        // Thread messages (no target window) carry window-recreation requests.
        if (msg.hwnd == nullptr && msg.message == kMsgRecreateWidget) {
            RecreateWidget();
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    Shutdown();
    return static_cast<int>(msg.wParam);
}

bool App::ParseCommandLine() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv == nullptr) {
        return true;
    }

    std::wstring cliLog;
    std::wstring cliSettings;
    for (int i = 1; i < argc; ++i) {
        const std::wstring_view arg = argv[i];
        if (arg == L"--demo") {
            demo_ = true;
        } else if (arg == L"--idle") {
            idlePreview_ = true;
        } else if (arg == L"--settings" && i + 1 < argc) {
            cliSettings = argv[++i];
        } else if (arg == L"--log") {
            if (i + 1 < argc && argv[i + 1][0] != L'-') {
                cliLog = argv[++i];
            } else {
                cliLog = L"1";
            }
        }
    }
    LocalFree(argv);

    if (!cliLog.empty()) {
        logPath_ = cliLog == L"1" ? (util::GetLocalDataDirectory() / L"widget.log") : std::filesystem::path(cliLog);
    } else {
        std::wstring envLog = util::GetEnv(L"YANDEXWIDGET_LOG");
        if (!envLog.empty()) {
            logPath_ = envLog == L"1" ? (util::GetLocalDataDirectory() / L"widget.log") : std::filesystem::path(envLog);
        }
    }

    settingsPath_ = cliSettings.empty() ? util::GetDefaultSettingsPath() : std::filesystem::path(cliSettings);
    return true;
}

bool App::Init() {
    INITCOMMONCONTROLSEX commonControls{sizeof(commonControls), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES};
    InitCommonControlsEx(&commonControls);

    const bool systemLight = IsSystemLightTheme();
    systemLight_ = systemLight;
    systemAccent_ = QuerySystemAccent();
    RefreshSystemAnimations();

    std::string loadError;
    bool existed = false;
    settings_ = Settings::Load(settingsPath_, &existed, &loadError);
    if (!loadError.empty()) {
        Log::Error(L"Settings parse error: " + util::Utf8ToWide(loadError));
    }
    if (!existed) {
        SaveSettings();
        Log::Info(L"Created default settings at " + settingsPath_.wstring());
    } else {
        RecordSettingsStamp();
    }

    preferredMode_ = settings_.layout;
    autoLayout_ = settings_.autoLayout;
    idleIconMode_ = false;
    UpdateIdleIconMode();
    effectiveMode_ = preferredMode_;
    modeTargetMix_ = static_cast<float>(static_cast<int>(effectiveMode_));
    modeTween_.Snap(modeTargetMix_);
    modeMix_ = modeTargetMix_;
    chevronRotation_ = effectiveMode_ == LayoutMode::Mini ? 180.0f : 0.0f;
    chevronTween_.Snap(chevronRotation_);
    trackFade_.Snap(1.0f);
    trackFadeValue_ = 1.0f;
    waveform_.Reset();
    RefreshPalette();

    msgTaskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    msgTray_ = kMsgTray;
    msgMediaSnapshot_ = kMsgMediaSnapshot;
    msgZOrder_ = kMsgZOrder;

    iconBig_ = static_cast<HICON>(LoadImageW(instance_, MAKEINTRESOURCEW(kIconResourceId), IMAGE_ICON,
                                             GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    iconSmall_ = static_cast<HICON>(LoadImageW(instance_, MAKEINTRESOURCEW(kIconResourceId), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    trayIcon_ = iconSmall_ != nullptr ? iconSmall_ : iconBig_;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &App::WndProcStatic;
    wc.hInstance = instance_;
    wc.hIcon = iconBig_;
    wc.hIconSm = iconSmall_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWindowClass;
    if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        Log::Error(L"RegisterClassExW failed: " + util::FormatWin32Error(GetLastError()));
        return false;
    }

    // Hidden top-level window that survives Explorer restarts. It receives the
    // TaskbarCreated broadcast, tray callbacks, media snapshots and the slow
    // timer, so the process stays alive if the widget window is destroyed.
    WNDCLASSEXW nc = wc;
    nc.lpfnWndProc = &App::NotifyWndProcStatic;
    nc.lpszClassName = kNotifyClass;
    nc.hIcon = nullptr;
    nc.hIconSm = nullptr;
    if (RegisterClassExW(&nc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        Log::Error(L"RegisterClassExW(notify) failed: " + util::FormatWin32Error(GetLastError()));
        return false;
    }
    notifyHwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kNotifyClass, L"Yandex Music Widget (notify)",
                                  WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance_, this);
    if (notifyHwnd_ == nullptr) {
        Log::Error(L"CreateWindowExW(notify) failed: " + util::FormatWin32Error(GetLastError()));
        return false;
    }

    if (!CreateWidgetWindow()) {
        return false;
    }

    if (!renderer_.Initialize()) {
        Log::Error(L"Renderer initialization failed");
        return false;
    }

    occupancy_.Start();

    if (demo_) {
        InitDemo();
    } else if (!idlePreview_) {
        media_ = std::make_unique<MediaService>(notifyHwnd_, msgMediaSnapshot_);
        media_->SetPreferredSession(util::Utf8ToWide(settings_.session));
        media_->Start();
    }

    AddTrayIcon();

    winEventHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, &App::WinEventProc, 0, 0,
                                    WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    SetTimer(notifyHwnd_, kSlowTimerId, kSlowIntervalMs, nullptr);

    UpdateTaskbar(true);
    return true;
}

bool App::CreateWidgetWindow() {
    if (hwnd_ != nullptr) {
        return true;
    }
    // A layered, non-activating window. It is attached as a child of the
    // taskbar right below so the shell keeps it inside the taskbar's own
    // composition band: a top-most popup alone gets painted over when the Start
    // menu opens. (WS_EX_TOPMOST must not be set while converting to a child.)
    // If attaching fails the window stays a top-most popup and EnsureZOrder
    // falls back to HWND_TOPMOST.
    hwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kWindowClass,
                            L"Yandex Music Widget", WS_POPUP, 0, 0, 400, 44, nullptr, nullptr, instance_, this);
    if (hwnd_ == nullptr) {
        Log::Error(L"CreateWindowExW failed: " + util::FormatWin32Error(GetLastError()));
        return false;
    }
    visible_ = false;
    attachedToTaskbar_ = false;
    lastPixelWidth_ = 0;
    lastPixelHeight_ = 0;
    AttachToTaskbar(FindWindowW(L"Shell_TrayWnd", nullptr));
    CreateTooltip();
    return true;
}

bool App::IsAttachedToTaskbar() const {
    return attachedToTaskbar_ && hwnd_ != nullptr && GetParent(hwnd_) != nullptr;
}

bool App::AttachToTaskbar(HWND shell) {
    if (hwnd_ == nullptr || shell == nullptr) {
        return false;
    }
    if (attachedToTaskbar_ && GetParent(hwnd_) == shell) {
        return true;
    }
    // Reparenting to the taskbar of another process works only after the
    // window style is switched to WS_CHILD; as a child of Shell_TrayWnd the
    // widget stays visible in the taskbar band while Start and the tray
    // flyouts are open.
    const LONG_PTR oldStyle = GetWindowLongPtrW(hwnd_, GWL_STYLE);
    const LONG_PTR oldExStyle = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    const LONG_PTR childStyle = (oldStyle & ~static_cast<LONG_PTR>(WS_POPUP)) | WS_CHILD | WS_CLIPSIBLINGS;
    // A fallback top-most popup keeps WS_EX_TOPMOST unless it is cleared by
    // SetWindowPos while still a top-level window; otherwise the reattached
    // child would stay marked top-most among the taskbar's children.
    if ((oldExStyle & WS_EX_TOPMOST) != 0) {
        SetWindowPos(hwnd_, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    SetWindowLongPtrW(hwnd_, GWL_STYLE, childStyle);
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, oldExStyle & ~static_cast<LONG_PTR>(WS_EX_TOPMOST));
    SetLastError(0);
    SetParent(hwnd_, shell);
    if (GetParent(hwnd_) != shell) {
        const DWORD error = GetLastError();
        SetWindowLongPtrW(hwnd_, GWL_STYLE, oldStyle);
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, oldExStyle);
        attachedToTaskbar_ = false;
        // While Start or a tray flyout is open the shell promotes the taskbar
        // to a higher z-order band and refuses cross-process reparenting; the
        // slow timer retries until the flyout closes, so log only once.
        if (!attachFailureLogged_) {
            attachFailureLogged_ = true;
            Log::Info(L"Taskbar not attachable yet (a shell flyout may be open); will retry: " +
                      util::FormatWin32Error(error));
        }
        if (visible_) {
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        return false;
    }
    attachedToTaskbar_ = true;
    attachFailureLogged_ = false;
    if (visible_) {
        // Layered child windows position their bitmap in the parent's client
        // coordinates, so repaint now that the window has a new parent.
        RenderNow(0.0f);
        SetWindowPos(hwnd_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    return true;
}

void App::ScheduleWidgetRecreation() {
    if (shuttingDown_ || hwnd_ == nullptr) {
        return;
    }
    HideWidget();
    DestroyTooltip();
    StopAnimTimer();
    attachedToTaskbar_ = false;
    attachFailureLogged_ = false;
    loggedUpdateError_ = false;
    hwnd_ = nullptr;
    PostThreadMessageW(GetCurrentThreadId(), kMsgRecreateWidget, 0, 0);
}

void App::RecreateWidget() {
    if (shuttingDown_ || hwnd_ != nullptr) {
        return;
    }
    Log::Info(L"Recreating widget window after shell restart");
    // The Explorer tray was rebuilt with the taskbar: forget the stale icon and
    // tooltip before rebuilding the window.
    trayAdded_ = false;
    DestroyTooltip();
    if (!CreateWidgetWindow()) {
        Log::Error(L"Widget window recreation failed; retrying on the slow timer");
        return;
    }
    AddTrayIcon();
    UpdateTaskbar(true);
    KickAnimation();
}

void App::Shutdown() {
    shuttingDown_ = true;

    if (animTimerRunning_ && notifyHwnd_ != nullptr) {
        KillTimer(notifyHwnd_, kAnimTimerId);
    }
    animTimerRunning_ = false;

    if (notifyHwnd_ != nullptr) {
        KillTimer(notifyHwnd_, kSlowTimerId);
    }

    if (winEventHook_ != nullptr) {
        UnhookWinEvent(winEventHook_);
        winEventHook_ = nullptr;
    }

    if (media_) {
        media_->Stop();
        media_.reset();
    }
    occupancy_.Stop();

    // Free any snapshots that were posted but not yet handled.
    if (notifyHwnd_ != nullptr) {
        MSG pending{};
        while (PeekMessageW(&pending, notifyHwnd_, msgMediaSnapshot_, msgMediaSnapshot_, PM_REMOVE)) {
            delete reinterpret_cast<MediaSnapshot*>(pending.lParam);
        }
    }

    DestroyTooltip();
    RemoveTrayIcon();

    if (hwnd_ != nullptr) {
        if (IsWindow(hwnd_)) {
            DestroyWindow(hwnd_);
        }
        hwnd_ = nullptr;
    }

    if (notifyHwnd_ != nullptr) {
        if (IsWindow(notifyHwnd_)) {
            DestroyWindow(notifyHwnd_);
        }
        notifyHwnd_ = nullptr;
    }

    if (instance_ != nullptr) {
        UnregisterClassW(kWindowClass, instance_);
        UnregisterClassW(kNotifyClass, instance_);
    }

    ReleaseDib();
    renderer_.Shutdown();

    if (singleInstanceMutex_ != nullptr) {
        CloseHandle(singleInstanceMutex_);
        singleInstanceMutex_ = nullptr;
    }

    if (comInitialized_) {
        CoUninitialize();
        comInitialized_ = false;
    }

    if (g_app == this) {
        g_app = nullptr;
    }
    Log::Shutdown();
}

// ---------------------------------------------------------------------------
// Window procedure
// ---------------------------------------------------------------------------

LRESULT CALLBACK App::WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    App* app = g_app;
    if (app != nullptr) {
        return app->WndProc(hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK App::NotifyWndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    App* app = g_app;
    if (app != nullptr) {
        return app->NotifyWndProc(hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// The notify window is invisible and never owned by the shell, so it keeps
// receiving broadcasts (including TaskbarCreated) while the visible widget
// window is rebuilt after an Explorer restart.
LRESULT App::NotifyWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == msgTaskbarCreated_ && msgTaskbarCreated_ != 0) {
        OnTaskbarCreated();
        return 0;
    }
    if (msg == msgTray_ && msgTray_ != 0) {
        OnTrayCallback(wParam, lParam);
        return 0;
    }
    if (msg == msgMediaSnapshot_ && msgMediaSnapshot_ != 0) {
        OnMediaSnapshot(std::unique_ptr<MediaSnapshot>(reinterpret_cast<MediaSnapshot*>(lParam)));
        return 0;
    }
    if (msg == msgZOrder_ && msgZOrder_ != 0) {
        EnsureZOrder();
        return 0;
    }
    if (msg == WM_TIMER) {
        OnTimer(static_cast<UINT_PTR>(wParam));
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void CALLBACK App::WinEventProc(HWINEVENTHOOK /*hook*/, DWORD /*event*/, HWND /*hwnd*/, LONG /*idObject*/, LONG /*idChild*/,
                                DWORD /*thread*/, DWORD /*time*/) {
    App* app = g_app;
    if (app != nullptr && app->notifyHwnd_ != nullptr) {
        PostMessageW(app->notifyHwnd_, kMsgZOrder, 0, 0);
    }
}

LRESULT App::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_NCCREATE: {
            hwnd_ = hwnd;
            return TRUE;
        }
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                SetCursor(LoadCursorW(nullptr, (hoverButton_ >= 0 || hoverClickable_) ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_MOUSEMOVE:
            OnMouseMove(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;
        case WM_MOUSELEAVE:
            mouseTracking_ = false;
            OnMouseLeave();
            return 0;
        case WM_LBUTTONDOWN:
            OnLButtonDown(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;
        case WM_LBUTTONUP:
            OnLButtonUp(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;
        case WM_RBUTTONUP:
            OnRButtonUp(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;
        case WM_MBUTTONUP:
            OnMButtonUp(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;
        case WM_CAPTURECHANGED:
            OnCaptureChanged();
            return 0;
        case WM_TIMER:
            OnTimer(static_cast<UINT_PTR>(wParam));
            return 0;
        case WM_SETTINGCHANGE:
            OnSettingChange();
            return 0;
        case WM_DISPLAYCHANGE:
            OnDisplayChange();
            return 0;
        case WM_DPICHANGED:
            UpdateTaskbar(false);
            return 0;
        case WM_CLOSE:
            // Explicit quit (tray menu). Mark it so WM_DESTROY quits the loop
            // instead of treating this as an Explorer-restart recreation.
            shuttingDown_ = true;
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (hwnd == hwnd_ && !shuttingDown_) {
                // The widget window was destroyed externally (e.g. the shell
                // tearing down the taskbar during an Explorer restart). Stay
                // alive via the notify window and rebuild the widget.
                Log::Info(L"Widget window destroyed externally; scheduling recreation");
                ScheduleWidgetRecreation();
                return 0;
            }
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }

    if (msg == msgTray_ && msgTray_ != 0) {
        OnTrayCallback(wParam, lParam);
        return 0;
    }
    if (msg == msgMediaSnapshot_ && msgMediaSnapshot_ != 0) {
        OnMediaSnapshot(std::unique_ptr<MediaSnapshot>(reinterpret_cast<MediaSnapshot*>(lParam)));
        return 0;
    }
    if (msg == msgZOrder_ && msgZOrder_ != 0) {
        EnsureZOrder();
        return 0;
    }
    if (msg == msgTaskbarCreated_ && msgTaskbarCreated_ != 0) {
        OnTaskbarCreated();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ---------------------------------------------------------------------------
// Timers / messages
// ---------------------------------------------------------------------------

void App::OnTimer(UINT_PTR id) {
    if (id == kAnimTimerId) {
        OnAnimTick();
    } else if (id == kSlowTimerId) {
        CheckSettingsFile();
        UpdateTaskbar(false);
        EnsureZOrder();
        // With animations off (or Reduce Motion on) the render timer is idle:
        // repaint the progress line about once a second while playing.
        if (visible_ && track_.hasTrack && track_.isPlaying && track_.hasTimeline && !animTimerRunning_) {
            RenderNow(0.0f);
        }
    } else if (id == kTooltipTimerId) {
        KillTimer(hwnd_, kTooltipTimerId);
        if (textHover_ && !leftDown_ && visible_) {
            UpdateTooltip();
        }
    }
}

void App::OnAnimTick() {
    const auto now = std::chrono::steady_clock::now();
    float dt = std::chrono::duration<float>(now - lastAnimTick_).count();
    lastAnimTick_ = now;
    dt = std::clamp(dt, 0.0f, 0.05f);

    const bool active = StepAnimations(dt);
    const float speed = AnimationsEnabled() ? static_cast<float>(settings_.animationSpeed) : 0.0f;
    if (visible_) {
        // During sustained playback the visualizer is usually the only thing
        // moving. Repaint it at ~30 fps in that case to halve the CPU cost of
        // software rendering; interactive tweens (hover, press, mode change,
        // artwork cross-fade) still run at the full ~60 fps.
        const float panelTarget = panelHoverTarget_ ? 1.0f : 0.0f;
        const bool busy = modeTween_.Active() || chevronTween_.Active() || trackFade_.Active() || renderer_.Animating() ||
                          playPulse_ > 0.0f || std::fabs(panelHover_ - panelTarget) > 0.002f || prevAnim_.InMotion() ||
                          playAnim_.InMotion() || nextAnim_.InMotion() || chevronAnim_.InMotion();
        const bool waveOnly = active && !busy;
        if (!waveOnly || !animFrameSkip_) {
            RenderNow(dt * speed);
        }
        animFrameSkip_ = waveOnly && !animFrameSkip_;
    }
    if (!active) {
        animFrameSkip_ = false;
        StopAnimTimer();
    }
}

void App::OnMediaSnapshot(std::unique_ptr<MediaSnapshot> snapshot) {
    if (demo_ || !snapshot) {
        return;
    }
    ApplyMediaSnapshot(*snapshot);
}

void App::OnTaskbarCreated() {
    Log::Info(L"TaskbarCreated received");
    trayAdded_ = false;
    AddTrayIcon();
    UpdateTaskbar(true);
}

void App::OnForegroundChanged() {
    EnsureZOrder();
}

void App::OnSettingChange() {
    UpdateTaskbar(false);
}

void App::OnDisplayChange() {
    UpdateTaskbar(false);
}

// ---------------------------------------------------------------------------
// Taskbar placement / z-order
// ---------------------------------------------------------------------------

void App::UpdateTaskbar(bool force) {
    if (hwnd_ == nullptr) {
        return;
    }
    if (!IsWindow(hwnd_)) {
        // As a child of Shell_TrayWnd the widget dies together with the
        // taskbar on an Explorer restart, and the shell does not always
        // deliver WM_DESTROY to a cross-process child. Notice the stale handle
        // here (slow timer / TaskbarCreated) and rebuild the window.
        Log::Info(L"Widget window handle is no longer valid; scheduling recreation");
        ScheduleWidgetRecreation();
        return;
    }

    TaskbarInfo info{};
    const bool ok = QueryTaskbar(&occupancy_, info);
    bool paletteChanged = false;
    if (ok) {
        const bool light = IsSystemLightTheme();
        if (light != systemLight_) {
            systemLight_ = light;
            RefreshPalette();
            paletteChanged = true;
        }
        shellWnd_ = info.shell;
        if (!IsAttachedToTaskbar() || GetParent(hwnd_) != info.shell) {
            AttachToTaskbar(info.shell);
        }
    }
    // Accent ("auto") and Reduce Motion can change while the app is running;
    // WM_SETTINGCHANGE leads here through the slow timer.
    if (settings_.accentColor == "auto") {
        const D2D1_COLOR_F accent = QuerySystemAccent();
        if (std::fabs(accent.r - systemAccent_.r) + std::fabs(accent.g - systemAccent_.g) +
                std::fabs(accent.b - systemAccent_.b) >
            0.004f) {
            systemAccent_ = accent;
            RefreshPalette();
            paletteChanged = true;
        }
    }
    const bool animationsBefore = systemAnimations_;
    RefreshSystemAnimations();
    if (animationsBefore != systemAnimations_) {
        paletteChanged = true;  // forces a re-render / snap with the new motion mode
    }

    auto hide = [this] { HideWidget(); };

    if (!ok || !info.horizontal || info.autoHide) {
        hide();
        return;
    }
    if (info.quiet && settings_.autoHideOnFullscreen) {
        hide();
        return;
    }
    const bool hasTrackNow = demo_ || track_.hasTrack;
    if (!hasTrackNow && settings_.idleBehavior == IdleBehavior::Hide) {
        hide();
        return;
    }
    if (userHidden_) {
        hide();
        return;
    }

    const float scale = std::clamp(info.scale, 0.5f, 4.0f);
    const int taskbarHeight = static_cast<int>(info.rect.bottom - info.rect.top);
    if (taskbarHeight <= 0) {
        hide();
        return;
    }

    const int marginPx = static_cast<int>(std::lround(settings_.verticalMargin * scale));
    const int newHeightPx = std::max(24, taskbarHeight - 2 * marginPx);
    const float newHeightDip = static_cast<float>(newHeightPx) / scale;
    const int newTopPx = static_cast<int>(info.rect.top) + (taskbarHeight - newHeightPx) / 2;
    const int rightEdgePx = info.trayLeft - static_cast<int>(std::lround(settings_.offsetFromTray * scale));
    const int leftBoundPx = std::max<int>(info.lastAppRight, static_cast<int>(info.rect.left));
    const float availableDip = static_cast<float>(rightEdgePx - leftBoundPx) / scale - 6.0f;

    auto widthOf = [this](LayoutMode mode) {
        switch (mode) {
            case LayoutMode::Expanded: return static_cast<float>(settings_.expandedWidth);
            case LayoutMode::Compact: return ui::kCompactWidth;
            case LayoutMode::Mini: return ui::kMiniWidth;
        }
        return 380.0f;
    };
    auto fits = [&](LayoutMode mode) { return widthOf(mode) <= availableDip; };

    LayoutMode desired = preferredMode_;
    if (autoLayout_) {
        // Auto density: follow the free space between the last app button and
        // the tray. Upgrading to a wider mode needs a small hysteresis margin
        // so tiny occupancy jitter does not make the widget flip-flop.
        const LayoutMode order[3] = {LayoutMode::Expanded, LayoutMode::Compact, LayoutMode::Mini};
        const int currentIndex = static_cast<int>(effectiveMode_);
        bool found = false;
        for (int i = 0; i < 3; ++i) {
            const bool wider = i < currentIndex;
            const float needed = widthOf(order[i]) + (wider ? kAutoHysteresisDip : 0.0f);
            if (needed <= availableDip) {
                desired = order[i];
                found = true;
                break;
            }
        }
        if (!found) {
            hide();
            return;
        }
    } else if (!fits(desired)) {
        if (desired == LayoutMode::Expanded && fits(LayoutMode::Compact)) {
            desired = LayoutMode::Compact;
        } else if (desired != LayoutMode::Mini && fits(LayoutMode::Mini)) {
            desired = LayoutMode::Mini;
        } else {
            hide();
            return;
        }
    }

    bool changed = false;
    const bool geometryChanged = !(scale_ == scale) || topPx_ != newTopPx || heightPx_ != newHeightPx ||
                                 std::fabs(heightDip_ - newHeightDip) > 0.0005f || anchorRightPx_ != rightEdgePx;
    scale_ = scale;
    topPx_ = newTopPx;
    heightPx_ = newHeightPx;
    heightDip_ = newHeightDip;
    anchorRightPx_ = rightEdgePx;

    if (desired != effectiveMode_) {
        effectiveMode_ = desired;
        changed = true;
    }

    const float targetMix = static_cast<float>(static_cast<int>(effectiveMode_));
    const bool firstShow = !visible_;
    if (std::fabs(modeTargetMix_ - targetMix) > 0.0001f || firstShow) {
        modeTargetMix_ = targetMix;
        const float chevronTarget = effectiveMode_ == LayoutMode::Mini ? 180.0f : 0.0f;
        if (firstShow || !AnimationsEnabled()) {
            modeTween_.Snap(targetMix);
            modeMix_ = targetMix;
            chevronTween_.Snap(chevronTarget);
            chevronRotation_ = chevronTarget;
        } else {
            modeTween_.To(targetMix, 0.20f);
            chevronTween_.To(chevronTarget, 0.20f);
        }
        changed = true;
    }

    if (firstShow) {
        visible_ = true;
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        if (IsAttachedToTaskbar()) {
            SetWindowPos(hwnd_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        } else {
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        changed = true;
    }

    if (changed || geometryChanged || force || paletteChanged) {
        if (!AnimationsEnabled()) {
            SnapVisuals();
        }
        RenderNow(0.0f);
        KickAnimation();
    }
}

void App::HideWidget() {
    if (leftDown_) {
        leftDown_ = false;
        if (GetCapture() == hwnd_) {
            ReleaseCapture();
        }
    }
    if (textHover_ || tooltipShown_) {
        if (hwnd_ != nullptr) {
            KillTimer(hwnd_, kTooltipTimerId);
        }
        textHover_ = false;
        HideTooltip();
    }
    pressedButton_ = -1;
    pressedClickable_ = false;
    hoverButton_ = -1;
    hoverClickable_ = false;
    panelHoverTarget_ = false;
    if (visible_) {
        ShowWindow(hwnd_, SW_HIDE);
    }
    visible_ = false;
    StopAnimTimer();
}

void App::EnsureZOrder() {
    if (hwnd_ == nullptr || !visible_) {
        return;
    }
    if (IsAttachedToTaskbar()) {
        // Stay on top of the taskbar's other child windows; the shell
        // re-composes the taskbar when Start or the tray flyouts open.
        SetWindowPos(hwnd_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
        return;
    }
    // Fallback popup: re-assert top-most on every opportunity so the widget
    // stays visible while shell flyouts are open.
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
}

void App::ApplyPreferredMode(LayoutMode mode, bool save) {
    // An explicit choice wins over the automatic idle-icon collapse.
    idleIconMode_ = false;
    autoLayout_ = false;
    preferredMode_ = mode;
    if (save && settings_.rememberLayout) {
        settings_.layout = mode;
        settings_.autoLayout = false;
        SaveSettings();
    }
    userHidden_ = false;
    UpdateTaskbar(false);
}

void App::ApplyAutoLayout(bool save) {
    idleIconMode_ = false;
    autoLayout_ = true;
    if (save && settings_.rememberLayout) {
        settings_.autoLayout = true;
        SaveSettings();
    }
    userHidden_ = false;
    UpdateTaskbar(false);
}

void App::CycleMode() {
    LayoutMode next = LayoutMode::Expanded;
    switch (effectiveMode_) {
        case LayoutMode::Expanded: next = LayoutMode::Compact; break;
        case LayoutMode::Compact: next = LayoutMode::Mini; break;
        case LayoutMode::Mini: next = LayoutMode::Expanded; break;
    }
    ApplyPreferredMode(next, true);
    KickAnimation();
}

// ---------------------------------------------------------------------------
// Animation
// ---------------------------------------------------------------------------

void App::KickAnimation() {
    if (notifyHwnd_ == nullptr) {
        return;
    }
    if (!animTimerRunning_) {
        lastAnimTick_ = std::chrono::steady_clock::now();
        SetTimer(notifyHwnd_, kAnimTimerId, kAnimIntervalMs, nullptr);
        animTimerRunning_ = true;
    }
}

void App::StopAnimTimer() {
    if (animTimerRunning_ && notifyHwnd_ != nullptr) {
        KillTimer(notifyHwnd_, kAnimTimerId);
    }
    animTimerRunning_ = false;
}

void App::SnapVisuals() {
    modeMix_ = modeTargetMix_;
    modeTween_.Snap(modeTargetMix_);
    chevronRotation_ = effectiveMode_ == LayoutMode::Mini ? 180.0f : 0.0f;
    chevronTween_.Snap(chevronRotation_);
    trackFade_.Snap(1.0f);
    trackFadeValue_ = 1.0f;
    panelHover_ = panelHoverTarget_ ? 1.0f : 0.0f;
    playPulse_ = 0.0f;
}

bool App::StepAnimations(float dt) {
    const bool animations = AnimationsEnabled();
    const float speed = animations ? static_cast<float>(settings_.animationSpeed) : 0.0f;
    const float dtAnim = dt * speed;
    bool active = false;

    if (animations) {
        if (modeTween_.Active()) {
            modeTween_.Update(dtAnim);
            active = true;
        }
        modeMix_ = modeTween_.value;

        if (chevronTween_.Active()) {
            chevronTween_.Update(dtAnim);
            active = true;
        }
        chevronRotation_ = chevronTween_.value;

        if (trackFade_.Active()) {
            trackFade_.Update(dtAnim);
            active = true;
        }
        trackFadeValue_ = trackFade_.value;

        const float panelTarget = panelHoverTarget_ ? 1.0f : 0.0f;
        panelHover_ = anim::Damp(panelHover_, panelTarget, 16.0f, dtAnim);
        if (std::fabs(panelHover_ - panelTarget) < 0.002f) {
            panelHover_ = panelTarget;
        } else {
            active = true;
        }

        if (playPulse_ > 0.0f) {
            playPulse_ = std::max(0.0f, playPulse_ - dt * 2.7f);
            active = true;
        }
    } else {
        SnapVisuals();
    }

    const bool hasTrack = track_.hasTrack;
    const bool prevEnabled = hasTrack && track_.canPrev;
    const bool nextEnabled = hasTrack && track_.canNext;
    const bool pressing = leftDown_ && hoverButton_ == pressedButton_;

    if (prevAnim_.Update(dt, hoverButton_ == 0, pressing && pressedButton_ == 0, prevEnabled, animations)) active = true;
    if (playAnim_.Update(dt, hoverButton_ == 1, pressing && pressedButton_ == 1, true, animations)) active = true;
    if (nextAnim_.Update(dt, hoverButton_ == 2, pressing && pressedButton_ == 2, nextEnabled, animations)) active = true;
    if (chevronAnim_.Update(dt, hoverButton_ == 3, pressing && pressedButton_ == 3, true, animations)) active = true;

    // The visualizer is only drawn in the Expanded layout: freeze it while it
    // is collapsed away so the render timer can stop (TZ 10.5 / 17.1).
    const bool waveRunning = settings_.showWaveform && ui::WeightsFromMix(modeMix_).expanded > 0.5f;
    if (waveform_.Update(dt, hasTrack, track_.isPlaying, waveRunning, animations, speed)) active = true;
    if (animations && renderer_.Animating()) active = true;

    return active;
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

float App::CurrentWidthDip() const {
    return ui::WidthFromWeights(ui::WeightsFromMix(modeMix_), static_cast<float>(settings_.expandedWidth));
}

ui::Layout App::CurrentLayout() const {
    return ui::ComputeLayout(CurrentWidthDip(), heightDip_, ui::WeightsFromMix(modeMix_), static_cast<float>(settings_.expandedWidth),
                             settings_.showWaveform);
}

void App::ReleaseDib() {
    if (memDc_ != nullptr) {
        if (oldBitmap_ != nullptr) {
            SelectObject(memDc_, oldBitmap_);
        }
        if (dib_ != nullptr) {
            DeleteObject(dib_);
        }
        DeleteDC(memDc_);
    }
    memDc_ = nullptr;
    dib_ = nullptr;
    oldBitmap_ = nullptr;
    dibBits_ = nullptr;
    dibWidth_ = 0;
    dibHeight_ = 0;
}

void App::StartDib(int width, int height) {
    if (memDc_ != nullptr && dib_ != nullptr && dibWidth_ == width && dibHeight_ == height) {
        return;
    }
    ReleaseDib();

    memDc_ = CreateCompatibleDC(nullptr);
    if (memDc_ == nullptr) {
        return;
    }
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    dib_ = CreateDIBSection(memDc_, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib_ == nullptr || bits == nullptr) {
        ReleaseDib();
        return;
    }
    oldBitmap_ = SelectObject(memDc_, dib_);
    dibBits_ = bits;
    dibWidth_ = width;
    dibHeight_ = height;
}

void App::RenderNow(float dtAnim) {
    if (hwnd_ == nullptr || !visible_) {
        return;
    }

    const ui::ModeWeights weights = ui::WeightsFromMix(modeMix_);
    RenderFrame frame{};
    frame.widthDip = ui::WidthFromWeights(weights, static_cast<float>(settings_.expandedWidth));
    frame.heightDip = heightDip_;
    frame.scale = DipScale();
    frame.weights = weights;
    frame.expandedWidthDip = static_cast<float>(settings_.expandedWidth);
    frame.showWaveform = settings_.showWaveform;
    frame.palette = &palette_;
    frame.panelHover = panelHover_;
    frame.prevAnim = prevAnim_;
    frame.playAnim = playAnim_;
    frame.nextAnim = nextAnim_;
    frame.chevronAnim = chevronAnim_;
    frame.chevronRotation = chevronRotation_;
    frame.waveform = &waveform_;
    frame.hasTrack = track_.hasTrack;
    frame.isPlaying = track_.isPlaying;
    frame.canPrev = track_.canPrev;
    frame.canNext = track_.canNext;
    frame.title = track_.title;
    frame.artist = track_.artist;
    frame.oldTitle = oldTitle_;
    frame.oldArtist = oldArtist_;
    frame.trackFade = trackFadeValue_;
    frame.playPulse = playPulse_;
    frame.showProgress = settings_.showProgress;
    frame.progress = CurrentProgress();
    frame.dt = AnimationsEnabled() ? dtAnim : 0.0f;
    frame.animate = AnimationsEnabled();

    if (!renderer_.Render(frame)) {
        return;
    }

    const int pixelWidth = static_cast<int>(renderer_.PixelWidth());
    const int pixelHeight = static_cast<int>(renderer_.PixelHeight());
    if (pixelWidth <= 0 || pixelHeight <= 0) {
        return;
    }
    StartDib(pixelWidth, pixelHeight);
    if (memDc_ == nullptr || dibBits_ == nullptr) {
        return;
    }

    const size_t rowBytes = static_cast<size_t>(pixelWidth) * 4u;
    const uint8_t* source = renderer_.Pixels();
    const size_t sourceStride = renderer_.PixelStride();
    uint8_t* destination = static_cast<uint8_t*>(dibBits_);
    if (sourceStride == rowBytes) {
        std::memcpy(destination, source, rowBytes * static_cast<size_t>(pixelHeight));
    } else {
        for (int y = 0; y < pixelHeight; ++y) {
            std::memcpy(destination + static_cast<size_t>(y) * rowBytes, source + static_cast<size_t>(y) * sourceStride,
                        rowBytes);
        }
    }

    POINT destinationPoint{anchorRightPx_ - pixelWidth, topPx_};
    if (HWND parent = GetParent(hwnd_)) {
        // A layered child window takes its bitmap destination in the parent's
        // client coordinates; a top-level popup uses screen coordinates.
        MapWindowPoints(HWND_DESKTOP, parent, &destinationPoint, 1);
    }
    SIZE size{pixelWidth, pixelHeight};
    POINT sourcePoint{0, 0};
    BLENDFUNCTION blend{};
    blend.BlendOp = AC_SRC_OVER;
    blend.BlendFlags = 0;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;

    if (!UpdateLayeredWindow(hwnd_, nullptr, &destinationPoint, &size, memDc_, &sourcePoint, 0, &blend, ULW_ALPHA)) {
        if (!loggedUpdateError_) {
            loggedUpdateError_ = true;
            Log::Error(L"UpdateLayeredWindow failed: " + util::FormatWin32Error(GetLastError()));
        }
        return;
    }

    lastPixelWidth_ = pixelWidth;
    lastPixelHeight_ = pixelHeight;
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

int App::HitButton(float dipX, float dipY) const {
    const ui::Layout layout = CurrentLayout();
    auto inside = [&](const D2D1_RECT_F& r) {
        return dipX >= r.left - 2.0f && dipX <= r.right + 2.0f && dipY >= r.top - 2.0f && dipY <= r.bottom + 2.0f;
    };
    if (inside(layout.chevronButton)) return 3;
    if (inside(layout.playButton)) return 1;
    if (layout.prevNextAlpha > 0.5f) {
        if (inside(layout.nextButton)) return 2;
        if (inside(layout.prevButton)) return 0;
    }
    return -1;
}

bool App::HitClickableRegion(float dipX, float dipY) const {
    const ui::Layout layout = CurrentLayout();
    auto inside = [&](const D2D1_RECT_F& r) {
        return dipX >= r.left && dipX <= r.right && dipY >= r.top && dipY <= r.bottom;
    };
    if (inside(layout.cover)) {
        return true;
    }
    if (layout.prevNextAlpha > 0.5f) {
        if (inside(layout.textClip)) {
            return true;
        }
        if (layout.extrasAlpha > 0.5f && layout.extrasClip.right > layout.extrasClip.left + 1.0f &&
            inside(layout.extrasClip)) {
            return true;
        }
    }
    return false;
}

void App::UpdateHoverFromPoint(int x, int y) {
    const float scale = DipScale();
    const float widthDip = CurrentWidthDip();
    const int windowWidth = static_cast<int>(std::lround(widthDip * scale));
    const bool insideWindow = x >= 0 && y >= 0 && x < windowWidth && y < heightPx_;
    const float dipX = static_cast<float>(x) / scale;
    const float dipY = static_cast<float>(y) / scale;

    int button = -1;
    bool clickable = false;
    bool textHover = false;
    if (insideWindow) {
        button = HitButton(dipX, dipY);
        clickable = button < 0 && HitClickableRegion(dipX, dipY);

        // The tooltip is only offered over a title/artist that is actually
        // ellipsized in the current layout.
        if (button < 0 && !leftDown_) {
            const ui::Layout layout = CurrentLayout();
            const D2D1_RECT_F text = layout.textClip;
            if (layout.textAlpha > 0.5f && dipX >= text.left && dipX <= text.right && dipY >= text.top &&
                dipY <= text.bottom) {
                const std::wstring idleTitle = kIdleTitleText;
                const std::wstring idleArtist = kIdleArtistText;
                const std::wstring& title = track_.hasTrack ? track_.title : idleTitle;
                const std::wstring& artist = track_.hasTrack ? track_.artist : idleArtist;
                const float available = text.right - text.left;
                textHover = renderer_.IsTextTruncated(title, artist, available);
            }
        }
    }

    const bool changed = button != hoverButton_ || clickable != hoverClickable_ || insideWindow != panelHoverTarget_;
    hoverButton_ = button;
    hoverClickable_ = clickable;
    panelHoverTarget_ = insideWindow;
    if (changed) {
        KickAnimation();
    }

    if (textHover != textHover_ && hwnd_ != nullptr) {
        textHover_ = textHover;
        if (textHover_) {
            SetTimer(hwnd_, kTooltipTimerId, kTooltipDelayMs, nullptr);
        } else {
            KillTimer(hwnd_, kTooltipTimerId);
            HideTooltip();
        }
    }
}

void App::OnMouseMove(int x, int y) {
    if (!mouseTracking_) {
        TRACKMOUSEEVENT tme{};
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = hwnd_;
        TrackMouseEvent(&tme);
        mouseTracking_ = true;
    }
    UpdateHoverFromPoint(x, y);
}

void App::OnMouseLeave() {
    UpdateHoverFromPoint(-100000, -100000);
}

void App::OnLButtonDown(int x, int y) {
    leftDown_ = true;
    HideTooltip();
    SetCapture(hwnd_);
    UpdateHoverFromPoint(x, y);
    pressedButton_ = hoverButton_;
    pressedClickable_ = hoverClickable_;
    KickAnimation();
}

void App::OnLButtonUp(int x, int y) {
    if (!leftDown_) {
        return;
    }
    leftDown_ = false;
    if (GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    const int pressedButton = pressedButton_;
    const bool pressedClickable = pressedClickable_;
    pressedButton_ = -1;
    pressedClickable_ = false;

    UpdateHoverFromPoint(x, y);
    const int releasedButton = hoverButton_;
    const bool releasedClickable = hoverClickable_;

    if (pressedButton >= 0 && releasedButton == pressedButton) {
        PerformButton(pressedButton);
    } else if (pressedButton < 0 && pressedClickable && releasedClickable) {
        if (!demo_ && !idlePreview_) {
            launcher::OpenOrActivateYandexMusic();
        }
    }
    KickAnimation();
}

void App::OnRButtonUp(int /*x*/, int /*y*/) {
    if (leftDown_) {
        leftDown_ = false;
        if (GetCapture() == hwnd_) {
            ReleaseCapture();
        }
        pressedButton_ = -1;
        pressedClickable_ = false;
    }
    POINT point{};
    GetCursorPos(&point);
    ShowContextMenu(point);
}

void App::OnMButtonUp(int /*x*/, int /*y*/) {
    // Optional middle-click Play/Pause (TZ 13 / 20).
    if (!settings_.middleClickPlayPause || leftDown_) {
        return;
    }
    TogglePlayback();
}

void App::OnCaptureChanged() {
    if (leftDown_) {
        leftDown_ = false;
        pressedButton_ = -1;
        pressedClickable_ = false;
        POINT point{};
        GetCursorPos(&point);
        ScreenToClient(hwnd_, &point);
        UpdateHoverFromPoint(point.x, point.y);
        KickAnimation();
    }
}

void App::TogglePlayback() {
    if (demo_) {
        DemoTogglePlay();
        return;
    }
    if (track_.hasTrack) {
        if (media_) {
            media_->SendCommand(PlayerCommand::TogglePlayPause);
        }
        playPulse_ = 1.0f;
        KickAnimation();
    } else if (!idlePreview_) {
        // No track yet: Play starts the music app.
        launcher::OpenOrActivateYandexMusic();
    }
}

void App::SkipTrack(int delta) {
    if (!track_.hasTrack) {
        return;
    }
    if (delta < 0 && !track_.canPrev) {
        return;
    }
    if (delta > 0 && !track_.canNext) {
        return;
    }
    if (demo_) {
        DemoSkip(delta);
        return;
    }
    if (media_) {
        media_->SendCommand(delta < 0 ? PlayerCommand::Previous : PlayerCommand::Next);
    }
}

void App::PerformButton(int button) {
    switch (button) {
        case 0:  // previous
            SkipTrack(-1);
            break;
        case 1:  // play / pause
            TogglePlayback();
            break;
        case 2:  // next
            SkipTrack(+1);
            break;
        case 3:  // chevron
            CycleMode();
            break;
        default:
            break;
    }

    // The layout may have changed (collapse/expand) while the cursor stayed
    // put, so refresh hover against the new geometry.
    POINT cursor{};
    if (GetCursorPos(&cursor)) {
        ScreenToClient(hwnd_, &cursor);
        UpdateHoverFromPoint(cursor.x, cursor.y);
    }
}

// ---------------------------------------------------------------------------
// Media snapshots
// ---------------------------------------------------------------------------

void App::ApplyMediaSnapshot(const MediaSnapshot& snapshot) {
    const auto now = std::chrono::steady_clock::now();
    TrackState next = snapshot.track;
    sessions_ = snapshot.sessions;

    const bool hadTrack = track_.hasTrack;
    const bool newTrack = !hadTrack || next.title != track_.title || next.artist != track_.artist ||
                          next.sessionId != track_.sessionId;
    const bool wasPlaying = track_.isPlaying;
    const bool artworkChanged = newTrack || next.artworkRevision != track_.artworkRevision ||
                                next.artwork != track_.artwork;

    if (newTrack) {
        if (hadTrack && next.hasTrack) {
            oldTitle_ = track_.title;
            oldArtist_ = track_.artist;
        } else {
            oldTitle_.clear();
            oldArtist_.clear();
        }
        if (next.hasTrack && AnimationsEnabled()) {
            trackFade_.Snap(0.0f);
            trackFade_.To(1.0f, 0.18f);
            trackFadeValue_ = 0.0f;
        } else {
            trackFade_.Snap(1.0f);
            trackFadeValue_ = 1.0f;
        }
    }

    // Pausing: bake the extrapolated playback position so the progress line
    // stays where it was instead of jumping back to the worker's sample.
    if (hadTrack && track_.hasTimeline && wasPlaying && next.hasTrack && next.hasTimeline && !next.isPlaying &&
        next.sessionId == track_.sessionId) {
        const double baked = ExtrapolatedTimelinePosition(now);
        next.timelinePosition = std::clamp(baked, next.timelineStart, next.timelineEnd);
    }

    track_ = next;
    timelineStamp_ = now;  // snapshot positions are anchored at arrival time
    if (track_.isPlaying != wasPlaying) {
        playPulse_ = 1.0f;
    }
    if (newTrack && track_.hasTrack) {
        playPulse_ = 1.0f;
    }

    if (artworkChanged) {
        renderer_.SetArtwork(track_.artwork, AnimationsEnabled());
    }

    // Idle Icon behaviour collapses to Mini while there is no track and
    // restores the user's preferred density as soon as a track appears.
    UpdateIdleIconMode();
    if (hadTrack != track_.hasTrack) {
        UpdateTaskbar(false);
    }
    // The track text can change while the pointer rests on it: re-evaluate
    // truncation (which may start or end the tooltip) and refresh its text.
    if (textHover_ || tooltipShown_) {
        POINT cursor{};
        if (GetCursorPos(&cursor)) {
            ScreenToClient(hwnd_, &cursor);
            UpdateHoverFromPoint(cursor.x, cursor.y);
        }
        if (textHover_ && tooltipShown_) {
            UpdateTooltip();
        }
    }
    KickAnimation();
}

double App::ExtrapolatedTimelinePosition(std::chrono::steady_clock::time_point now) const {
    if (!track_.hasTimeline) {
        return 0.0;
    }
    double position = track_.timelinePosition;
    if (track_.isPlaying) {
        position += std::chrono::duration<double>(now - timelineStamp_).count();
    }
    return std::clamp(position, track_.timelineStart, std::max(track_.timelineStart, track_.timelineEnd));
}

float App::CurrentProgress() const {
    if (!track_.hasTimeline) {
        return -1.0f;
    }
    const double span = track_.timelineEnd - track_.timelineStart;
    if (span <= 0.5) {
        return -1.0f;
    }
    const double position = ExtrapolatedTimelinePosition(std::chrono::steady_clock::now()) - track_.timelineStart;
    return static_cast<float>(std::clamp(position / span, 0.0, 1.0));
}

// ---------------------------------------------------------------------------
// Tooltip
// ---------------------------------------------------------------------------

void App::CreateTooltip() {
    if (tooltip_ != nullptr || hwnd_ == nullptr) {
        return;
    }
    // Owner is the hidden top-level notify window: the visible widget is a
    // child of the taskbar, and a child window cannot own a popup.
    HWND tooltipOwner = notifyHwnd_ != nullptr ? notifyHwnd_ : hwnd_;
    tooltip_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, TOOLTIPS_CLASSW, nullptr,
                               WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP | TTS_NOANIMATE | TTS_NOFADE, CW_USEDEFAULT,
                               CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, tooltipOwner, nullptr, instance_, nullptr);
    if (tooltip_ == nullptr) {
        Log::Error(L"CreateWindowExW(tooltip) failed: " + util::FormatWin32Error(GetLastError()));
        return;
    }
    SendMessageW(tooltip_, TTM_SETMAXTIPWIDTH, 0, 460);
    TOOLINFOW info = MakeToolInfo(L"");
    SendMessageW(tooltip_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
}

void App::DestroyTooltip() {
    if (tooltip_ != nullptr) {
        DestroyWindow(tooltip_);
        tooltip_ = nullptr;
    }
    tooltipShown_ = false;
    textHover_ = false;
}

TOOLINFOW App::MakeToolInfo(const wchar_t* text) const {
    TOOLINFOW info{};
    info.cbSize = sizeof(info);
    info.uFlags = TTF_TRACK | TTF_ABSOLUTE | TTF_IDISHWND;
    info.hwnd = hwnd_;
    info.uId = reinterpret_cast<UINT_PTR>(hwnd_);
    info.lpszText = const_cast<LPWSTR>(text);
    return info;
}

void App::HideTooltip() {
    if (tooltip_ != nullptr && tooltipShown_) {
        TOOLINFOW info = MakeToolInfo(L"");
        SendMessageW(tooltip_, TTM_TRACKACTIVATE, FALSE, reinterpret_cast<LPARAM>(&info));
    }
    tooltipShown_ = false;
}

void App::UpdateTooltip() {
    if (tooltip_ == nullptr || hwnd_ == nullptr || !visible_ || !textHover_ || leftDown_) {
        HideTooltip();
        return;
    }
    const ui::Layout layout = CurrentLayout();
    const float available = layout.textClip.right - layout.textClip.left;
    const std::wstring idleTitle = kIdleTitleText;
    const std::wstring idleArtist = kIdleArtistText;
    const std::wstring& title = track_.hasTrack ? track_.title : idleTitle;
    const std::wstring& artist = track_.hasTrack ? track_.artist : idleArtist;
    if (layout.textAlpha < 0.5f || !renderer_.IsTextTruncated(title, artist, available)) {
        HideTooltip();
        return;
    }

    std::wstring text = title;
    if (!artist.empty()) {
        if (!text.empty()) {
            text += L"\n";
        }
        text += artist;
    }
    if (text.empty()) {
        HideTooltip();
        return;
    }

    tooltipText_ = text;
    TOOLINFOW info = MakeToolInfo(tooltipText_.c_str());
    SendMessageW(tooltip_, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&info));

    int tipWidth = 260;
    int tipHeight = 44;
    if (tooltipShown_) {
        RECT tipRect{};
        if (GetWindowRect(tooltip_, &tipRect)) {
            tipWidth = static_cast<int>(std::max(1L, tipRect.right - tipRect.left));
            tipHeight = static_cast<int>(std::max(1L, tipRect.bottom - tipRect.top));
        }
    }

    // Centre the bubble over the text block, just above the taskbar; clamp it
    // to the monitor work area and fall back to below the widget if there is
    // no room above.
    auto computePosition = [&](int w, int h, int& x, int& y) {
        const int pixelWidth = lastPixelWidth_ > 0 ? lastPixelWidth_ : static_cast<int>(std::lround(CurrentWidthDip() * DipScale()));
        const int widgetLeft = anchorRightPx_ - pixelWidth;
        const int textCenter = static_cast<int>(std::lround((layout.textClip.left + layout.textClip.right) * 0.5f * DipScale()));
        x = widgetLeft + textCenter - w / 2;
        y = topPx_ - h - 6;

        RECT work{};
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor)) {
            work = monitor.rcWork;
        } else {
            work = RECT{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        }
        if (y < work.top + 4) {
            y = topPx_ + heightPx_ + 6;
        }
        x = std::clamp(x, static_cast<int>(work.left) + 4,
                       std::max(static_cast<int>(work.left) + 4, static_cast<int>(work.right) - w - 4));
        y = std::clamp(y, static_cast<int>(work.top) + 4,
                       std::max(static_cast<int>(work.top) + 4, static_cast<int>(work.bottom) - h - 4));
    };

    int x = 0;
    int y = 0;
    computePosition(tipWidth, tipHeight, x, y);
    SendMessageW(tooltip_, TTM_TRACKPOSITION, 0, MAKELPARAM(x, y));
    if (!tooltipShown_) {
        SendMessageW(tooltip_, TTM_TRACKACTIVATE, TRUE, reinterpret_cast<LPARAM>(&info));
        tooltipShown_ = true;
        // Measure the real bubble once it has been laid out, then re-anchor it.
        RECT tipRect{};
        if (GetWindowRect(tooltip_, &tipRect)) {
            computePosition(static_cast<int>(std::max(1L, tipRect.right - tipRect.left)),
                            static_cast<int>(std::max(1L, tipRect.bottom - tipRect.top)), x, y);
            SendMessageW(tooltip_, TTM_TRACKPOSITION, 0, MAKELPARAM(x, y));
        }
    }
}

// ---------------------------------------------------------------------------
// Settings / theme / tray
// ---------------------------------------------------------------------------

void App::RefreshPalette() {
    palette_ = ResolvePalette(settings_, systemLight_, systemAccent_);
}

void App::RefreshSystemAnimations() {
    BOOL enabled = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0)) {
        systemAnimations_ = enabled != FALSE;  // Reduce Motion (Settings > Accessibility > Visual effects)
    }
}

void App::UpdateIdleIconMode() {
    const bool should = !demo_ && !track_.hasTrack && settings_.idleBehavior == IdleBehavior::Icon;
    if (should && !idleIconMode_) {
        idleIconMode_ = true;
        savedPreferredMode_ = preferredMode_;
        savedAutoLayout_ = autoLayout_;
        preferredMode_ = LayoutMode::Mini;
        autoLayout_ = false;
    } else if (!should && idleIconMode_) {
        idleIconMode_ = false;
        preferredMode_ = savedPreferredMode_;
        autoLayout_ = savedAutoLayout_;
    }
}

void App::RecordSettingsStamp() {
    settingsStamp_.clear();
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (GetFileAttributesExW(settingsPath_.c_str(), GetFileExInfoStandard, &data)) {
        wchar_t buffer[64];
        swprintf_s(buffer, L"%08lX%08lX:%llu", data.ftLastWriteTime.dwLowDateTime, data.ftLastWriteTime.dwHighDateTime,
                   (static_cast<unsigned long long>(data.nFileSizeHigh) << 32) | data.nFileSizeLow);
        settingsStamp_ = buffer;
    }
}

void App::SaveSettings() {
    std::string error;
    if (!settings_.Save(settingsPath_, &error)) {
        Log::Error(L"Settings save failed: " + util::Utf8ToWide(error));
        return;
    }
    RecordSettingsStamp();
}

void App::CheckSettingsFile() {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(settingsPath_.c_str(), GetFileExInfoStandard, &data)) {
        return;
    }
    wchar_t buffer[64];
    swprintf_s(buffer, L"%08lX%08lX:%llu", data.ftLastWriteTime.dwLowDateTime, data.ftLastWriteTime.dwHighDateTime,
               (static_cast<unsigned long long>(data.nFileSizeHigh) << 32) | data.nFileSizeLow);
    const std::wstring stamp = buffer;
    if (stamp != settingsStamp_) {
        ReloadSettingsFromDisk();
    }
}

void App::ReloadSettingsFromDisk() {
    std::string error;
    const Settings loaded = Settings::Load(settingsPath_, nullptr, &error);
    RecordSettingsStamp();
    if (!error.empty()) {
        Log::Error(L"Settings reload failed: " + util::Utf8ToWide(error));
        return;
    }
    Log::Info(L"Settings reloaded from disk");

    const bool trayWas = settings_.trayIcon;
    settings_ = loaded;
    preferredMode_ = settings_.layout;
    autoLayout_ = settings_.autoLayout;
    idleIconMode_ = false;
    UpdateIdleIconMode();
    RefreshPalette();
    if (media_) {
        media_->SetPreferredSession(util::Utf8ToWide(settings_.session));
    }

    if (settings_.trayIcon != trayWas) {
        if (settings_.trayIcon) {
            AddTrayIcon();
        } else {
            RemoveTrayIcon();
        }
    }

    userHidden_ = false;
    UpdateTaskbar(true);

    // Geometry or track visibility may have changed: drop the tooltip and
    // re-arm it if the pointer is still resting on truncated text.
    if (textHover_ || tooltipShown_) {
        KillTimer(hwnd_, kTooltipTimerId);
        textHover_ = false;
        HideTooltip();
        POINT cursor{};
        if (GetCursorPos(&cursor)) {
            ScreenToClient(hwnd_, &cursor);
            UpdateHoverFromPoint(cursor.x, cursor.y);
        }
    }
    KickAnimation();
}

void App::AddTrayIcon() {
    if (notifyHwnd_ == nullptr || trayAdded_ || !settings_.trayIcon) {
        return;
    }
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = notifyHwnd_;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = msgTray_;
    nid.hIcon = trayIcon_ != nullptr ? trayIcon_ : LoadIconW(nullptr, IDI_APPLICATION);
    wcsncpy_s(nid.szTip, kTrayTooltip, _TRUNCATE);
    if (Shell_NotifyIconW(NIM_ADD, &nid)) {
        trayAdded_ = true;
    } else {
        Log::Error(L"Shell_NotifyIconW(NIM_ADD) failed");
    }
}

void App::RemoveTrayIcon() {
    if (!trayAdded_ || notifyHwnd_ == nullptr) {
        trayAdded_ = false;
        return;
    }
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = notifyHwnd_;
    nid.uID = kTrayIconId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    trayAdded_ = false;
}

void App::OnTrayCallback(WPARAM /*wParam*/, LPARAM lParam) {
    switch (LOWORD(lParam)) {
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU: {
            POINT point{};
            GetCursorPos(&point);
            ShowContextMenu(point);
            break;
        }
        default:
            break;
    }
}

void App::ShowContextMenu(POINT screenPoint) {
    if (hwnd_ == nullptr) {
        return;
    }
    if (textHover_ || tooltipShown_) {
        textHover_ = false;
        KillTimer(hwnd_, kTooltipTimerId);
        HideTooltip();
    }
    HMENU menu = CreatePopupMenu();
    if (menu == nullptr) {
        return;
    }

    // Playback commands (TZ 13.1): shown only when a track is available;
    // Previous/Next are greyed out when the session does not support them.
    if (track_.hasTrack) {
        AppendMenuW(menu, MF_STRING, kMenuTogglePlay, track_.isPlaying ? L"Пауза" : L"Воспроизвести");
        AppendMenuW(menu, MF_STRING | (track_.canPrev ? 0u : MF_GRAYED), kMenuPrev, L"Предыдущий трек");
        AppendMenuW(menu, MF_STRING | (track_.canNext ? 0u : MF_GRAYED), kMenuNext, L"Следующий трек");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }

    // Select media source: Auto or one of the live GSMTC sessions.
    if (media_) {
        HMENU sourceMenu = CreatePopupMenu();
        if (sourceMenu != nullptr) {
            AppendMenuW(sourceMenu, MF_STRING, kMenuSessionAuto, L"Авто");
            if (settings_.session == "auto") {
                CheckMenuRadioItem(sourceMenu, kMenuSessionAuto, kMenuSessionAuto, kMenuSessionAuto, MF_BYCOMMAND);
            }
            int index = 0;
            for (const MediaSessionInfo& session : sessions_) {
                if (index >= static_cast<int>(kMenuSessionMax)) {
                    break;
                }
                std::wstring label = session.name;
                if (session.playing) {
                    label += L"  \u2022";
                }
                // Escape menu mnemonics in app names.
                std::wstring escaped;
                escaped.reserve(label.size());
                for (const wchar_t ch : label) {
                    if (ch == L'&') {
                        escaped += L"&&";
                    } else {
                        escaped += ch;
                    }
                }
                const UINT id = kMenuSessionBase + static_cast<UINT>(index);
                AppendMenuW(sourceMenu, MF_STRING, id, escaped.c_str());
                if (settings_.session == util::WideToUtf8(session.id)) {
                    CheckMenuRadioItem(sourceMenu, id, id, id, MF_BYCOMMAND);
                }
                ++index;
            }
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sourceMenu), L"Источник");
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }

    HMENU modeMenu = CreatePopupMenu();
    if (modeMenu != nullptr) {
        AppendMenuW(modeMenu, MF_STRING, kMenuAuto, L"Авто");
        AppendMenuW(modeMenu, MF_STRING, kMenuExpanded, L"Развёрнутый");
        AppendMenuW(modeMenu, MF_STRING, kMenuCompact, L"Компактный");
        AppendMenuW(modeMenu, MF_STRING, kMenuMini, L"Мини");
        const bool autoActive = autoLayout_ || (idleIconMode_ && savedAutoLayout_);
        if (autoActive) {
            CheckMenuRadioItem(modeMenu, kMenuAuto, kMenuAuto, kMenuAuto, MF_BYCOMMAND);
        } else {
            CheckMenuRadioItem(modeMenu, kMenuExpanded, kMenuMini, kMenuExpanded + static_cast<UINT>(preferredMode_), MF_BYCOMMAND);
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(modeMenu), L"Режим");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuOpenMusic, L"Открыть Яндекс Музыку");
    AppendMenuW(menu, MF_STRING, kMenuOpenSettings, L"Настройки");
    AppendMenuW(menu, MF_STRING, kMenuAutostart, L"Автозагрузка");
    if (autostart::IsEnabled()) {
        CheckMenuItem(menu, kMenuAutostart, MF_BYCOMMAND | MF_CHECKED);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuToggleVisible, visible_ ? L"Скрыть виджет" : L"Показать виджет");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuExit, L"Выход");
    SetMenuDefaultItem(menu, kMenuOpenMusic, FALSE);

    // The menu is owned by the hidden top-level notify window: the widget
    // itself is a WS_CHILD of the taskbar and cannot own a popup menu.
    HWND menuOwner = notifyHwnd_ != nullptr ? notifyHwnd_ : hwnd_;
    SetForegroundWindow(menuOwner);
    const UINT command = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, screenPoint.x, screenPoint.y, 0,
                                        menuOwner, nullptr);
    PostMessageW(menuOwner, WM_NULL, 0, 0);
    DestroyMenu(menu);

    if (command != 0) {
        HandleMenuCommand(command);
    }
}

void App::HandleMenuCommand(UINT command) {
    switch (command) {
        case kMenuAuto:
            ApplyAutoLayout(true);
            break;
        case kMenuExpanded:
            ApplyPreferredMode(LayoutMode::Expanded, true);
            break;
        case kMenuCompact:
            ApplyPreferredMode(LayoutMode::Compact, true);
            break;
        case kMenuMini:
            ApplyPreferredMode(LayoutMode::Mini, true);
            break;
        case kMenuTogglePlay:
            TogglePlayback();
            break;
        case kMenuPrev:
            SkipTrack(-1);
            break;
        case kMenuNext:
            SkipTrack(+1);
            break;
        case kMenuSessionAuto:
            settings_.session = "auto";
            if (media_) {
                media_->SetPreferredSession(util::Utf8ToWide(settings_.session));
            }
            SaveSettings();
            break;
        case kMenuOpenMusic:
            if (!demo_ && !idlePreview_) {
                launcher::OpenOrActivateYandexMusic();
            }
            break;
        case kMenuOpenSettings:
            OpenSettingsFile();
            break;
        case kMenuAutostart:
            autostart::SetEnabled(!autostart::IsEnabled());
            break;
        case kMenuToggleVisible:
            userHidden_ = !userHidden_;
            if (userHidden_) {
                HideWidget();
            } else {
                UpdateTaskbar(true);
            }
            break;
        case kMenuExit:
            if (hwnd_ != nullptr) {
                PostMessageW(hwnd_, WM_CLOSE, 0, 0);
            } else {
                PostQuitMessage(0);
            }
            break;
        default:
            if (command >= kMenuSessionBase && command < kMenuSessionBase + kMenuSessionMax) {
                const size_t index = static_cast<size_t>(command - kMenuSessionBase);
                if (index < sessions_.size()) {
                    settings_.session = util::WideToUtf8(sessions_[index].id);
                    if (media_) {
                        media_->SetPreferredSession(util::Utf8ToWide(settings_.session));
                    }
                    SaveSettings();
                }
            }
            break;
    }
}

void App::OpenSettingsFile() {
    const std::wstring params = L"\"" + settingsPath_.wstring() + L"\"";
    HINSTANCE result = ShellExecuteW(hwnd_, L"open", L"notepad.exe", params.c_str(), nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(result) <= 32) {
        result = ShellExecuteW(hwnd_, L"open", settingsPath_.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(result) <= 32) {
            Log::Error(L"Could not open settings file");
        }
    }
}

// ---------------------------------------------------------------------------
// Demo mode
// ---------------------------------------------------------------------------

bool App::LoadAssetFile(const wchar_t* fileName, std::vector<uint8_t>* out) const {
    if (out == nullptr) {
        return false;
    }
    out->clear();
    std::vector<std::filesystem::path> directories;
    const auto exeDir = util::GetExecutableDirectory();
    if (!exeDir.empty()) {
        directories.push_back(exeDir / L"assets");
        directories.push_back(exeDir.parent_path() / L"assets");
        directories.push_back(exeDir.parent_path().parent_path() / L"assets");
        directories.push_back(exeDir.parent_path().parent_path().parent_path() / L"assets");
    }
    std::error_code ec;
    const auto cwd = std::filesystem::current_path(ec);
    if (!ec) {
        directories.push_back(cwd / L"assets");
        directories.push_back(cwd);
    }

    for (const auto& dir : directories) {
        const auto candidate = dir / fileName;
        std::ifstream file(candidate, std::ios::binary | std::ios::ate);
        if (!file.is_open()) {
            continue;
        }
        const std::streamoff size = file.tellg();
        if (size <= 0 || size > 16 * 1024 * 1024) {
            continue;
        }
        file.seekg(0, std::ios::beg);
        out->resize(static_cast<size_t>(size));
        if (file.read(reinterpret_cast<char*>(out->data()), size)) {
            Log::Info(L"Demo artwork loaded: " + candidate.wstring());
            return true;
        }
        out->clear();
    }
    Log::Error(L"Demo artwork not found: " + std::wstring(fileName));
    return false;
}

void App::InitDemo() {
    demoArtwork_.assign(kDemoTrackCount, nullptr);
    for (int i = 0; i < kDemoTrackCount; ++i) {
        std::vector<uint8_t> bytes;
        if (LoadAssetFile(kDemoTracks[i].file, &bytes)) {
            demoArtwork_[static_cast<size_t>(i)] = DecodeArtworkBytes(bytes);
        }
    }
    demoIndex_ = 0;
    track_ = TrackState{};
    track_.hasTrack = true;
    track_.isPlaying = true;
    track_.canPrev = true;
    track_.canNext = true;
    track_.title = kDemoTracks[0].title;
    track_.artist = kDemoTracks[0].artist;
    track_.artworkRevision = 1;
    track_.artwork = demoArtwork_[0];
    // Synthetic timeline so the progress line can be previewed in demo mode.
    track_.hasTimeline = true;
    track_.timelineStart = 0.0;
    track_.timelineEnd = kDemoTracks[0].durationSec;
    track_.timelinePosition = kDemoTracks[0].positionSec;
    timelineStamp_ = std::chrono::steady_clock::now();
    renderer_.SetArtwork(track_.artwork, false);
}

void App::DemoTogglePlay() {
    const auto now = std::chrono::steady_clock::now();
    if (track_.isPlaying) {
        // Pausing: freeze the currently extrapolated position.
        track_.timelinePosition = ExtrapolatedTimelinePosition(now);
    }
    timelineStamp_ = now;
    track_.isPlaying = !track_.isPlaying;
    playPulse_ = 1.0f;
    KickAnimation();
}

void App::DemoSkip(int delta) {
    demoIndex_ = (demoIndex_ + delta + kDemoTrackCount) % kDemoTrackCount;
    oldTitle_ = track_.title;
    oldArtist_ = track_.artist;
    track_.title = kDemoTracks[demoIndex_].title;
    track_.artist = kDemoTracks[demoIndex_].artist;
    track_.timelineStart = 0.0;
    track_.timelineEnd = kDemoTracks[demoIndex_].durationSec;
    track_.timelinePosition = kDemoTracks[demoIndex_].positionSec;
    timelineStamp_ = std::chrono::steady_clock::now();
    ++track_.artworkRevision;
    track_.artwork = demoArtwork_[static_cast<size_t>(demoIndex_)];
    if (AnimationsEnabled()) {
        trackFade_.Snap(0.0f);
        trackFade_.To(1.0f, 0.18f);
        trackFadeValue_ = 0.0f;
    } else {
        trackFade_.Snap(1.0f);
        trackFadeValue_ = 1.0f;
    }
    playPulse_ = 1.0f;
    renderer_.SetArtwork(track_.artwork, AnimationsEnabled());
    KickAnimation();
}
