#pragma once

#include <windows.h>
#include <shlobj.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace util {

std::wstring Utf8ToWide(std::string_view text);
std::string WideToUtf8(std::wstring_view text);
std::wstring ToLower(std::wstring text);
std::wstring Trim(std::wstring_view text);
bool StartsWithInsensitive(std::wstring_view text, std::wstring_view prefix);
bool ContainsInsensitive(std::wstring_view text, std::wstring_view needle);

std::wstring GetEnv(const wchar_t* name);
std::filesystem::path GetKnownFolderPath(REFKNOWNFOLDERID id);
std::filesystem::path GetExecutablePath();
std::filesystem::path GetExecutableDirectory();
std::filesystem::path GetDefaultSettingsPath();
std::filesystem::path GetLocalDataDirectory();
bool EnsureParentDirectory(const std::filesystem::path& file);

std::wstring FormatHresult(HRESULT hr);
std::wstring FormatWin32Error(DWORD error);

template <typename T>
constexpr T Clamp(T value, T low, T high) {
    return value < low ? low : (value > high ? high : value);
}

}  // namespace util
