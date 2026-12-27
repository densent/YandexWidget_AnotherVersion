#include "Artwork.h"

#include <windows.h>

#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>

using Microsoft::WRL::ComPtr;

namespace {

constexpr UINT kMaxArtworkDimension = 192;

ComPtr<IWICImagingFactory> CreateFactory() {
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) {
        factory.Reset();
    }
    return factory;
}

}  // namespace

std::shared_ptr<ArtworkImage> DecodeArtworkBytes(const std::vector<uint8_t>& bytes) {
    if (bytes.empty() || bytes.size() > 0xFFFFFFFFull) {
        return nullptr;
    }
    const ComPtr<IWICImagingFactory> factory = CreateFactory();
    if (!factory) {
        return nullptr;
    }

    ComPtr<IWICStream> stream;
    if (FAILED(factory->CreateStream(&stream)) || !stream) {
        return nullptr;
    }
    if (FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size())))) {
        return nullptr;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder)) || !decoder) {
        return nullptr;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame)) || !frame) {
        return nullptr;
    }
    UINT width = 0;
    UINT height = 0;
    if (FAILED(frame->GetSize(&width, &height)) || width == 0 || height == 0) {
        return nullptr;
    }

    ComPtr<IWICBitmapSource> source = frame;
    if (width > kMaxArtworkDimension || height > kMaxArtworkDimension) {
        const float factor = std::min(static_cast<float>(kMaxArtworkDimension) / static_cast<float>(width),
                                      static_cast<float>(kMaxArtworkDimension) / static_cast<float>(height));
        const UINT scaledWidth = std::max(1u, static_cast<UINT>(std::lround(width * factor)));
        const UINT scaledHeight = std::max(1u, static_cast<UINT>(std::lround(height * factor)));
        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(factory->CreateBitmapScaler(&scaler)) && scaler &&
            SUCCEEDED(scaler->Initialize(frame.Get(), scaledWidth, scaledHeight, WICBitmapInterpolationModeFant))) {
            source = scaler;
        }
    }

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) || !converter) {
        return nullptr;
    }
    if (FAILED(converter->Initialize(source.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeCustom))) {
        return nullptr;
    }
    if (FAILED(converter->GetSize(&width, &height)) || width == 0 || height == 0) {
        return nullptr;
    }

    auto artwork = std::make_shared<ArtworkImage>();
    artwork->width = width;
    artwork->height = height;
    const size_t stride = static_cast<size_t>(width) * 4u;
    artwork->pixels.resize(stride * height);
    if (FAILED(converter->CopyPixels(nullptr, static_cast<UINT>(stride), static_cast<UINT>(artwork->pixels.size()),
                                     artwork->pixels.data()))) {
        return nullptr;
    }
    return artwork;
}
