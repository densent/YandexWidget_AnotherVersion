#pragma once

#include <string>
#include <string_view>

namespace Log {

// Enables file logging. An empty path disables the file while keeping
// OutputDebugString output available for debugger sessions.
void Init(const std::wstring& filePath);
void Shutdown();
bool Enabled();
std::wstring FilePath();

void Info(std::wstring_view message);
void Info(const wchar_t* message);
void Error(std::wstring_view message);

}  // namespace Log
