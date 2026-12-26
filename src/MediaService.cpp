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
#include <mutex>
#include <thread>

namespace {

using namespace winrt::Windows::Media::Control;

constexpr wchar_t kYandexPackageId[] = L"ru.yandex.desktop.music";
constexpr uint64_t kMaxArtworkBytes = 12ull * 1024ull * 1024ull;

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

bool SameTrack(const TrackState& a, const TrackState& b) {
    return a.hasTrack == b.hasTrack && a.title == b.title && a.artist == b.artist && a.album == b.album &&
           a.isPlaying == b.isPlaying && a.canPrev == b.canPrev && a.canNext == b.canNext &&
           a.artworkRevision == b.artworkRevision;
}

}  // namespace

struct MediaService::Impl {
    HWND notifyWindow = nullptr;
    UINT notifyMessage = 0;

    std::thread thread;
    HANDLE wakeEvent = nullptr;
    std::mutex commandMutex;
    std::vector<PlayerCommand> commands;
    std::atomic<bool> stopRequested{false};

    // Worker-thread state.
    GlobalSystemMediaTransportControlsSessionManager manager{nullptr};
    bool managerUnavailable = false;
    std::wstring lastError;

    std::wstring artworkKey;
    std::shared_ptr<const std::vector<uint8_t>> artworkBytes;
    uint64_t artworkRevision = 0;

    TrackState lastGood{};
    bool hasLastGood = false;
    std::chrono::steady_clock::time_point missingSince{};

    TrackState lastPosted{};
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

    GlobalSystemMediaTransportControlsSession FindSession() {
        if (!EnsureManager()) {
            return nullptr;
        }
        try {
            const auto sessions = manager.GetSessions();
            const uint32_t count = sessions.Size();
            for (uint32_t i = 0; i < count; ++i) {
                const auto session = sessions.GetAt(i);
                if (!session) {
                    continue;
                }
                if (IsYandexSource(HstringToWstring(session.SourceAppUserModelId()))) {
                    return session;
                }
            }
        } catch (const winrt::hresult_error& error) {
            ReportErrorOnce(L"GSMTC session enumeration failed", error);
        } catch (...) {
            Log::Error(L"GSMTC session enumeration failed: unknown error");
        }
        return nullptr;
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

        const auto session = FindSession();
        if (!session) {
            Log::Info(L"GSMTC command ignored: no Yandex Music session");
            return;
        }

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

    void Publish(const TrackState& track, bool yandexSession) {
        if (hasLastPosted && SameTrack(track, lastPosted)) {
            return;
        }
        lastPosted = track;
        hasLastPosted = true;
        auto snapshot = std::make_unique<MediaSnapshot>();
        snapshot->track = track;
        snapshot->yandexSession = yandexSession;
        if (!PostMessageW(notifyWindow, notifyMessage, 0, reinterpret_cast<LPARAM>(snapshot.get()))) {
            return;
        }
        snapshot.release();  // receiver owns the pointer
    }

    void PublishIdle() {
        if (hasLastGood) {
            hasLastGood = false;
            artworkKey.clear();
            artworkBytes.reset();
            ++artworkRevision;
        }
        TrackState idle{};
        idle.hasTrack = false;
        idle.artworkRevision = artworkRevision;
        Publish(idle, false);
    }

    // Returns true while a track is being shown (including the short grace
    // period used while Yandex Music swaps metadata between songs).
    bool PollAndPublish() {
        if (!EnsureManager()) {
            PublishIdle();
            return false;
        }

        const auto now = std::chrono::steady_clock::now();
        bool found = false;
        TrackState current{};
        bool isYandexSession = false;

        if (const auto session = FindSession(); session) {
            isYandexSession = true;
            try {
                const auto media = session.TryGetMediaPropertiesAsync().get();
                const std::wstring title = CleanText(media.Title());
                const std::wstring artist = CleanText(media.Artist());
                const std::wstring album = CleanText(media.AlbumTitle());
                if (!title.empty()) {
                    const auto playback = session.GetPlaybackInfo();
                    const auto status = playback.PlaybackStatus();
                    const auto controls = playback.Controls();

                    const std::wstring key = title + L'\x1f' + artist + L'\x1f' + album;
                    if (key != artworkKey) {
                        artworkKey = key;
                        artworkBytes = std::make_shared<std::vector<uint8_t>>(ReadThumbnailBytes(media));
                        if (artworkBytes->empty()) {
                            artworkBytes.reset();
                        }
                        ++artworkRevision;
                    }

                    current.hasTrack = true;
                    current.title = title;
                    current.artist = artist;
                    current.album = album;
                    current.isPlaying = status == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
                    current.canPrev = controls.IsPreviousEnabled();
                    current.canNext = controls.IsNextEnabled();
                    current.artworkRevision = artworkRevision;
                    current.artworkBytes = artworkBytes;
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
            Publish(current, isYandexSession);
            lastError.clear();
            return true;
        }

        if (hasLastGood) {
            if (missingSince.time_since_epoch().count() == 0) {
                missingSince = now;
            }
            if (now - missingSince < std::chrono::milliseconds(3500)) {
                // Yandex Music briefly reports empty metadata while switching
                // tracks. Keep showing the previous song to avoid idle flicker.
                return true;
            }
        }

        PublishIdle();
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
