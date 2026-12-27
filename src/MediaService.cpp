#include "MediaService.h"

#include "Log.h"
#include "Util.h"

// C++/WinRT projection headers shipped with the Windows SDK.
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/base.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace {

using namespace winrt::Windows::Media::Control;

constexpr wchar_t kYandexPackageId[] = L"ru.yandex.desktop.music";
constexpr uint64_t kMaxArtworkBytes = 12ull * 1024ull * 1024ull;
constexpr wchar_t kAutoSession[] = L"auto";

std::wstring HstringToWstring(const winrt::hstring& value) {
    return std::wstring(value.c_str(), value.size());
}

std::wstring CleanText(const winrt::hstring& value) {
    return util::Trim(HstringToWstring(value));
}

bool IsYandexSource(const std::wstring& sourceId) {
    if (sourceId.empty()) {
        return false;
    }
    const std::wstring lower = util::ToLower(sourceId);
    return lower == kYandexPackageId || (lower.find(L"yandex") != std::wstring::npos && lower.find(L"music") != std::wstring::npos);
}

// Friendly name for the "Select media source" menu. Yandex Music keeps its
// localized name; other apps use the last AUMID segment without ".exe".
std::wstring FriendlySessionName(const std::wstring& id) {
    if (IsYandexSource(id)) {
        return L"\u042f\u043d\u0434\u0435\u043a\u0441 \u041c\u0443\u0437\u044b\u043a\u0430";
    }
    std::wstring name = id;
    const size_t separator = name.find_last_of(L"!\\/");
    if (separator != std::wstring::npos && separator + 1 < name.size()) {
        name = name.substr(separator + 1);
    }
    if (name.size() > 4 && util::ToLower(name.substr(name.size() - 4)) == L".exe") {
        name.resize(name.size() - 4);
    }
    if (name.size() > 6 && util::ToLower(name.substr(name.size() - 6)) == L".win32") {
        name.resize(name.size() - 6);
    }
    if (name.empty()) {
        name = id;
    }
    return name;
}

std::vector<uint8_t> ReadThumbnailBytes(const GlobalSystemMediaTransportControlsSessionMediaProperties& media) {
    try {
        const auto thumbnail = media.Thumbnail();
        if (!thumbnail) {
            return {};
        }
        auto stream = thumbnail.OpenReadAsync().get();
        if (!stream) {
            return {};
        }
        const uint64_t size = stream.Size();
        if (size == 0 || size > kMaxArtworkBytes) {
            return {};
        }
        winrt::Windows::Storage::Streams::DataReader reader(stream.GetInputStreamAt(0));
        reader.LoadAsync(static_cast<uint32_t>(size)).get();
        const uint32_t available = reader.UnconsumedBufferLength();
        if (available == 0) {
            return {};
        }
        std::vector<uint8_t> bytes(available);
        reader.ReadBytes(winrt::array_view<uint8_t>(bytes.data(), bytes.data() + bytes.size()));
        return bytes;
    } catch (const winrt::hresult_error& error) {
        Log::Error(L"GSMTC artwork read failed: " + util::FormatHresult(error.code()));
        return {};
    } catch (...) {
        Log::Error(L"GSMTC artwork read failed: unknown error");
        return {};
    }
}

int Quantize(double value, double scale) {
    return static_cast<int>(std::llround(value * scale));
}

bool SameTrack(const TrackState& a, const TrackState& b) {
    if (a.hasTrack != b.hasTrack || a.title != b.title || a.artist != b.artist || a.album != b.album ||
        a.isPlaying != b.isPlaying || a.canPrev != b.canPrev || a.canNext != b.canNext || a.sessionId != b.sessionId ||
        a.artworkRevision != b.artworkRevision || a.hasTimeline != b.hasTimeline) {
        return false;
    }
    if (!a.hasTimeline) {
        return true;
    }
    return Quantize(a.timelineStart, 10.0) == Quantize(b.timelineStart, 10.0) &&
           Quantize(a.timelineEnd, 10.0) == Quantize(b.timelineEnd, 10.0) &&
           Quantize(a.timelinePosition, 4.0) == Quantize(b.timelinePosition, 4.0);
}

bool SameSessions(const std::vector<MediaSessionInfo>& a, const std::vector<MediaSessionInfo>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].id != b[i].id || a[i].name != b[i].name || a[i].playing != b[i].playing || a[i].selected != b[i].selected) {
            return false;
        }
    }
    return true;
}

struct SessionEntry {
    GlobalSystemMediaTransportControlsSession session{nullptr};
    std::wstring id;
    std::wstring name;
    bool playing = false;
};

// Auto policy: a playing session wins over a paused one; within the same
// playback state Yandex Music has priority, otherwise enumeration order.
int PickSession(const std::vector<SessionEntry>& sessions, const std::wstring& preferred) {
    if (sessions.empty()) {
        return -1;
    }
    if (!preferred.empty() && preferred != kAutoSession) {
        for (size_t i = 0; i < sessions.size(); ++i) {
            if (sessions[i].id == preferred) {
                return static_cast<int>(i);
            }
        }
    }
    int best = -1;
    int bestScore = -1;
    for (size_t i = 0; i < sessions.size(); ++i) {
        const int score = (sessions[i].playing ? 100 : 0) + (IsYandexSource(sessions[i].id) ? 50 : 0);
        if (score > bestScore) {
            bestScore = score;
            best = static_cast<int>(i);
        }
    }
    return best;
}

}  // namespace

struct MediaService::Impl {
    HWND notifyWindow = nullptr;
    UINT notifyMessage = 0;

    std::thread thread;
    HANDLE wakeEvent = nullptr;
    std::mutex commandMutex;
    std::vector<PlayerCommand> commands;
    std::wstring preferredSession = kAutoSession;  // guarded by commandMutex
    std::atomic<bool> stopRequested{false};

    // Worker-thread state.
    GlobalSystemMediaTransportControlsSessionManager manager{nullptr};
    bool managerUnavailable = false;
    std::wstring lastError;

    // Bounded in-memory cache of decoded artwork (FIFO eviction). Keyed by the
    // track identity so replaying or re-selecting a session does not download
    // or decode the cover again. A null value records "this track has no
    // usable artwork" to avoid hammering the player's thumbnail stream.
    std::wstring artworkKey;
    std::shared_ptr<const ArtworkImage> artwork;
    uint64_t artworkRevision = 0;
    std::unordered_map<std::wstring, std::shared_ptr<const ArtworkImage>> artworkCache;
    std::deque<std::wstring> artworkCacheOrder;
    static constexpr size_t kArtworkCacheLimit = 24;

    std::shared_ptr<const ArtworkImage> LoadArtwork(const std::wstring& key,
                                                    const GlobalSystemMediaTransportControlsSessionMediaProperties& media) {
        if (const auto it = artworkCache.find(key); it != artworkCache.end()) {
            return it->second;
        }
        std::shared_ptr<const ArtworkImage> decoded;
        const std::vector<uint8_t> bytes = ReadThumbnailBytes(media);
        if (!bytes.empty()) {
            decoded = DecodeArtworkBytes(bytes);
            if (!decoded) {
                Log::Info(L"Artwork bytes could not be decoded; using placeholder");
            }
        }
        while (artworkCacheOrder.size() >= kArtworkCacheLimit) {
            artworkCache.erase(artworkCacheOrder.front());
            artworkCacheOrder.pop_front();
        }
        artworkCacheOrder.push_back(key);
        artworkCache.emplace(key, decoded);
        return decoded;
    }

    TrackState lastGood{};
    bool hasLastGood = false;
    std::chrono::steady_clock::time_point missingSince{};

    TrackState lastPosted{};
    std::vector<MediaSessionInfo> lastSessions;
    bool hasLastPosted = false;

    Impl(HWND window, UINT message) : notifyWindow(window), notifyMessage(message) {
        wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    }

    ~Impl() {
        Stop();
        if (wakeEvent != nullptr) {
            CloseHandle(wakeEvent);
            wakeEvent = nullptr;
        }
    }

    void Start() {
        if (thread.joinable() || wakeEvent == nullptr) {
            return;
        }
        stopRequested.store(false);
        thread = std::thread([this] { Run(); });
    }

    void Stop() {
        stopRequested.store(true);
        if (wakeEvent != nullptr) {
            SetEvent(wakeEvent);
        }
        if (thread.joinable()) {
            thread.join();
        }
    }

    void SendCommand(PlayerCommand command) {
        {
            std::lock_guard lock(commandMutex);
            commands.push_back(command);
        }
        if (wakeEvent != nullptr) {
            SetEvent(wakeEvent);
        }
    }

    void SetPreferredSession(std::wstring sessionId) {
        if (sessionId.empty()) {
            sessionId = kAutoSession;
        }
        bool changed = false;
        {
            std::lock_guard lock(commandMutex);
            if (preferredSession != sessionId) {
                preferredSession = std::move(sessionId);
                changed = true;
            }
        }
        if (changed && wakeEvent != nullptr) {
            SetEvent(wakeEvent);
        }
    }

    std::wstring GetPreferredSession() {
        std::lock_guard lock(commandMutex);
        return preferredSession;
    }

    void ReportErrorOnce(const wchar_t* context, const winrt::hresult_error& error) {
        const std::wstring message = std::wstring(context) + L": " + util::FormatHresult(error.code());
        if (message != lastError) {
            lastError = message;
            Log::Error(message);
        }
    }

    bool EnsureManager() {
        if (manager) {
            return true;
        }
        if (managerUnavailable) {
            return false;
        }
        try {
            manager = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
            if (!manager) {
                managerUnavailable = true;
                return false;
            }
            lastError.clear();
            return true;
        } catch (const winrt::hresult_error& error) {
            ReportErrorOnce(L"GSMTC RequestAsync failed", error);
            managerUnavailable = true;
            return false;
        } catch (...) {
            Log::Error(L"GSMTC RequestAsync failed: unknown error");
            managerUnavailable = true;
            return false;
        }
    }

    std::vector<SessionEntry> EnumerateSessions() {
        std::vector<SessionEntry> out;
        if (!EnsureManager()) {
            return out;
        }
        try {
            const auto sessions = manager.GetSessions();
            const uint32_t count = sessions.Size();
            out.reserve(count);
            for (uint32_t i = 0; i < count; ++i) {
                const auto session = sessions.GetAt(i);
                if (!session) {
                    continue;
                }
                SessionEntry entry{};
                entry.session = session;
                entry.id = HstringToWstring(session.SourceAppUserModelId());
                entry.name = FriendlySessionName(entry.id);
                try {
                    entry.playing = session.GetPlaybackInfo().PlaybackStatus() ==
                                    GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
                } catch (...) {
                    // A session that stops answering is listed as not playing.
                }
                out.push_back(std::move(entry));
            }
        } catch (const winrt::hresult_error& error) {
            ReportErrorOnce(L"GSMTC session enumeration failed", error);
        } catch (...) {
            Log::Error(L"GSMTC session enumeration failed: unknown error");
        }
        return out;
    }

    void ProcessCommands() {
        std::vector<PlayerCommand> pending;
        {
            std::lock_guard lock(commandMutex);
            pending.swap(commands);
        }
        if (pending.empty()) {
            return;
        }

        const auto entries = EnumerateSessions();
        const int chosen = PickSession(entries, GetPreferredSession());
        if (chosen < 0) {
            Log::Info(L"GSMTC command ignored: no media session");
            return;
        }
        const auto& session = entries[static_cast<size_t>(chosen)].session;
        for (const PlayerCommand command : pending) {
            try {
                bool ok = false;
                switch (command) {
                    case PlayerCommand::TogglePlayPause: {
                        ok = session.TryTogglePlayPauseAsync().get();
                        if (!ok) {
                            const bool playing = session.GetPlaybackInfo().PlaybackStatus() ==
                                                 GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
                            ok = playing ? session.TryPauseAsync().get() : session.TryPlayAsync().get();
                        }
                        break;
                    }
                    case PlayerCommand::Next:
                        ok = session.TrySkipNextAsync().get();
                        break;
                    case PlayerCommand::Previous:
                        ok = session.TrySkipPreviousAsync().get();
                        break;
                }
                if (!ok) {
                    Log::Info(L"GSMTC command returned false");
                }
            } catch (const winrt::hresult_error& error) {
                ReportErrorOnce(L"GSMTC command failed", error);
            } catch (...) {
                Log::Error(L"GSMTC command failed: unknown error");
            }
        }
    }

    void Publish(const TrackState& track, bool yandexSession, const std::vector<MediaSessionInfo>& sessions) {
        if (hasLastPosted && SameTrack(track, lastPosted) && SameSessions(sessions, lastSessions)) {
            return;
        }
        lastPosted = track;
        lastSessions = sessions;
        hasLastPosted = true;
        auto snapshot = std::make_unique<MediaSnapshot>();
        snapshot->track = track;
        snapshot->yandexSession = yandexSession;
        snapshot->sessions = sessions;
        if (!PostMessageW(notifyWindow, notifyMessage, 0, reinterpret_cast<LPARAM>(snapshot.get()))) {
            return;
        }
        snapshot.release();  // receiver owns the pointer
    }

    void PublishIdle(const std::vector<MediaSessionInfo>& sessions) {
        if (hasLastGood) {
            hasLastGood = false;
            artworkKey.clear();
            artwork.reset();
            ++artworkRevision;
        }
        TrackState idle{};
        idle.hasTrack = false;
        idle.artworkRevision = artworkRevision;
        Publish(idle, false, sessions);
    }

    bool ReadTimeline(const GlobalSystemMediaTransportControlsSession& session, TrackState& track) {
        try {
            const auto timeline = session.GetTimelineProperties();
            if (!timeline) {
                return false;
            }
            const double start = std::chrono::duration<double>(timeline.StartTime()).count();
            const double end = std::chrono::duration<double>(timeline.EndTime()).count();
            double position = std::chrono::duration<double>(timeline.Position()).count();
            if (!std::isfinite(start) || !std::isfinite(end) || !std::isfinite(position) || end - start <= 1.0) {
                return false;
            }
            position = std::clamp(position, start, end);
            track.hasTimeline = true;
            track.timelineStart = start;
            track.timelineEnd = end;
            track.timelinePosition = position;
            return true;
        } catch (const winrt::hresult_error&) {
            return false;  // timeline is optional
        } catch (...) {
            return false;
        }
    }

    // Returns true while a track is being shown (including the short grace
    // period used while the player swaps metadata between songs).
    bool PollAndPublish() {
        const auto now = std::chrono::steady_clock::now();
        const auto entries = EnumerateSessions();
        const int chosen = PickSession(entries, GetPreferredSession());

        std::vector<MediaSessionInfo> sessions;
        sessions.reserve(entries.size());
        for (size_t i = 0; i < entries.size(); ++i) {
            MediaSessionInfo info{};
            info.id = entries[i].id;
            info.name = entries[i].name;
            info.playing = entries[i].playing;
            info.selected = static_cast<int>(i) == chosen;
            sessions.push_back(std::move(info));
        }

        bool found = false;
        TrackState current{};
        if (chosen >= 0) {
            const auto& entry = entries[static_cast<size_t>(chosen)];
            try {
                const auto media = entry.session.TryGetMediaPropertiesAsync().get();
                const std::wstring title = CleanText(media.Title());
                const std::wstring artist = CleanText(media.Artist());
                const std::wstring album = CleanText(media.AlbumTitle());
                if (!title.empty()) {
                    const auto playback = entry.session.GetPlaybackInfo();
                    const auto status = playback.PlaybackStatus();
                    const auto controls = playback.Controls();

                    const std::wstring key = entry.id + L'\x1f' + title + L'\x1f' + artist + L'\x1f' + album;
                    if (key != artworkKey) {
                        artworkKey = key;
                        artwork = LoadArtwork(key, media);
                        ++artworkRevision;
                    }

                    current.hasTrack = true;
                    current.title = title;
                    current.artist = artist;
                    current.album = album;
                    current.sessionId = entry.id;
                    current.isPlaying = status == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
                    current.canPrev = controls.IsPreviousEnabled();
                    current.canNext = controls.IsNextEnabled();
                    current.artworkRevision = artworkRevision;
                    current.artwork = artwork;
                    ReadTimeline(entry.session, current);
                    found = true;
                }
            } catch (const winrt::hresult_error& error) {
                ReportErrorOnce(L"GSMTC metadata read failed", error);
            } catch (...) {
                Log::Error(L"GSMTC metadata read failed: unknown error");
            }
        }

        if (found) {
            lastGood = current;
            hasLastGood = true;
            missingSince = now;
            lastError.clear();
            Publish(current, IsYandexSource(current.sessionId), sessions);
            return true;
        }

        if (hasLastGood) {
            if (missingSince.time_since_epoch().count() == 0) {
                missingSince = now;
            }
            if (now - missingSince < std::chrono::milliseconds(3500)) {
                // Players briefly report empty metadata while switching tracks.
                // Keep showing the previous song to avoid idle flicker.
                Publish(lastGood, IsYandexSource(lastGood.sessionId), sessions);
                return true;
            }
        }

        PublishIdle(sessions);
        return false;
    }

    void Run() {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        } catch (const winrt::hresult_error& error) {
            Log::Error(L"WinRT apartment initialization failed: " + util::FormatHresult(error.code()));
            return;
        }

        Log::Info(L"GSMTC worker started");
        while (!stopRequested.load()) {
            const bool hadCommands = [&] {
                std::lock_guard lock(commandMutex);
                return !commands.empty();
            }();
            if (hadCommands) {
                ProcessCommands();
                Sleep(110);  // give the player a moment to apply the command
            }
            if (stopRequested.load()) {
                break;
            }
            const bool hasTrack = PollAndPublish();
            if (stopRequested.load()) {
                break;
            }
            const DWORD timeout = hasTrack ? 380 : 900;
            WaitForSingleObject(wakeEvent, timeout);
        }

        winrt::uninit_apartment();
        Log::Info(L"GSMTC worker stopped");
    }
};

MediaService::MediaService(HWND notifyWindow, UINT notifyMessage) : impl_(std::make_unique<Impl>(notifyWindow, notifyMessage)) {}

MediaService::~MediaService() = default;

void MediaService::Start() {
    impl_->Start();
}

void MediaService::Stop() {
    impl_->Stop();
}

void MediaService::SendCommand(PlayerCommand command) {
    impl_->SendCommand(command);
}

void MediaService::SetPreferredSession(std::wstring sessionId) {
    impl_->SetPreferredSession(std::move(sessionId));
}
