#include "Renderer.h"

#include "Log.h"
#include "Util.h"

#include <objbase.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <iterator>

using Microsoft::WRL::ComPtr;

namespace {

D2D1_RECT_F Inset(const D2D1_RECT_F& r, float d) {
    return D2D1::RectF(r.left + d, r.top + d, r.right - d, r.bottom - d);
}

float RectWidth(const D2D1_RECT_F& r) {
    return std::max(0.0f, r.right - r.left);
}

float RectHeight(const D2D1_RECT_F& r) {
    return std::max(0.0f, r.bottom - r.top);
}

std::wstring PickFontFamily(IDWriteFactory* factory, std::initializer_list<const wchar_t*> candidates) {
    ComPtr<IDWriteFontCollection> collection;
    if (factory != nullptr && SUCCEEDED(factory->GetSystemFontCollection(&collection, FALSE)) && collection) {
        for (const wchar_t* name : candidates) {
            UINT32 index = 0;
            BOOL exists = FALSE;
            if (SUCCEEDED(collection->FindFamilyName(name, &index, &exists)) && exists) {
                return name;
            }
        }
    }
    return L"Segoe UI";
}

ComPtr<IDWriteTextFormat> MakeTextFormat(IDWriteFactory* factory, const std::wstring& family, DWRITE_FONT_WEIGHT weight,
                                         float size, DWRITE_TEXT_ALIGNMENT align, DWRITE_PARAGRAPH_ALIGNMENT parAlign) {
    ComPtr<IDWriteTextFormat> format;
    if (FAILED(factory->CreateTextFormat(family.c_str(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                         size, L"ru-RU", &format))) {
        return nullptr;
    }
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    format->SetTextAlignment(align);
    format->SetParagraphAlignment(parAlign);
    return format;
}

void EnableEllipsis(IDWriteFactory* factory, IDWriteTextFormat* format) {
    if (format == nullptr) {
        return;
    }
    ComPtr<IDWriteInlineObject> ellipsis;
    if (FAILED(factory->CreateEllipsisTrimmingSign(format, &ellipsis)) || !ellipsis) {
        return;
    }
    DWRITE_TRIMMING trimming{};
    trimming.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
    format->SetTrimming(&trimming, ellipsis.Get());
}

}  // namespace

Renderer::Renderer() = default;
Renderer::~Renderer() {
    Shutdown();
}

void Renderer::Shutdown() {
    previousArt_.reset();
    currentArt_.reset();
    target_.Reset();
    wicBitmap_.Reset();
    prevIcon_.Reset();
    nextIcon_.Reset();
    playIcon_.Reset();
    chevronIcon_.Reset();
    roundStroke_.Reset();
    artistFormat_.Reset();
    titleFormat_.Reset();
    dwrite_.Reset();
    d2d_.Reset();
    wic_.Reset();
    initialized_ = false;
}

bool Renderer::CreateDeviceResources() {
    const HRESULT wicResult = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic_.GetAddressOf()));
    if (FAILED(wicResult)) {
        Log::Error(L"Renderer: WIC factory unavailable: " + util::FormatHresult(wicResult));
        return false;
    }

    D2D1_FACTORY_OPTIONS options{};
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), &options,
                                 reinterpret_cast<void**>(d2d_.GetAddressOf())))) {
        Log::Error(L"Renderer: Direct2D factory unavailable");
        return false;
    }

    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf())))) {
        Log::Error(L"Renderer: DirectWrite factory unavailable");
        return false;
    }

    const std::wstring displayFamily =
        PickFontFamily(dwrite_.Get(), {L"Segoe UI Variable Display", L"Segoe UI Variable Text", L"Segoe UI"});

    // Track text: 14 DIP title / 11 DIP artist.
    titleFormat_ = MakeTextFormat(dwrite_.Get(), displayFamily, DWRITE_FONT_WEIGHT_SEMI_BOLD, 14.0f, DWRITE_TEXT_ALIGNMENT_LEADING,
                                  DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    artistFormat_ = MakeTextFormat(dwrite_.Get(), displayFamily, DWRITE_FONT_WEIGHT_NORMAL, 11.0f, DWRITE_TEXT_ALIGNMENT_LEADING,
                                   DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    if (!titleFormat_ || !artistFormat_) {
        Log::Error(L"Renderer: failed to create text formats");
        return false;
    }
    EnableEllipsis(dwrite_.Get(), titleFormat_.Get());
    EnableEllipsis(dwrite_.Get(), artistFormat_.Get());

    const D2D1_STROKE_STYLE_PROPERTIES strokeProps = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_SOLID, 0.0f);
    if (FAILED(d2d_->CreateStrokeStyle(&strokeProps, nullptr, 0, &roundStroke_))) {
        Log::Error(L"Renderer: failed to create stroke style");
        return false;
    }

    return true;
}

bool Renderer::Initialize() {
    if (initialized_) {
        return true;
    }
    if (!CreateDeviceResources()) {
        return false;
    }

    auto build = [this](ComPtr<ID2D1PathGeometry>& geometry) -> ComPtr<ID2D1GeometrySink> {
        if (FAILED(d2d_->CreatePathGeometry(&geometry)) || !geometry) {
            return nullptr;
        }
        ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(geometry->Open(&sink)) || !sink) {
            return nullptr;
        }
        sink->SetFillMode(D2D1_FILL_MODE_WINDING);
        return sink;
    };

    {
        auto sink = build(prevIcon_);
        if (!sink) return false;
        sink->BeginFigure(D2D1::Point2F(-9.2f, -7.0f), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(D2D1::Point2F(-6.2f, -7.0f));
        sink->AddLine(D2D1::Point2F(-6.2f, 7.0f));
        sink->AddLine(D2D1::Point2F(-9.2f, 7.0f));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        sink->BeginFigure(D2D1::Point2F(-4.4f, 0.0f), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(D2D1::Point2F(7.4f, -8.2f));
        sink->AddLine(D2D1::Point2F(7.4f, 8.2f));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (FAILED(sink->Close())) return false;
    }
    {
        auto sink = build(nextIcon_);
        if (!sink) return false;
        sink->BeginFigure(D2D1::Point2F(9.2f, -7.0f), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(D2D1::Point2F(6.2f, -7.0f));
        sink->AddLine(D2D1::Point2F(6.2f, 7.0f));
        sink->AddLine(D2D1::Point2F(9.2f, 7.0f));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        sink->BeginFigure(D2D1::Point2F(4.4f, 0.0f), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(D2D1::Point2F(-7.4f, -8.2f));
        sink->AddLine(D2D1::Point2F(-7.4f, 8.2f));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (FAILED(sink->Close())) return false;
    }
    {
        auto sink = build(playIcon_);
        if (!sink) return false;
        sink->BeginFigure(D2D1::Point2F(-4.8f, -8.6f), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(D2D1::Point2F(8.8f, 0.0f));
        sink->AddLine(D2D1::Point2F(-4.8f, 8.6f));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (FAILED(sink->Close())) return false;
    }
    {
        auto sink = build(chevronIcon_);
        if (!sink) return false;
        sink->BeginFigure(D2D1::Point2F(-3.4f, -5.8f), D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddLine(D2D1::Point2F(2.8f, 0.0f));
        sink->AddLine(D2D1::Point2F(-3.4f, 5.8f));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        if (FAILED(sink->Close())) return false;
    }

    initialized_ = true;
    return true;
}

bool Renderer::EnsureTarget(uint32_t pixelWidth, uint32_t pixelHeight, float scale) {
    if (target_ && wicBitmap_ && targetWidth_ == pixelWidth && targetHeight_ == pixelHeight) {
        return true;
    }

    target_.Reset();
    wicBitmap_.Reset();
    targetWidth_ = targetHeight_ = 0;

    if (FAILED(wic_->CreateBitmap(pixelWidth, pixelHeight, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &wicBitmap_)) ||
        !wicBitmap_) {
        Log::Error(L"Renderer: failed to create WIC bitmap");
        return false;
    }

    const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    if (FAILED(d2d_->CreateWicBitmapRenderTarget(wicBitmap_.Get(), props, &target_)) || !target_) {
        Log::Error(L"Renderer: failed to create Direct2D WIC render target");
        wicBitmap_.Reset();
        return false;
    }

    target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    target_->SetDpi(96.0f * scale, 96.0f * scale);
    targetWidth_ = pixelWidth;
    targetHeight_ = pixelHeight;
    ++targetGeneration_;
    return true;
}

// ---------------------------------------------------------------------------
// Brushes and gradients
// ---------------------------------------------------------------------------

ComPtr<ID2D1SolidColorBrush> Renderer::Solid(const D2D1_COLOR_F& color) {
    ComPtr<ID2D1SolidColorBrush> brush;
    if (target_) {
        target_->CreateSolidColorBrush(color, &brush);
    }
    return brush;
}

ComPtr<ID2D1LinearGradientBrush> Renderer::VerticalGradient(const D2D1_RECT_F& rect, const D2D1_COLOR_F& top,
                                                            const D2D1_COLOR_F& bottom) {
    ComPtr<ID2D1LinearGradientBrush> brush;
    if (!target_) {
        return brush;
    }
    const D2D1_GRADIENT_STOP stops[2] = {{0.0f, top}, {1.0f, bottom}};
    ComPtr<ID2D1GradientStopCollection> collection;
    if (FAILED(target_->CreateGradientStopCollection(stops, 2, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, &collection)) || !collection) {
        return brush;
    }
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(rect.left, rect.top), D2D1::Point2F(rect.left, rect.bottom));
    target_->CreateLinearGradientBrush(&props, nullptr, collection.Get(), &brush);
    return brush;
}

ComPtr<ID2D1LinearGradientBrush> Renderer::VerticalGradient(const D2D1_RECT_F& rect, const D2D1_COLOR_F& top, float topPosition,
                                                            const D2D1_COLOR_F& middle, float middlePosition,
                                                            const D2D1_COLOR_F& bottom) {
    ComPtr<ID2D1LinearGradientBrush> brush;
    if (!target_) {
        return brush;
    }
    const float p0 = std::clamp(topPosition, 0.0f, 1.0f);
    const float p1 = std::clamp(middlePosition, p0, 1.0f);
    const D2D1_GRADIENT_STOP stops[3] = {{p0, top}, {p1, middle}, {1.0f, bottom}};
    ComPtr<ID2D1GradientStopCollection> collection;
    if (FAILED(target_->CreateGradientStopCollection(stops, 3, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, &collection)) || !collection) {
        return brush;
    }
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(rect.left, rect.top), D2D1::Point2F(rect.left, rect.bottom));
    target_->CreateLinearGradientBrush(&props, nullptr, collection.Get(), &brush);
    return brush;
}

ComPtr<ID2D1LinearGradientBrush> Renderer::HorizontalGradient(const D2D1_RECT_F& rect, const D2D1_COLOR_F& left, float leftPosition,
                                                              const D2D1_COLOR_F& right, float rightPosition) {
    ComPtr<ID2D1LinearGradientBrush> brush;
    if (!target_) {
        return brush;
    }
    const float p0 = std::clamp(leftPosition, 0.0f, 1.0f);
    const float p1 = std::clamp(rightPosition, p0, 1.0f);
    const D2D1_GRADIENT_STOP stops[2] = {{p0, left}, {p1, right}};
    ComPtr<ID2D1GradientStopCollection> collection;
    if (FAILED(target_->CreateGradientStopCollection(stops, 2, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, &collection)) || !collection) {
        return brush;
    }
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(rect.left, rect.top), D2D1::Point2F(rect.right, rect.top));
    target_->CreateLinearGradientBrush(&props, nullptr, collection.Get(), &brush);
    return brush;
}

// ---------------------------------------------------------------------------
// Artwork
// ---------------------------------------------------------------------------

ID2D1Bitmap* Renderer::GetArtworkBitmap(const std::shared_ptr<Artwork>& artwork) {
    if (!artwork || !artwork->image || !target_) {
        return nullptr;
    }
    const ArtworkImage& image = *artwork->image;
    if (image.width == 0 || image.height == 0 || image.pixels.empty()) {
        return nullptr;
    }
    if (artwork->bitmap && artwork->bitmapOwner == target_.Get() && artwork->bitmapGeneration == targetGeneration_) {
        return artwork->bitmap.Get();
    }
    const D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    ComPtr<ID2D1Bitmap> bitmap;
    if (FAILED(target_->CreateBitmap(D2D1::SizeU(image.width, image.height), image.pixels.data(),
                                     static_cast<UINT32>(image.width * 4u), &props, &bitmap)) ||
        !bitmap) {
        return nullptr;
    }
    artwork->bitmap = bitmap;
    artwork->bitmapOwner = target_.Get();
    artwork->bitmapGeneration = targetGeneration_;
    return artwork->bitmap.Get();
}

void Renderer::SetArtwork(std::shared_ptr<const ArtworkImage> image, bool animate) {
    std::shared_ptr<Artwork> wrapped;
    if (image && image->width > 0 && image->height > 0 && !image->pixels.empty()) {
        wrapped = std::make_shared<Artwork>();
        wrapped->image = std::move(image);
    }
    const bool hadPrevious = static_cast<bool>(currentArt_);
    previousArt_ = currentArt_;
    currentArt_ = std::move(wrapped);
    if (animate && hadPrevious) {
        artFade_ = 0.0f;
    } else {
        artFade_ = 1.0f;
        previousArt_.reset();
    }
}

void Renderer::DrawCroppedBitmap(ID2D1Bitmap* bitmap, const std::shared_ptr<Artwork>& artwork, const D2D1_RECT_F& cover,
                                 float opacity) {
    if (bitmap == nullptr || !artwork || !artwork->image || artwork->image->width == 0 || artwork->image->height == 0) {
        return;
    }
    const float bw = static_cast<float>(artwork->image->width);
    const float bh = static_cast<float>(artwork->image->height);
    const float cw = RectWidth(cover);
    const float ch = RectHeight(cover);
    if (cw <= 0.0f || ch <= 0.0f) {
        return;
    }
    const float targetAspect = cw / ch;
    const float sourceAspect = bw / bh;
    D2D1_RECT_F src{};
    if (sourceAspect > targetAspect) {
        const float w = bh * targetAspect;
        src = D2D1::RectF((bw - w) * 0.5f, 0.0f, (bw + w) * 0.5f, bh);
    } else {
        const float h = bw / targetAspect;
        src = D2D1::RectF(0.0f, (bh - h) * 0.5f, bw, (bh + h) * 0.5f);
    }
    target_->DrawBitmap(bitmap, cover, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, src);
}

void Renderer::DrawPlaceholder(const RenderFrame& frame, const D2D1_RECT_F& cover) {
    const Palette& pal = *frame.palette;
    const float w = RectWidth(cover);
    const float h = RectHeight(cover);
    if (w <= 0.0f || h <= 0.0f) {
        return;
    }

    auto background = VerticalGradient(cover, pal.placeholderTop, pal.placeholderBottom);
    if (background) {
        target_->FillRectangle(cover, background.Get());
    }

    // Soft neutral glow behind the glyph.
    const D2D1_POINT_2F center = D2D1::Point2F(cover.left + w * 0.5f, cover.top + h * 0.46f);
    auto glow = Solid(pal.placeholderGlow);
    if (glow) {
        target_->FillEllipse(D2D1::Ellipse(center, w * 0.44f, h * 0.44f), glow.Get());
    }

    // Neutral music note (beamed pair of eighth notes) instead of any service
    // branding: shown when the session has no artwork or there is no track.
    auto glyph = Solid(pal.placeholderGlyph);
    if (glyph) {
        const float u = w / 36.0f;
        const float gx = cover.left + w * 0.5f;
        const float gy = cover.top + h * 0.5f;
        auto line = [&](float x1, float y1, float x2, float y2, float thickness) {
            target_->DrawLine(D2D1::Point2F(gx + x1 * u, gy + y1 * u), D2D1::Point2F(gx + x2 * u, gy + y2 * u), glyph.Get(),
                              thickness * u, roundStroke_.Get());
        };
        // Stems and the beam.
        line(-2.6f, 5.4f, -2.6f, -7.8f, 2.1f);
        line(8.2f, 3.6f, 8.2f, -9.4f, 2.1f);
        line(-2.6f, -7.8f, 8.2f, -9.4f, 2.9f);
        // Note heads, tilted like real notation.
        const float rx = 4.4f * u;
        const float ry = 3.3f * u;
        const D2D1_POINT_2F leftHead = D2D1::Point2F(gx - 6.2f * u, gy + 6.4f * u);
        target_->SetTransform(D2D1::Matrix3x2F::Rotation(-24.0f) * D2D1::Matrix3x2F::Translation(leftHead.x, leftHead.y));
        target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), rx, ry), glyph.Get());
        const D2D1_POINT_2F rightHead = D2D1::Point2F(gx + 4.6f * u, gy + 4.6f * u);
        target_->SetTransform(D2D1::Matrix3x2F::Rotation(-24.0f) * D2D1::Matrix3x2F::Translation(rightHead.x, rightHead.y));
        target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), rx, ry), glyph.Get());
        target_->SetTransform(D2D1::Matrix3x2F::Identity());
    }
}

void Renderer::DrawArtwork(const RenderFrame& frame, const ui::Layout& layout) {
    const D2D1_RECT_F cover = layout.cover;
    if (RectWidth(cover) <= 1.0f || RectHeight(cover) <= 1.0f) {
        return;
    }
    // Artwork corner radius: 5-6 px (TZ section 4.2 / 8.1).
    const float radius = std::clamp(layout.coverSize * 0.16f, 5.0f, 6.0f);
    const D2D1_ROUNDED_RECT rounded = D2D1::RoundedRect(cover, radius, radius);

    ComPtr<ID2D1RoundedRectangleGeometry> geometry;
    const bool hasLayer = SUCCEEDED(d2d_->CreateRoundedRectangleGeometry(rounded, &geometry)) && geometry;
    if (hasLayer) {
        target_->PushLayer(D2D1::LayerParameters(cover, geometry.Get()), nullptr);
    }

    DrawPlaceholder(frame, cover);
    ID2D1Bitmap* previous = GetArtworkBitmap(previousArt_);
    ID2D1Bitmap* current = GetArtworkBitmap(currentArt_);
    if (artFade_ < 0.999f) {
        if (previous != nullptr) {
            DrawCroppedBitmap(previous, previousArt_, cover, 1.0f - artFade_);
        }
        if (current != nullptr) {
            DrawCroppedBitmap(current, currentArt_, cover, artFade_);
        }
    } else if (current != nullptr) {
        DrawCroppedBitmap(current, currentArt_, cover, 1.0f);
    }

    if (hasLayer) {
        target_->PopLayer();
    }

    // Subtle inner rim so the cover reads as a physical tile on the glossy panel.
    const D2D1_ROUNDED_RECT rim = D2D1::RoundedRect(Inset(cover, 0.45f), radius - 0.45f, radius - 0.45f);
    auto rimBrush = Solid(WithAlpha(frame.palette->borderTop, 0.24f));
    if (rimBrush) {
        target_->DrawRoundedRectangle(rim, rimBrush.Get(), 0.9f);
    }
}

// ---------------------------------------------------------------------------
// Panel
// ---------------------------------------------------------------------------

void Renderer::DrawPanel(const RenderFrame& frame, const ui::Layout& layout) {
    const Palette& pal = *frame.palette;
    const D2D1_RECT_F r = layout.panel;
    const float w = RectWidth(r);
    const float h = RectHeight(r);
    if (w <= 1.0f || h <= 1.0f) {
        return;
    }
    const float radius = std::min(ui::kCornerRadius, h * 0.5f);
    const D2D1_ROUNDED_RECT body = D2D1::RoundedRect(Inset(r, 0.5f), radius - 0.5f, radius - 0.5f);
    const float hover = std::clamp(frame.panelHover, 0.0f, 1.0f);

    auto background = VerticalGradient(r, pal.panelTop, pal.panelBottom);
    if (background) {
        target_->FillRoundedRectangle(body, background.Get());
    }

    ComPtr<ID2D1RoundedRectangleGeometry> geometry;
    const bool hasLayer = SUCCEEDED(d2d_->CreateRoundedRectangleGeometry(body, &geometry)) && geometry;
    if (hasLayer) {
        target_->PushLayer(D2D1::LayerParameters(r, geometry.Get()), nullptr);

        // Optional tinted glow/tint (disabled in the neutral taskbar palette).
        if (pal.panelGlowLeft.a > 0.002f) {
            auto glow = HorizontalGradient(r, pal.panelGlowLeft, 0.0f, WithAlpha(pal.panelGlowLeft, 0.0f), 0.68f);
            if (glow) {
                target_->FillRectangle(r, glow.Get());
            }
        }
        if (pal.panelTintRight.a > 0.002f) {
            auto tint = HorizontalGradient(r, WithAlpha(pal.panelTintRight, 0.0f), 0.34f, pal.panelTintRight, 1.0f);
            if (tint) {
                target_->FillRectangle(r, tint.Get());
            }
        }
        // Faint sheen across the upper half.
        if (pal.panelSheen.a > 0.002f) {
            const D2D1_RECT_F sheenRect = D2D1::RectF(r.left, r.top, r.right, r.top + h * 0.52f);
            auto sheen = VerticalGradient(sheenRect, pal.panelSheen, WithAlpha(pal.panelSheen, 0.0f));
            if (sheen) {
                target_->FillRectangle(sheenRect, sheen.Get());
            }
        }
        // A thin highlight along the very top for the glass edge. The hover
        // contribution is kept almost imperceptible so hovering the widget
        // does not visibly brighten the whole panel.
        const D2D1_RECT_F topGlow = D2D1::RectF(r.left, r.top, r.right, r.top + h * 0.20f);
        auto topLine = VerticalGradient(topGlow, WithAlpha(pal.borderTop, 0.06f + 0.004f * hover), WithAlpha(pal.borderTop, 0.0f));
        if (topLine) {
            target_->FillRectangle(topGlow, topLine.Get());
        }
        // Whisper-soft container hover overlay; individual controls add their
        // own backdrops on top of it. WithAlpha replaces the alpha, so this is
        // the final opacity: ~1% lift, barely perceptible on the taskbar.
        if (hover > 0.004f) {
            auto overlay = Solid(WithAlpha(pal.hover, 0.012f * hover));
            if (overlay) {
                target_->FillRoundedRectangle(body, overlay.Get());
            }
        }

        target_->PopLayer();
    }

    const D2D1_COLOR_F top = WithAlpha(pal.borderTop, std::min(1.0f, pal.borderTop.a * (1.0f + 0.04f * hover)));
    auto border = VerticalGradient(r, top, 0.0f, pal.borderMiddle, 0.42f, pal.borderBottom);
    if (border) {
        target_->DrawRoundedRectangle(body, border.Get(), 1.0f);
    }
}

void Renderer::DrawProgress(const RenderFrame& frame, const ui::Layout& layout) {
    if (!frame.showProgress || frame.progress < 0.0f || layout.progressAlpha <= 0.01f) {
        return;
    }
    const Palette& pal = *frame.palette;
    const D2D1_RECT_F r = layout.progressRect;
    const float w = RectWidth(r);
    if (w <= 2.0f) {
        return;
    }
    const float a = layout.progressAlpha;
    // Low-contrast track.
    auto track = Solid(WithAlpha(pal.icon, 0.14f * a));
    if (track) {
        target_->FillRoundedRectangle(D2D1::RoundedRect(r, 1.0f, 1.0f), track.Get());
    }
    const float frac = std::clamp(frame.progress, 0.0f, 1.0f);
    const float fillWidth = w * frac;
    if (fillWidth >= 0.5f) {
        // Accent fill (system accent or the configured custom colour).
        auto fill = Solid(WithAlpha(pal.accentBright, 0.95f * a));
        if (fill) {
            const D2D1_RECT_F fr = D2D1::RectF(r.left, r.top, r.left + std::max(fillWidth, 2.0f), r.bottom);
            target_->FillRoundedRectangle(D2D1::RoundedRect(fr, 1.0f, 1.0f), fill.Get());
        }
    }
}

// ---------------------------------------------------------------------------
// Waveform / separators
// ---------------------------------------------------------------------------

void Renderer::DrawWaveform(const RenderFrame& frame, const ui::Layout& layout, float alpha) {
    if (alpha <= 0.01f || frame.waveform == nullptr || !target_) {
        return;
    }
    const Palette& pal = *frame.palette;
    const D2D1_RECT_F rect = layout.waveRect;
    const float height = RectHeight(rect);
    const float width = RectWidth(rect);
    if (height <= 1.0f || width <= 1.0f) {
        return;
    }
    const float pitch = width / static_cast<float>(anim::Waveform::kBarCount);
    const float thickness = std::min(3.0f, pitch * 0.58f);
    const float bottom = rect.bottom - thickness * 0.5f;
    const float usable = height - thickness;

    // Bottom-to-top gradient (stop 0 at the baseline, stop 1 at the top).
    const D2D1_GRADIENT_STOP verticalStops[3] = {
        {0.0f, WithAlpha(pal.accentDeep, alpha)},
        {0.5f, WithAlpha(MixColor(pal.accentDeep, pal.accentBright, 0.55f), alpha)},
        {1.0f, WithAlpha(pal.accentBright, alpha)},
    };
    ComPtr<ID2D1GradientStopCollection> collection;
    if (FAILED(target_->CreateGradientStopCollection(verticalStops, 3, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, &collection)) ||
        !collection) {
        return;
    }
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(rect.left, rect.bottom), D2D1::Point2F(rect.left, rect.top));
    ComPtr<ID2D1LinearGradientBrush> brush;
    if (FAILED(target_->CreateLinearGradientBrush(&props, nullptr, collection.Get(), &brush)) || !brush) {
        return;
    }

    for (int i = 0; i < anim::Waveform::kBarCount; ++i) {
        const float h = std::clamp(frame.waveform->heights[static_cast<size_t>(i)], 0.0f, 1.0f);
        const float bar = std::max(thickness, usable * h);
        const float x = rect.left + (static_cast<float>(i) + 0.5f) * pitch;
        target_->DrawLine(D2D1::Point2F(x, bottom), D2D1::Point2F(x, bottom - bar), brush.Get(), thickness, roundStroke_.Get());
    }
}

void Renderer::DrawSeparators(const RenderFrame& frame, const ui::Layout& layout) {
    const Palette& pal = *frame.palette;
    const float cy = layout.centerY;
    const float top = cy - 10.5f;
    const float bottom = cy + 10.5f;
    for (int i = 0; i < layout.separatorCount; ++i) {
        float alpha = layout.separatorAlpha[i];
        if (alpha < -0.5f && alpha > -1.5f) {
            alpha = layout.prevNextAlpha;  // text / controls divider
        } else {
            alpha = layout.extrasAlpha;  // controls / visualizer divider
        }
        alpha *= 0.95f;
        if (alpha <= 0.02f) {
            continue;
        }
        auto brush = Solid(WithAlpha(pal.divider, pal.divider.a * alpha));
        if (brush) {
            const float x = layout.separatorX[i];
            target_->DrawLine(D2D1::Point2F(x, top), D2D1::Point2F(x, bottom), brush.Get(), 1.0f);
        }
    }
}

// ---------------------------------------------------------------------------
// Text block
// ---------------------------------------------------------------------------

bool Renderer::IsTextTruncated(const std::wstring& title, const std::wstring& artist, float availableWidthDip) const {
    if (!dwrite_ || availableWidthDip <= 1.0f) {
        return false;
    }
    // Generous layout box: single-line layouts report their natural width, so
    // anything wider than the clip would be ellipsized by DirectWrite.
    constexpr float kLayoutWidth = 20000.0f;
    constexpr float kLayoutHeight = 100.0f;
    auto exceeds = [&](const std::wstring& text, IDWriteTextFormat* format) {
        if (text.empty() || format == nullptr) {
            return false;
        }
        Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
        if (FAILED(dwrite_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), format, kLayoutWidth, kLayoutHeight,
                                             &layout)) ||
            !layout) {
            return false;
        }
        DWRITE_TEXT_METRICS metrics{};
        if (FAILED(layout->GetMetrics(&metrics))) {
            return false;
        }
        const float width = std::max(metrics.width, metrics.widthIncludingTrailingWhitespace);
        return width > availableWidthDip + 0.5f;
    };
    return exceeds(title, titleFormat_.Get()) || exceeds(artist, artistFormat_.Get());
}

void Renderer::DrawTextBlock(const RenderFrame& frame, const ui::Layout& layout) {
    const Palette& pal = *frame.palette;
    const float alpha = layout.textAlpha;
    if (alpha <= 0.01f) {
        return;
    }
    const D2D1_RECT_F clip = layout.textClip;
    if (RectWidth(clip) <= 2.0f) {
        return;
    }

    const float cy = layout.centerY;
    const float left = layout.textFull.left;
    const float right = clip.right;
    // Vertically centred pair: 14 DIP title over 11 DIP artist.
    const D2D1_RECT_F titleRect = D2D1::RectF(left, cy - 17.5f, right, cy + 1.0f);
    const D2D1_RECT_F artistRect = D2D1::RectF(left, cy + 0.5f, right, cy + 16.5f);

    auto drawLine = [&](const std::wstring& title, const std::wstring& artist, float a) {
        if (a <= 0.005f) {
            return;
        }
        if (!title.empty()) {
            auto brush = Solid(WithAlpha(pal.textPrimary, alpha * a));
            if (brush) {
                target_->DrawText(title.c_str(), static_cast<UINT32>(title.size()), titleFormat_.Get(), titleRect, brush.Get(),
                                  D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
            }
        }
        if (!artist.empty()) {
            auto brush = Solid(WithAlpha(pal.textSecondary, alpha * a));
            if (brush) {
                target_->DrawText(artist.c_str(), static_cast<UINT32>(artist.size()), artistFormat_.Get(), artistRect, brush.Get(),
                                  D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
            }
        }
    };

    static constexpr wchar_t kIdleTitle[] = L"\u041d\u0438\u0447\u0435\u0433\u043e \u043d\u0435 \u0438\u0433\u0440\u0430\u0435\u0442";
    static constexpr wchar_t kIdleArtist[] = L"\u0417\u0430\u043f\u0443\u0441\u0442\u0438\u0442\u0435 \u042f\u043d\u0434\u0435\u043a\u0441 \u041c\u0443\u0437\u044b\u043a\u0443";

    const std::wstring newTitle = frame.hasTrack ? frame.title : std::wstring(kIdleTitle);
    const std::wstring newArtist = frame.hasTrack ? frame.artist : std::wstring(kIdleArtist);
    const float fade = std::clamp(frame.trackFade, 0.0f, 1.0f);

    target_->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if (fade < 0.999f && !frame.oldTitle.empty()) {
        drawLine(frame.oldTitle, frame.oldArtist, 1.0f - fade);
        drawLine(newTitle, newArtist, fade);
    } else {
        drawLine(newTitle, newArtist, 1.0f);
    }
    target_->PopAxisAlignedClip();
}

// ---------------------------------------------------------------------------
// Transport controls
// ---------------------------------------------------------------------------

void Renderer::ApplyIconTransform(float centerX, float centerY, float iconScale, float rotationDegrees) {
    const D2D1_MATRIX_3X2_F matrix = D2D1::Matrix3x2F::Scale(iconScale, iconScale) *
                                     D2D1::Matrix3x2F::Rotation(rotationDegrees) *
                                     D2D1::Matrix3x2F::Translation(centerX, centerY);
    target_->SetTransform(matrix);
}

void Renderer::DrawButtonBackground(const RenderFrame& frame, const D2D1_RECT_F& rect, float radius,
                                    const anim::ButtonAnimation& state, bool enabled) {
    const Palette& pal = *frame.palette;
    const float hover = enabled ? std::clamp(state.hover, 0.0f, 1.0f) : 0.0f;
    const float press = enabled ? std::clamp(state.press, 0.0f, 1.0f) : 0.0f;
    if (hover <= 0.005f && press <= 0.005f) {
        return;
    }
    const D2D1_COLOR_F mixed = MixColor(pal.hover, pal.pressed, press);
    const float alpha = std::max(hover, press) * mixed.a + 0.02f * hover;
    auto brush = Solid(WithAlpha(mixed, std::min(1.0f, alpha * (1.0f + 0.15f * press))));
    if (brush) {
        target_->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush.Get());
    }
}

void Renderer::DrawControls(const RenderFrame& frame, const ui::Layout& layout) {
    const Palette& pal = *frame.palette;
    const float cy = layout.centerY;

    const bool prevEnabled = frame.hasTrack && frame.canPrev;
    const bool nextEnabled = frame.hasTrack && frame.canNext;

    // Hit areas are 32x32 DIP, while the round hover/press backdrops keep their
    // lighter visual size.
    auto backdrop = [cy](float centerX, float size) {
        const float half = size * 0.5f;
        return D2D1::RectF(centerX - half, cy - half, centerX + half, cy + half);
    };

    // ---- Previous ----
    if (layout.prevNextAlpha > 0.01f) {
        DrawButtonBackground(frame, backdrop(layout.prevCenterX, 28.0f), 14.0f, frame.prevAnim, prevEnabled);
        if (prevIcon_) {
            const float alpha = layout.prevNextAlpha * (prevEnabled ? 1.0f : 0.42f);
            auto brush = Solid(WithAlpha(pal.icon, alpha));
            if (brush) {
                ApplyIconTransform(layout.prevCenterX, cy, 0.95f, 0.0f);
                target_->FillGeometry(prevIcon_.Get(), brush.Get());
                target_->SetTransform(D2D1::Matrix3x2F::Identity());
            }
        }
    }

    // ---- Next ----
    if (layout.prevNextAlpha > 0.01f) {
        DrawButtonBackground(frame, backdrop(layout.nextCenterX, 28.0f), 14.0f, frame.nextAnim, nextEnabled);
        if (nextIcon_) {
            const float alpha = layout.prevNextAlpha * (nextEnabled ? 1.0f : 0.42f);
            auto brush = Solid(WithAlpha(pal.icon, alpha));
            if (brush) {
                ApplyIconTransform(layout.nextCenterX, cy, 0.95f, 0.0f);
                target_->FillGeometry(nextIcon_.Get(), brush.Get());
                target_->SetTransform(D2D1::Matrix3x2F::Identity());
            }
        }
    }

    // ---- Play / Pause ----
    {
        const float pulse = std::clamp(frame.playPulse, 0.0f, 1.0f);
        if (pulse > 0.01f) {
            auto ring = Solid(WithAlpha(pal.accentBright, 0.22f * pulse));
            if (ring) {
                const D2D1_POINT_2F center = D2D1::Point2F(layout.playCenterX, cy);
                target_->FillEllipse(D2D1::Ellipse(center, 17.0f + 9.0f * (1.0f - pulse), 17.0f + 9.0f * (1.0f - pulse)),
                                     ring.Get());
            }
        }
        DrawButtonBackground(frame, layout.playButton, 17.0f, frame.playAnim, true);

        const float iconScale = (frame.isPlaying ? 1.0f : 1.04f) * (1.0f + 0.10f * pulse);
        auto brush = Solid(WithAlpha(pal.icon, 1.0f));
        if (brush) {
            ApplyIconTransform(layout.playCenterX, cy, iconScale, 0.0f);
            if (frame.isPlaying) {
                // Pause glyph: two rounded bars. Offset the pair by half its
                // width so it is optically centred in the round button.
                const D2D1_ROUNDED_RECT leftBar = D2D1::RoundedRect(D2D1::RectF(-6.6f, -8.0f, -2.3f, 8.0f), 1.7f, 1.7f);
                const D2D1_ROUNDED_RECT rightBar = D2D1::RoundedRect(D2D1::RectF(2.3f, -8.0f, 6.6f, 8.0f), 1.7f, 1.7f);
                target_->FillRoundedRectangle(leftBar, brush.Get());
                target_->FillRoundedRectangle(rightBar, brush.Get());
            } else if (playIcon_) {
                target_->FillGeometry(playIcon_.Get(), brush.Get());
            }
            target_->SetTransform(D2D1::Matrix3x2F::Identity());
        }
    }

    // ---- Chevron ----
    {
        DrawButtonBackground(frame, backdrop(layout.chevronCenterX, 26.0f), 13.0f, frame.chevronAnim, true);
        if (chevronIcon_) {
            auto brush = Solid(WithAlpha(pal.icon, 0.92f));
            if (brush) {
                ApplyIconTransform(layout.chevronCenterX, cy, 1.0f, frame.chevronRotation);
                target_->DrawGeometry(chevronIcon_.Get(), brush.Get(), 2.2f, roundStroke_.Get());
                target_->SetTransform(D2D1::Matrix3x2F::Identity());
            }
        }
    }
}

void Renderer::DrawExtras(const RenderFrame& frame, const ui::Layout& layout) {
    if (layout.extrasAlpha <= 0.01f) {
        return;
    }
    const D2D1_RECT_F clip = layout.extrasClip;
    if (RectWidth(clip) <= 1.0f) {
        return;
    }
    target_->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if (frame.showWaveform) {
        // Paused and idle share the same dimmed, static look (TZ 10.3).
        const float dim = (!frame.hasTrack || !frame.isPlaying) ? 0.62f : 1.0f;
        DrawWaveform(frame, layout, layout.waveAlpha * dim);
    }
    target_->PopAxisAlignedClip();
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------

bool Renderer::Render(const RenderFrame& frame) {
    if (!initialized_ && !Initialize()) {
        return false;
    }
    if (frame.palette == nullptr) {
        return false;
    }

    const float scale = frame.scale > 0.05f ? frame.scale : 1.0f;
    const uint32_t pixelWidth = static_cast<uint32_t>(std::max(1L, std::lround(frame.widthDip * scale)));
    const uint32_t pixelHeight = static_cast<uint32_t>(std::max(1L, std::lround(frame.heightDip * scale)));
    if (!EnsureTarget(pixelWidth, pixelHeight, scale)) {
        return false;
    }
    target_->SetDpi(96.0f * scale, 96.0f * scale);

    if (frame.animate && frame.dt > 0.0f && artFade_ < 1.0f) {
        artFade_ = std::min(1.0f, artFade_ + frame.dt / 0.26f);
        if (artFade_ >= 1.0f) {
            previousArt_.reset();
        }
    }

    target_->BeginDraw();
    target_->SetTransform(D2D1::Matrix3x2F::Identity());
    target_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

    const ui::Layout layout = ui::ComputeLayout(frame.widthDip, frame.heightDip, frame.weights, frame.expandedWidthDip,
                                                frame.showWaveform);

    DrawPanel(frame, layout);
    DrawProgress(frame, layout);
    DrawArtwork(frame, layout);
    DrawSeparators(frame, layout);
    DrawExtras(frame, layout);
    DrawTextBlock(frame, layout);
    DrawControls(frame, layout);

    const HRESULT hr = target_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        target_.Reset();
        wicBitmap_.Reset();
        targetWidth_ = targetHeight_ = 0;
        return false;
    }
    if (FAILED(hr)) {
        if (!loggedDrawError_) {
            loggedDrawError_ = true;
            Log::Error(L"Renderer: EndDraw failed: " + util::FormatHresult(hr));
        }
        return false;
    }

    WICRect rect{0, 0, static_cast<INT>(pixelWidth), static_cast<INT>(pixelHeight)};
    ComPtr<IWICBitmapLock> lock;
    if (FAILED(wicBitmap_->Lock(&rect, WICBitmapLockRead, &lock)) || !lock) {
        return false;
    }
    UINT stride = 0;
    UINT bufferSize = 0;
    BYTE* data = nullptr;
    if (FAILED(lock->GetStride(&stride)) || FAILED(lock->GetDataPointer(&bufferSize, &data)) || data == nullptr) {
        return false;
    }
    const size_t rowBytes = static_cast<size_t>(pixelWidth) * 4u;
    pixels_.resize(rowBytes * pixelHeight);
    if (stride == rowBytes) {
        std::memcpy(pixels_.data(), data, pixels_.size());
    } else {
        for (uint32_t y = 0; y < pixelHeight; ++y) {
            std::memcpy(pixels_.data() + static_cast<size_t>(y) * rowBytes, data + static_cast<size_t>(y) * stride, rowBytes);
        }
    }
    pixelWidth_ = pixelWidth;
    pixelHeight_ = pixelHeight;
    return true;
}
