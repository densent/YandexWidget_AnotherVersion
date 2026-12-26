#include "Log.h"

#include "Util.h"

#include <windows.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <mutex>

namespace Log {
namespace {

std::mutex g_mutex;
std::wstring g_path;
bool g_enabled = false;

std::wstring Timestamp() {
    const auto now = std::chrono::system_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
    const std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
    localtime_s(&local, &time);
    wchar_t buffer[64];
    swprintf_s(buffer, L"%04d-%02d-%02d %02d:%02d:%02d.%03d", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour,
               local.tm_min, local.tm_sec, static_cast<int>(ms.count()));
    return buffer;
}

void WriteLine(std::wstring_view message) {
    const std::wstring line = L"[" + Timestamp() + L"] [" + std::to_wstring(GetCurrentThreadId()) + L"] " + std::wstring(message) + L"\r\n";
    OutputDebugStringW(line.c_str());

    std::lock_guard lock(g_mutex);
    if (!g_enabled || g_path.empty()) {
        return;
    }
    const std::string utf8 = util::WideToUtf8(line);
    HANDLE file = CreateFileW(g_path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                              nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    DWORD written = 0;
    WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
    CloseHandle(file);
}

}  // namespace

void Init(const std::wstring& filePath) {
    std::lock_guard lock(g_mutex);
    g_path = filePath;
    g_enabled = !filePath.empty();
    if (g_enabled) {
        std::error_code ec;
        const auto parent = std::filesystem::path(filePath).parent_path();
        if (!parent.empty()) {
            std::filesystem::create_directories(parent, ec);
        }
        HANDLE file = CreateFileW(g_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                                  nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            CloseHandle(file);
        }
    }
}

void Shutdown() {
    std::lock_guard lock(g_mutex);
    g_enabled = false;
}

bool Enabled() {
    std::lock_guard lock(g_mutex);
    return g_enabled;
}

std::wstring FilePath() {
    std::lock_guard lock(g_mutex);
    return g_path;
}

void Info(std::wstring_view message) {
    WriteLine(message);
}

void Info(const wchar_t* message) {
    if (message != nullptr) {
        WriteLine(message);
    }
}

void Error(std::wstring_view message) {
    WriteLine(L"ERROR: " + std::wstring(message));
}

}  // namespace Log
