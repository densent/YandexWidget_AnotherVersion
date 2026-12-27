cmake_minimum_required(VERSION 3.24)

project(YandexWidget LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Single-config generators drop the exe in build/bin, multi-config ones in
# build/bin/<Config>.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
foreach(_config Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER "${_config}" _config_upper)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${_config_upper} "${CMAKE_BINARY_DIR}/bin/${_config}")
endforeach()

# ---------------------------------------------------------------------------
# C++/WinRT projection headers from the Windows SDK are not part of the
# default INCLUDE path, so locate <SDK>/Include/<version>/cppwinrt explicitly.
# ---------------------------------------------------------------------------
set(CPPWINRT_INCLUDE_DIR "")
if(DEFINED ENV{WindowsSdkDir} AND DEFINED ENV{WindowsSDKVersion})
    file(TO_CMAKE_PATH "$ENV{WindowsSdkDir}" _sdk_dir)
    string(REGEX REPLACE "[\\\\/]+$" "" _sdk_dir "${_sdk_dir}")
    string(REGEX REPLACE "[\\\\/]+$" "" _sdk_ver "$ENV{WindowsSDKVersion}")
    if(EXISTS "${_sdk_dir}/Include/${_sdk_ver}/cppwinrt/winrt/base.h")
        set(CPPWINRT_INCLUDE_DIR "${_sdk_dir}/Include/${_sdk_ver}/cppwinrt")
    endif()
endif()
if(NOT CPPWINRT_INCLUDE_DIR)
    file(GLOB _cppwinrt_dirs LIST_DIRECTORIES true
        "C:/Program Files (x86)/Windows Kits/10/Include/*/cppwinrt"
        "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/Include/*/cppwinrt")
    set(_cppwinrt_valid "")
    foreach(_dir IN LISTS _cppwinrt_dirs)
        if(EXISTS "${_dir}/winrt/base.h")
            list(APPEND _cppwinrt_valid "${_dir}")
        endif()
    endforeach()
    if(_cppwinrt_valid)
        list(SORT _cppwinrt_valid)
        list(GET _cppwinrt_valid -1 CPPWINRT_INCLUDE_DIR)
    endif()
endif()
if(NOT CPPWINRT_INCLUDE_DIR)
    message(FATAL_ERROR "C++/WinRT headers (cppwinrt/winrt/base.h) were not found in the Windows SDK")
endif()
message(STATUS "Using C++/WinRT headers from: ${CPPWINRT_INCLUDE_DIR}")

set(WIDGET_SOURCES
    src/main.cpp
    src/App.cpp
    src/Animation.cpp
    src/Artwork.cpp
    src/Json.cpp
    src/Layout.cpp
    src/Log.cpp
    src/MediaService.cpp
    src/Renderer.cpp
    src/Settings.cpp
    src/Taskbar.cpp
    src/Theme.cpp
    src/Util.cpp
    app.rc
)

add_executable(YandexWidget WIN32 ${WIDGET_SOURCES})

target_include_directories(YandexWidget PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CPPWINRT_INCLUDE_DIR}"
)

target_compile_definitions(YandexWidget PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

target_compile_options(YandexWidget PRIVATE
    /utf-8
    /W4
    /permissive-
    /Zc:__cplusplus
    /EHsc
)

target_link_libraries(YandexWidget PRIVATE
    windowsapp
    ole32
    oleaut32
    uuid
    user32
    gdi32
    shell32
    shlwapi
    advapi32
    d2d1
    dwrite
    windowscodecs
    dwmapi
    uiautomationcore
    comctl32
)

# app.rc embeds app.manifest as resource 1; stop the linker from generating a
# second manifest with the same id.
target_link_options(YandexWidget PRIVATE /MANIFEST:NO)

set_target_properties(YandexWidget PROPERTIES
    OUTPUT_NAME "YandexWidget"
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

# Demo covers are loaded at runtime relative to the executable.
add_custom_command(TARGET YandexWidget POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "$<TARGET_FILE_DIR:YandexWidget>/assets"
    COMMENT "Copying assets next to YandexWidget.exe"
)
