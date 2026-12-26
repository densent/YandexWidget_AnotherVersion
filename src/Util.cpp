#include "Util.h"

#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>
#include <cwctype>
#include <vector>

namespace util {

std::wstring Utf8ToWide(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) {
        return {};
    }
    std::wstring result(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
    return result;
}

std::string WideToUtf8(std::wstring_view text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return {};
    }
    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}

std::wstring ToLower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return text;
}

std::wstring Trim(std::wstring_view text) {
    size_t begin = 0;
    while (begin < text.size() && std::iswspace(text[begin])) {
        ++begin;
    }
    size_t end = text.size();
    while (end > begin && std::iswspace(text[end - 1])) {
        --end;
    }
    return std::wstring(text.substr(begin, end - begin));
}

bool StartsWithInsensitive(std::wstring_view text, std::wstring_view prefix) {
    if (text.size() < prefix.size()) {
        return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::towlower(text[i]) != std::towlower(prefix[i])) {
            return false;
        }
    }
    return true;
}

bool ContainsInsensitive(std::wstring_view text, std::wstring_view needle) {
    if (needle.empty()) {
        return true;
    }
    if (text.size() < needle.size()) {
        return false;
    }
    for (size_t i = 0; i + needle.size() <= text.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (std::towlower(text[i + j]) != std::towlower(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

std::wstring GetEnv(const wchar_t* name) {
    const DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) {
        return {};
    }
    std::wstring value(needed, L'\0');
    const DWORD written = GetEnvironmentVariableW(name, value.data(), needed);
    value.resize(written);
    return value;
}

std::filesystem::path GetKnownFolderPath(REFKNOWNFOLDERID id) {
    PWSTR raw = nullptr;
    if (FAILED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &raw)) || raw == nullptr) {
        return {};
    }
    std::filesystem::path result(raw);
    CoTaskMemFree(raw);
    return result;
}

std::filesystem::path GetExecutablePath() {
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            return {};
        }
        if (length < buffer.size() - 1) {
            buffer.resize(length);
            break;
        }
        buffer.resize(buffer.size() * 2);
    }
    return std::filesystem::path(buffer);
}

std::filesystem::path GetExecutableDirectory() {
    const auto path = GetExecutablePath();
    return path.empty() ? std::filesystem::path{} : path.parent_path();
}

std::filesystem::path GetDefaultSettingsPath() {
    auto base = GetKnownFolderPath(FOLDERID_RoamingAppData);
    if (base.empty()) {
        const std::wstring appData = GetEnv(L"APPDATA");
        if (!appData.empty()) {
            base = appData;
        }
    }
    return base / L"YandexWidget" / L"settings.json";
}

std::filesystem::path GetLocalDataDirectory() {
    auto base = GetKnownFolderPath(FOLDERID_LocalAppData);
    if (base.empty()) {
        const std::wstring local = GetEnv(L"LOCALAPPDATA");
        if (!local.empty()) {
            base = local;
        }
    }
    return base / L"YandexWidget";
}

bool EnsureParentDirectory(const std::filesystem::path& file) {
    std::error_code ec;
    const auto parent = file.parent_path();
    if (parent.empty()) {
        return true;
    }
    if (std::filesystem::exists(parent, ec)) {
        return true;
    }
    std::filesystem::create_directories(parent, ec);
    return !ec;
}

std::wstring FormatHresult(HRESULT hr) {
    wchar_t buffer[32];
    swprintf_s(buffer, L"0x%08X", static_cast<unsigned int>(hr));
    return buffer;
}

std::wstring FormatWin32Error(DWORD error) {
    wchar_t buffer[32];
    swprintf_s(buffer, L"%lu", static_cast<unsigned long>(error));
    return buffer;
}

}  // namespace util
