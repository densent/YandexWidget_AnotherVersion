#pragma once

#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct TrackState {
    bool hasTrack = false;
    bool isPlaying = false;
    bool canPrev = false;
    bool canNext = false;
    std::wstring title;
    std::wstring artist;
    std::wstring album;
    uint64_t artworkRevision = 0;
    std::shared_ptr<const std::vector<uint8_t>> artworkBytes;
};

struct MediaSnapshot {
    TrackState track;
    bool yandexSession = false;
};

enum class PlayerCommand {
    TogglePlayPause,
    Next,
    Previous,
};

// Background GSMTC (Global System Media Transport Controls) client built on
// C++/WinRT. It polls the Yandex Music session, downloads cover art once per
// track and posts MediaSnapshot* to the widget window (the receiver owns it).
class MediaService {
public:
    MediaService(HWND notifyWindow, UINT notifyMessage);
    ~MediaService();

    MediaService(const MediaService&) = delete;
    MediaService& operator=(const MediaService&) = delete;

    void Start();
    void Stop();
    void SendCommand(PlayerCommand command);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
