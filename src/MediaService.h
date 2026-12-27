#pragma once

#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Artwork.h"

struct TrackState {
    bool hasTrack = false;
    bool isPlaying = false;
    bool canPrev = false;
    bool canNext = false;
    std::wstring title;
    std::wstring artist;
    std::wstring album;
    std::wstring sessionId;  // SourceAppUserModelId of the active session
    // Timeline as reported by GSMTC (seconds). timelinePosition is the
    // position at the moment the snapshot was produced.
    bool hasTimeline = false;
    double timelineStart = 0.0;
    double timelineEnd = 0.0;
    double timelinePosition = 0.0;
    uint64_t artworkRevision = 0;
    // Decoded on the GSMTC worker thread (never on the UI thread). Null when
    // the track has no usable artwork -> the placeholder tile is drawn.
    std::shared_ptr<const ArtworkImage> artwork;
};

struct MediaSessionInfo {
    std::wstring id;    // SourceAppUserModelId
    std::wstring name;  // friendly display name
    bool playing = false;
    bool selected = false;
};

struct MediaSnapshot {
    TrackState track;
    bool yandexSession = false;
    std::vector<MediaSessionInfo> sessions;
};

enum class PlayerCommand {
    TogglePlayPause,
    Next,
    Previous,
};

// Background GSMTC (Global System Media Transport Controls) client built on
// C++/WinRT. It enumerates all media sessions, applies the selection policy
// ("auto" or a specific SourceAppUserModelId), polls the chosen session,
// downloads and decodes cover art on the worker thread (with a bounded
// in-memory cache) and posts MediaSnapshot* to the widget window (the receiver
// owns it).
class MediaService {
public:
    MediaService(HWND notifyWindow, UINT notifyMessage);
    ~MediaService();

    MediaService(const MediaService&) = delete;
    MediaService& operator=(const MediaService&) = delete;

    void Start();
    void Stop();
    void SendCommand(PlayerCommand command);
    // "auto" or a SourceAppUserModelId; can be called while the worker runs.
    void SetPreferredSession(std::wstring sessionId);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
