#pragma once

#include <cstdint>
#include <memory>
#include <vector>

// Decoded, down-scaled cover art in premultiplied BGRA (DXGI_FORMAT_B8G8R8A8_UNORM).
// Decoding happens on the GSMTC worker thread, so the UI thread only ever
// uploads ready pixels into a Direct2D bitmap.
struct ArtworkImage {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> pixels;
};

// Decodes PNG/JPEG/... bytes into an ArtworkImage using WIC. Longest side is
// capped at 192 px (the cover is shown at 36 DIP). Returns nullptr on failure.
// The calling thread must have COM initialized.
std::shared_ptr<ArtworkImage> DecodeArtworkBytes(const std::vector<uint8_t>& bytes);
