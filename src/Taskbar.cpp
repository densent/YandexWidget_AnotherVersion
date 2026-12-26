#include "Taskbar.h"

#include "Log.h"
#include "Util.h"

#include <objbase.h>

#include <UIAutomation.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"YandexWidget";
constexpr wchar_t kYandex[] = L"\u042f\u043d\u0434\u0435\u043a\u0441";  // Яндекс
constexpr wchar_t kMusic[] = L"\u041c\u0443\u0437\u044b\u043a\u0430";  // Музыка

bool SameRect(const RECT& a, const RECT& b) {
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}

bool QueryOccupancyWithUia(IUIAutomation* automation, HWND shell, const RECT& taskbar, int& lastAppRight, int& trayLeft) {
    if (automation == nullptr) {
        return false;
    }
    ComPtr<IUIAutomationElement> root;
    if (FAILED(automation->ElementFromHandle(shell, &root)) || !root) {
        return false;
    }
    ComPtr<IUIAutomationCondition> condition;
    if (FAILED(automation->CreateTrueCondition(&condition)) || !condition) {
        return false;
    }
    ComPtr<IUIAutomationElementArray> elements;
    if (FAILED(root->FindAll(TreeScope_Descendants, condition.Get(), &elements)) || !elements) {
        return false;
    }
    int length = 0;
    if (FAILED(elements->get_Length(&length)) || length <= 0) {
        return false;
    }

    int maxAppRight = INT_MIN;
    int minTrayLeft = INT_MAX;
    int appButtons = 0;
    int trayButtons = 0;

    for (int i = 0; i < length; ++i) {
        ComPtr<IUIAutomationElement> element;
        if (FAILED(elements->GetElement(i, &element)) || !element) {
            continue;
        }
        CONTROLTYPEID controlType = 0;
        if (FAILED(element->get_CurrentControlType(&controlType)) || controlType != UIA_ButtonControlTypeId) {
            continue;
        }
        RECT rect{};
        if (FAILED(element->get_CurrentBoundingRectangle(&rect))) {
            continue;
        }
        if (rect.right <= rect.left || rect.bottom <= rect.top) {
            continue;
        }
        if (rect.top < taskbar.top - 2 || rect.bottom > taskbar.bottom + 2) {
            continue;
        }
        if (rect.right < taskbar.left || rect.left > taskbar.right) {
            continue;
        }

        BSTR automationId = nullptr;
        bool isTray = false;
        if (SUCCEEDED(element->get_CurrentAutomationId(&automationId)) && automationId != nullptr) {
            isTray = wcscmp(automationId, L"SystemTrayIcon") == 0;
            SysFreeString(automationId);
        }

        if (isTray) {
            ++trayButtons;
            minTrayLeft = std::min(minTrayLeft, static_cast<int>(rect.left));
        } else {
            ++appButtons;
            maxAppRight = std::max(maxAppRight, static_cast<int>(rect.right));
        }
    }

    if (appButtons == 0 || trayButtons == 0 || minTrayLeft <= maxAppRight) {
        return false;
    }
    lastAppRight = maxAppRight;
    trayLeft = minTrayLeft;
    return true;
}

// ---------------------------------------------------------------------------
// Yandex Music launcher
// ---------------------------------------------------------------------------

bool IsMusicProcessName(const std::wstring& name) {
    const std::wstring lower = util::ToLower(name);
    if (lower.empty() || lower.find(L"widget") != std::wstring::npos) {
        return false;
    }
    if (lower.find(L"yandex") != std::wstring::npos && lower.find(L"music") != std::wstring::npos) {
        return true;
    }
    return lower.find(kYandex) != std::wstring::npos && lower.find(kMusic) != std::wstring::npos;
}

std::vector<DWORD> GetMusicProcessIds() {
    std::vector<DWORD> pids;
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return pids;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (IsMusicProcessName(entry.szExeFile)) {
                pids.push_back(entry.th32ProcessID);
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return pids;
}

struct WindowSearch {
    const std::vector<DWORD>* pids = nullptr;
    HWND best = nullptr;
    long long bestScore = LLONG_MIN;
};

BOOL CALLBACK EnumMusicWindows(HWND hwnd, LPARAM lParam) {
    auto* search = reinterpret_cast<WindowSearch*>(lParam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (std::find(search->pids->begin(), search->pids->end(), pid) == search->pids->end()) {
        return TRUE;
    }

    wchar_t className[128]{};
    const int classLength = GetClassNameW(hwnd, className, static_cast<int>(std::size(className)));
    if (classLength <= 0 || wcsncmp(className, L"Chrome_WidgetWin_1", 18) != 0) {
        return TRUE;
    }

    const bool visible = IsWindowVisible(hwnd) != FALSE;
    const int titleLength = GetWindowTextLengthW(hwnd);
    if (!visible && titleLength <= 0) {
        return TRUE;
    }

    RECT rect{};
    long long area = 0;
    if (GetWindowRect(hwnd, &rect)) {
        area = static_cast<long long>(std::max<LONG>(0, rect.right - rect.left)) *
               static_cast<long long>(std::max<LONG>(0, rect.bottom - rect.top));
    }
    long long score = area;
    if (titleLength > 0) score += 1'000'000'000LL;
    if (visible) score += 4'000'000'000LL;
    if (score > search->bestScore) {
        search->bestScore = score;
        search->best = hwnd;
    }
    return TRUE;
}

HWND FindMusicMainWindow(const std::vector<DWORD>& pids) {
    if (pids.empty()) {
        return nullptr;
    }
    WindowSearch search{};
    search.pids = &pids;
    EnumWindows(EnumMusicWindows, reinterpret_cast<LPARAM>(&search));
    return search.best;
}

void ActivateMusicWindow(HWND hwnd) {
    if (hwnd == nullptr) {
        return;
    }
    if (IsIconic(hwnd)) {
        ShowWindow(hwnd, SW_RESTORE);
    } else {
        ShowWindow(hwnd, SW_SHOW);
    }
    // The widget never takes foreground, so tap Alt to let SetForegroundWindow
    // hand focus to Yandex Music (same trick as a taskbar button click).
    keybd_event(VK_MENU, 0, 0, 0);
    keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
    SetForegroundWindow(hwnd);
    SwitchToThisWindow(hwnd, TRUE);
}

std::filesystem::path FindMusicExecutable() {
    std::error_code ec;
    std::filesystem::path base;
    const auto local = util::GetKnownFolderPath(FOLDERID_LocalAppData);
    if (!local.empty()) {
        base = local / L"Programs" / L"YandexMusic";
    }
    if (!base.empty() && std::filesystem::exists(base, ec)) {
        std::filesystem::path best;
        uintmax_t bestSize = 0;
        for (const auto& entry : std::filesystem::directory_iterator(base, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            const std::wstring name = util::ToLower(entry.path().filename().wstring());
            if (entry.path().extension() != L".exe") continue;
            if (name.find(L"uninstall") != std::wstring::npos) continue;
            const uintmax_t size = entry.file_size(ec);
            if (size > bestSize) {
                bestSize = size;
                best = entry.path();
            }
        }
        if (!best.empty()) {
            return best;
        }
        for (const wchar_t* name : {L"Yandex Music.exe", L"\u042f\u043d\u0434\u0435\u043a\u0441 \u041c\u0443\u0437\u044b\u043a\u0430.exe"}) {
            const auto candidate = base / name;
            if (std::filesystem::exists(candidate, ec)) {
                return candidate;
            }
        }
    }

    const auto roaming = util::GetKnownFolderPath(FOLDERID_RoamingAppData);
    if (!roaming.empty()) {
        const auto shortcut = roaming / L"Microsoft" / L"Windows" / L"Start Menu" / L"Programs" /
                              L"\u042f\u043d\u0434\u0435\u043a\u0441 \u041c\u0443\u0437\u044b\u043a\u0430.lnk";
        if (std::filesystem::exists(shortcut, ec)) {
            return shortcut;
        }
    }
    return {};
}

void LaunchMusic() {
    const auto executable = FindMusicExecutable();
    if (!executable.empty()) {
        Log::Info(L"Launching Yandex Music: " + executable.wstring());
        const HINSTANCE result = ShellExecuteW(nullptr, L"open", executable.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(result) > 32) {
            return;
        }
    }
    Log::Info(L"Launching Yandex Music via shell:AppsFolder");
    const HINSTANCE result = ShellExecuteW(nullptr, L"open", L"explorer.exe", L"shell:AppsFolder\\ru.yandex.desktop.music", nullptr, SW_HIDE);
    if (reinterpret_cast<INT_PTR>(result) <= 32) {
        Log::Error(L"Could not launch Yandex Music");
    }
}

std::wstring QueryRegistryString(HKEY root, const wchar_t* subkey, const wchar_t* valueName) {
    DWORD type = 0;
    DWORD bytes = 0;
    if (RegGetValueW(root, subkey, valueName, RRF_RT_REG_SZ, &type, nullptr, &bytes) != ERROR_SUCCESS || bytes == 0) {
        return {};
    }
    std::wstring value(bytes / sizeof(wchar_t), L'\0');
    if (RegGetValueW(root, subkey, valueName, RRF_RT_REG_SZ, &type, value.data(), &bytes) != ERROR_SUCCESS) {
        return {};
    }
    while (!value.empty() && value.back() == L'\0') {
        value.pop_back();
    }
    return value;
}

}  // namespace

// ---------------------------------------------------------------------------
// OccupancyMonitor
// ---------------------------------------------------------------------------

struct OccupancyMonitor::Impl {
    std::thread thread;
    mutable std::mutex mutex;
    std::condition_variable wake;
    bool stop = false;

    bool valid = false;
    HWND shell = nullptr;
    RECT taskbar{};
    int lastAppRight = 0;
    int trayLeft = 0;

    void Run() {
        const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ComPtr<IUIAutomation> automation;
        const HRESULT createResult = CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation));
        if (FAILED(createResult)) {
            Log::Error(L"UIAutomation unavailable: " + util::FormatHresult(createResult));
            automation.Reset();
        }

        using clock = std::chrono::steady_clock;
        auto lastQuery = clock::now() - std::chrono::seconds(10);
        HWND queriedShell = nullptr;
        RECT queriedRect{};

        for (;;) {
            {
                std::unique_lock lock(mutex);
                if (wake.wait_for(lock, std::chrono::milliseconds(300), [this] { return stop; })) {
                    break;
                }
            }

            HWND shellWindow = FindWindowW(L"Shell_TrayWnd", nullptr);
            RECT rect{};
            const bool rectOk = shellWindow != nullptr && IsWindowVisible(shellWindow) && GetWindowRect(shellWindow, &rect);
            (void)comResult;
            if (!rectOk || !automation) {
                std::lock_guard lock(mutex);
                valid = false;
                continue;
            }

            const auto now = clock::now();
            const bool changed = shellWindow != queriedShell || !SameRect(rect, queriedRect);
            if (!changed && now - lastQuery < std::chrono::milliseconds(2500)) {
                continue;
            }
            lastQuery = now;
            queriedShell = shellWindow;
            queriedRect = rect;

            int appRight = 0;
            int trayLeftPx = 0;
            const bool ok = QueryOccupancyWithUia(automation.Get(), shellWindow, rect, appRight, trayLeftPx);
            {
                std::lock_guard lock(mutex);
                valid = ok;
                shell = shellWindow;
                taskbar = rect;
                lastAppRight = appRight;
                trayLeft = trayLeftPx;
            }
            if (!ok) {
                Log::Info(L"UIA occupancy query failed; using taskbar fallback");
            }
        }

        automation.Reset();
        if (SUCCEEDED(comResult)) {
            CoUninitialize();
        }
    }
};

OccupancyMonitor::OccupancyMonitor() : impl_(std::make_unique<Impl>()) {}

OccupancyMonitor::~OccupancyMonitor() {
    Stop();
}

void OccupancyMonitor::Start() {
    if (impl_->thread.joinable()) {
        return;
    }
    impl_->stop = false;
    impl_->thread = std::thread([impl = impl_.get()] { impl->Run(); });
}

void OccupancyMonitor::Stop() {
    {
        std::lock_guard lock(impl_->mutex);
        impl_->stop = true;
    }
    impl_->wake.notify_all();
    if (impl_->thread.joinable()) {
        impl_->thread.join();
    }
}

bool OccupancyMonitor::Get(HWND shell, const RECT& taskbar, int& lastAppRight, int& trayLeft) const {
    std::lock_guard lock(impl_->mutex);
    if (!impl_->valid || impl_->shell != shell || !SameRect(impl_->taskbar, taskbar)) {
        return false;
    }
    lastAppRight = impl_->lastAppRight;
    trayLeft = impl_->trayLeft;
    return lastAppRight < trayLeft;
}

// ---------------------------------------------------------------------------
// Taskbar query
// ---------------------------------------------------------------------------

bool QueryTaskbar(OccupancyMonitor* occupancy, TaskbarInfo& info) {
    info = TaskbarInfo{};
    HWND shell = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (shell == nullptr || !IsWindowVisible(shell)) {
        return false;
    }
    RECT rect{};
    if (!GetWindowRect(shell, &rect)) {
        return false;
    }
    info.shell = shell;
    info.rect = rect;
    info.valid = true;
    info.horizontal = (rect.right - rect.left) > (rect.bottom - rect.top);
    if (!info.horizontal) {
        return true;
    }

    APPBARDATA appBar{};
    appBar.cbSize = sizeof(appBar);
    const UINT_PTR state = SHAppBarMessage(ABM_GETSTATE, &appBar);
    info.autoHide = (state & ABS_AUTOHIDE) != 0;

    info.quiet = false;
    QUERY_USER_NOTIFICATION_STATE notificationState = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED(SHQueryUserNotificationState(&notificationState))) {
        info.quiet = notificationState == QUNS_BUSY || notificationState == QUNS_RUNNING_D3D_FULL_SCREEN ||
                     notificationState == QUNS_PRESENTATION_MODE;
    }

    UINT dpi = GetDpiForWindow(shell);
    if (dpi == 0) {
        dpi = 96;
    }
    info.dpi = std::clamp<UINT>(dpi, 72, 480);
    info.scale = static_cast<float>(info.dpi) / 96.0f;

    int fallbackTrayLeft = rect.right - static_cast<int>(180.0f * info.scale);
    if (HWND tray = FindWindowExW(shell, nullptr, L"TrayNotifyWnd", nullptr); tray != nullptr) {
        RECT trayRect{};
        if (GetWindowRect(tray, &trayRect) && trayRect.left > rect.left && trayRect.left < rect.right) {
            fallbackTrayLeft = trayRect.left;
        }
    }

    int lastAppRight = rect.left;
    int trayLeft = fallbackTrayLeft;
    info.occupancyFromUia = occupancy != nullptr && occupancy->Get(shell, rect, lastAppRight, trayLeft);
    if (!info.occupancyFromUia) {
        lastAppRight = rect.left;
        trayLeft = fallbackTrayLeft;
    }
    info.lastAppRight = std::clamp(lastAppRight, static_cast<int>(rect.left), static_cast<int>(rect.right));
    info.trayLeft = std::clamp(trayLeft, static_cast<int>(rect.left) + 1, static_cast<int>(rect.right));
    return true;
}

bool IsSystemLightTheme() {
    DWORD value = 0;
    DWORD bytes = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"SystemUsesLightTheme",
                     RRF_RT_REG_DWORD, nullptr, &value, &bytes) == ERROR_SUCCESS) {
        return value != 0;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Launcher
// ---------------------------------------------------------------------------

namespace launcher {

bool IsYandexMusicRunning() {
    return !GetMusicProcessIds().empty();
}

void OpenOrActivateYandexMusic() {
    const std::vector<DWORD> pids = GetMusicProcessIds();
    if (!pids.empty()) {
        if (HWND window = FindMusicMainWindow(pids); window != nullptr) {
            Log::Info(L"Activating Yandex Music window");
            ActivateMusicWindow(window);
            return;
        }
    }
    LaunchMusic();
}

}  // namespace launcher

// ---------------------------------------------------------------------------
// Autostart
// ---------------------------------------------------------------------------

namespace autostart {

bool IsEnabled() {
    return !QueryRegistryString(HKEY_CURRENT_USER, kRunKey, kRunValue).empty();
}

void SetEnabled(bool enabled) {
    if (enabled) {
        const std::wstring exe = util::GetExecutablePath().wstring();
        const std::wstring command = L"\"" + exe + L"\"";
        const LONG result = RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, REG_SZ, command.c_str(),
                                            static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
        if (result != ERROR_SUCCESS) {
            Log::Error(L"Autostart enable failed: " + util::FormatWin32Error(static_cast<DWORD>(result)));
        }
    } else {
        const LONG result = RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, kRunValue);
        if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) {
            Log::Error(L"Autostart disable failed: " + util::FormatWin32Error(static_cast<DWORD>(result)));
        }
    }
}

}  // namespace autostart
