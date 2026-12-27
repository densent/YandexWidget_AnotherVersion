#pragma once

#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Animation.h"
#include "Artwork.h"
#include "Layout.h"
#include "Theme.h"

struct RenderFrame {
    float widthDip = 380.0f;
    float heightDip = 44.0f;
    float scale = 1.0f;
    ui::ModeWeights weights{};
    float expandedWidthDip = 380.0f;
    bool showWaveform = true;

    const Palette* palette = nullptr;
    float panelHover = 0.0f;
    anim::ButtonAnimation prevAnim{};
    anim::ButtonAnimation playAnim{};
    anim::ButtonAnimation nextAnim{};
    anim::ButtonAnimation chevronAnim{};
    float chevronRotation = 0.0f;
    const anim::Waveform* waveform = nullptr;

    bool hasTrack = false;
    bool isPlaying = false;
    bool canPrev = false;
    bool canNext = false;
    std::wstring title;
    std::wstring artist;
    std::wstring oldTitle;
    std::wstring oldArtist;
    float trackFade = 1.0f;
    float playPulse = 0.0f;
    bool showProgress = true;
    float progress = -1.0f;  // 0..1 playback progress, negative when unknown

    float dt = 0.0f;
    bool animate = true;
};

// Direct2D renderer for the taskbar widget. Every frame is composed into a
// premultiplied 32-bit WIC bitmap (transparent background, vector shapes and
// DirectWrite text) and then handed to UpdateLayeredWindow by the app.
class Renderer {
public:
    Renderer();
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    bool Initialize();
    void Shutdown();

    // Replaces the cover art with an already decoded image (decoding runs on
    // the media worker thread). A null image shows the placeholder tile. A
    // short cross-fade is applied when animate is true.
    void SetArtwork(std::shared_ptr<const ArtworkImage> image, bool animate);
    bool HasArtwork() const { return static_cast<bool>(currentArt_); }
    bool Animating() const { return artFade_ < 0.999f; }

    // True when the title or artist would be ellipsized at the given width
    // (DIP) with the current text formats. Used to decide whether to show a
    // tooltip with the full track info.
    bool IsTextTruncated(const std::wstring& title, const std::wstring& artist, float availableWidthDip) const;

    bool Render(const RenderFrame& frame);

    const uint8_t* Pixels() const { return pixels_.data(); }
    uint32_t PixelWidth() const { return pixelWidth_; }
    uint32_t PixelHeight() const { return pixelHeight_; }
    size_t PixelStride() const { return static_cast<size_t>(pixelWidth_) * 4u; }

private:
    struct Artwork {
        std::shared_ptr<const ArtworkImage> image;
        Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
        ID2D1RenderTarget* bitmapOwner = nullptr;
        uint64_t bitmapGeneration = 0;
    };

    bool CreateDeviceResources();
    bool EnsureTarget(uint32_t pixelWidth, uint32_t pixelHeight, float scale);
    ID2D1Bitmap* GetArtworkBitmap(const std::shared_ptr<Artwork>& artwork);

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> Solid(const D2D1_COLOR_F& color);
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> VerticalGradient(const D2D1_RECT_F& rect, const D2D1_COLOR_F& top,
                                                                      const D2D1_COLOR_F& bottom);
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> VerticalGradient(const D2D1_RECT_F& rect, const D2D1_COLOR_F& top,
                                                                      float topPosition, const D2D1_COLOR_F& middle,
                                                                      float middlePosition, const D2D1_COLOR_F& bottom);
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> HorizontalGradient(const D2D1_RECT_F& rect, const D2D1_COLOR_F& left,
                                                                        float leftPosition, const D2D1_COLOR_F& right,
                                                                        float rightPosition);

    void DrawPanel(const RenderFrame& frame, const ui::Layout& layout);
    void DrawProgress(const RenderFrame& frame, const ui::Layout& layout);
    void DrawArtwork(const RenderFrame& frame, const ui::Layout& layout);
    void DrawCroppedBitmap(ID2D1Bitmap* bitmap, const std::shared_ptr<Artwork>& artwork, const D2D1_RECT_F& cover,
                           float opacity);
    void DrawPlaceholder(const RenderFrame& frame, const D2D1_RECT_F& cover);
    void DrawExtras(const RenderFrame& frame, const ui::Layout& layout);
    void DrawWaveform(const RenderFrame& frame, const ui::Layout& layout, float alpha);
    void DrawSeparators(const RenderFrame& frame, const ui::Layout& layout);
    void DrawTextBlock(const RenderFrame& frame, const ui::Layout& layout);
    void DrawControls(const RenderFrame& frame, const ui::Layout& layout);
    void DrawButtonBackground(const RenderFrame& frame, const D2D1_RECT_F& rect, float radius,
                              const anim::ButtonAnimation& state, bool enabled);
    void ApplyIconTransform(float centerX, float centerY, float iconScale, float rotationDegrees);

    Microsoft::WRL::ComPtr<IWICImagingFactory> wic_;
    Microsoft::WRL::ComPtr<ID2D1Factory> d2d_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> titleFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> artistFormat_;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> roundStroke_;

    Microsoft::WRL::ComPtr<ID2D1PathGeometry> prevIcon_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> nextIcon_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> playIcon_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> chevronIcon_;

    Microsoft::WRL::ComPtr<IWICBitmap> wicBitmap_;
    Microsoft::WRL::ComPtr<ID2D1RenderTarget> target_;
    uint32_t targetWidth_ = 0;
    uint32_t targetHeight_ = 0;
    uint64_t targetGeneration_ = 0;

    std::shared_ptr<Artwork> currentArt_;
    std::shared_ptr<Artwork> previousArt_;
    float artFade_ = 1.0f;

    std::vector<uint8_t> pixels_;
    uint32_t pixelWidth_ = 0;
    uint32_t pixelHeight_ = 0;

    bool initialized_ = false;
    bool loggedDrawError_ = false;
};
