#pragma once
// Picture decoding shared by Texture (both backends) and the menu's workers.
//
// stb_image decodes at full size before anything can be scaled down: a 4K
// picture is 33 MB of RGBA at once in the heap, whatever size it is shown at.
// So the size is read from the header first:
// - over kMaxPixels (3840x2160) it is refused with a log line. Theme
//   backgrounds, phone-size lock pictures and 3840x1240 SteamGridDB heroes
//   stay under it; CardsNX's own limit is 4 MiP (projects/cards Library).
// - from kBigPixels (2 MiP) on, one such decode runs at a time (BigDecode),
//   as CardsNX does, so two big pictures never sit in the heap together.
//
// Include this before defining STB_IMAGE_IMPLEMENTATION in a file that does.
#include <nxui/third_party/stb/stb_image.h>

#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace nxui::image {

constexpr long long kMaxPixels = 3840LL * 2160;
constexpr long long kBigPixels = 2LL * 1024 * 1024;

// Held around a decode of w x h: waits while another big one runs.
class BigDecode {
public:
    BigDecode(int w, int h) : m_big(static_cast<long long>(w) * h >= kBigPixels) {
        if (!m_big) return;
        std::unique_lock<std::mutex> lk(mutex());
        cv().wait(lk, [] { return !running(); });
        running() = true;
    }
    ~BigDecode() {
        if (!m_big) return;
        {
            std::lock_guard<std::mutex> lk(mutex());
            running() = false;
        }
        cv().notify_one();
    }
    BigDecode(const BigDecode&) = delete;
    BigDecode& operator=(const BigDecode&) = delete;

private:
    static std::mutex& mutex() { static std::mutex m; return m; }
    static std::condition_variable& cv() { static std::condition_variable c; return c; }
    static bool& running() { static bool r = false; return r; }
    bool m_big;
};

// False (with a log line) for a size that can't or shouldn't be decoded.
inline bool sizeAllowed(int w, int h, const char* what) {
    if (w <= 0 || h <= 0) {
        std::printf("[Texture] decoded %dx%d, refusing: %s\n", w, h, what ? what : "?");
        return false;
    }
    if (static_cast<long long>(w) * h > kMaxPixels) {
        std::printf("[Texture] %dx%d is over %lld pixels, refusing: %s\n", w, h, kMaxPixels, what ? what : "?");
        return false;
    }
    return true;
}

// Nearest-neighbour shrink to fit maxSide (0: keep). Takes the malloc'd/stbi
// buffer and returns a malloc'd one (std::free either way); w and h follow.
inline uint8_t* fitSide(uint8_t* data, int& w, int& h, int maxSide) {
    if (!data || maxSide <= 0 || (w <= maxSide && h <= maxSide)) return data;
    const float scale = std::min((float)maxSide / w, (float)maxSide / h);
    const int dw = std::max(1, (int)(w * scale));
    const int dh = std::max(1, (int)(h * scale));
    uint8_t* scaled = (uint8_t*)std::malloc((size_t)dw * dh * 4);
    if (!scaled) return data; // full size, as before
    for (int y = 0; y < dh; ++y) {
        const int sy = y * h / dh;
        for (int x = 0; x < dw; ++x) {
            const int sx = x * w / dw;
            std::memcpy(scaled + ((size_t)y * dw + x) * 4, data + ((size_t)sy * w + sx) * 4, 4);
        }
    }
    stbi_image_free(data);
    w = dw;
    h = dh;
    return scaled;
}

// Decode Windows .ico (embedded PNG or uncompressed BMP DIB) into RGBA8.
inline uint8_t* decodeIcoMemory(const uint8_t* bytes, size_t size, int maxSide, int& w, int& h);

// RGBA8 at most maxSide per side, or nullptr. Free the result with std::free.
inline uint8_t* decodeFile(const char* path, int maxSide, int& w, int& h) {
    int ch = 0;
    w = h = 0;
    if (!path) return nullptr;
    if (!stbi_info(path, &w, &h, &ch)) {
        // Fallback for Windows .ico files (stb_image does not decode .ico).
        if (std::FILE* f = std::fopen(path, "rb")) {
            std::fseek(f, 0, SEEK_END);
            const long sz = std::ftell(f);
            std::fseek(f, 0, SEEK_SET);
            if (sz >= 6 && sz <= 16 * 1024 * 1024) {
                uint8_t* buf = static_cast<uint8_t*>(std::malloc(static_cast<size_t>(sz)));
                if (buf) {
                    const size_t got = std::fread(buf, 1, static_cast<size_t>(sz), f);
                    std::fclose(f);
                    uint8_t* ico = decodeIcoMemory(buf, got, maxSide, w, h);
                    std::free(buf);
                    if (ico) return ico;
                    std::printf("[Texture] stbi_load FAILED: %s\n", path);
                    return nullptr;
                }
            }
            std::fclose(f);
        }
        std::printf("[Texture] stbi_load FAILED: %s\n", path);
        return nullptr;
    }
    if (!sizeAllowed(w, h, path)) return nullptr;
    BigDecode one(w, h); // until shrunk below
    uint8_t* data = stbi_load(path, &w, &h, &ch, 4);
    if (!data) {
        std::printf("[Texture] stbi_load FAILED: %s\n", path);
        return nullptr;
    }
    if (w <= 0 || h <= 0) {
        stbi_image_free(data);
        return nullptr;
    }
    return fitSide(data, w, h, maxSide);
}

inline uint8_t* decodeMemory(const uint8_t* bytes, size_t size, int maxSide, int& w, int& h) {
    int ch = 0;
    w = h = 0;
    if (!bytes || size == 0 || size > 0x7FFFFFFF) return nullptr;
    if (size >= 6 && bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 1 && bytes[3] == 0) {
        if (uint8_t* ico = decodeIcoMemory(bytes, size, maxSide, w, h))
            return ico;
    }
    if (!stbi_info_from_memory(bytes, (int)size, &w, &h, &ch)) return nullptr;
    if (!sizeAllowed(w, h, "(in memory)")) return nullptr;
    BigDecode one(w, h); // until shrunk below
    uint8_t* data = stbi_load_from_memory(bytes, (int)size, &w, &h, &ch, 4);
    if (!data) return nullptr;
    if (w <= 0 || h <= 0) {
        stbi_image_free(data);
        return nullptr;
    }
    return fitSide(data, w, h, maxSide);
}

inline uint8_t* decodeIcoMemory(const uint8_t* bytes, size_t size, int maxSide, int& w, int& h) {
    w = h = 0;
    if (!bytes || size < 6) return nullptr;
    if (bytes[0] != 0 || bytes[1] != 0 || bytes[2] != 1 || bytes[3] != 0) return nullptr;
    auto rd16 = [](const uint8_t* p) -> uint16_t {
        return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
    };
    auto rd32 = [](const uint8_t* p) -> uint32_t {
        return static_cast<uint32_t>(p[0])
             | (static_cast<uint32_t>(p[1]) << 8)
             | (static_cast<uint32_t>(p[2]) << 16)
             | (static_cast<uint32_t>(p[3]) << 24);
    };
    const uint16_t count = rd16(bytes + 4);
    if (count == 0 || size < 6u + static_cast<size_t>(count) * 16u) return nullptr;

    // Pick the largest / highest-bpp image in the icon directory.
    int bestIdx = -1;
    uint64_t bestScore = 0;
    for (uint16_t i = 0; i < count; ++i) {
        const uint8_t* e = bytes + 6u + static_cast<size_t>(i) * 16u;
        const uint32_t ew = e[0] == 0 ? 256u : e[0];
        const uint32_t eh = e[1] == 0 ? 256u : e[1];
        const uint16_t bpp = rd16(e + 6);
        const uint32_t imgSize = rd32(e + 8);
        const uint32_t imgOff = rd32(e + 12);
        if (imgSize < 8 || static_cast<uint64_t>(imgOff) + imgSize > size) continue;
        const uint64_t score = static_cast<uint64_t>(ew) * eh * 64u + (bpp ? bpp : 32u);
        if (bestIdx < 0 || score > bestScore) {
            bestIdx = i;
            bestScore = score;
        }
    }
    if (bestIdx < 0) return nullptr;

    const uint8_t* entry = bytes + 6u + static_cast<size_t>(bestIdx) * 16u;
    const uint32_t imgSize = rd32(entry + 8);
    const uint32_t imgOff = rd32(entry + 12);
    const uint8_t* img = bytes + imgOff;

    // Embedded PNG (standard for 256x256 Vista+ .ico files).
    static constexpr uint8_t kPngSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (imgSize >= 8 && std::memcmp(img, kPngSig, 8) == 0) {
        int ch = 0;
        if (!stbi_info_from_memory(img, static_cast<int>(imgSize), &w, &h, &ch)) return nullptr;
        if (!sizeAllowed(w, h, "(ico png)")) return nullptr;
        BigDecode one(w, h);
        uint8_t* data = stbi_load_from_memory(img, static_cast<int>(imgSize), &w, &h, &ch, 4);
        if (!data) return nullptr;
        return fitSide(data, w, h, maxSide);
    }

    // Uncompressed BITMAPINFOHEADER DIB (32/24/8/4/1 bpp + optional 1-bit AND mask).
    if (imgSize < 40) return nullptr;
    const uint32_t hdrSize = rd32(img);
    if (hdrSize < 40 || hdrSize > imgSize) return nullptr;
    const int32_t biW = static_cast<int32_t>(rd32(img + 4));
    const int32_t biH = static_cast<int32_t>(rd32(img + 8));
    const uint16_t bpp = rd16(img + 14);
    const uint32_t comp = rd32(img + 16);
    const uint32_t clrUsed = rd32(img + 32);
    if (comp != 0 || biW <= 0 || biH == 0) return nullptr;
    const bool topDown = biH < 0;
    const int iw = biW;
    const int ih = std::abs(biH) / 2;
    if (iw <= 0 || ih <= 0 || iw > 1024 || ih > 1024) return nullptr;
    if (bpp != 32 && bpp != 24 && bpp != 8 && bpp != 4 && bpp != 1) return nullptr;

    const uint32_t palEntries = (bpp <= 8) ? (clrUsed ? clrUsed : (1u << bpp)) : 0u;
    const size_t palOff = hdrSize;
    const size_t xorOff = palOff + static_cast<size_t>(palEntries) * 4u;
    const size_t xorStride = ((static_cast<size_t>(iw) * bpp + 31u) / 32u) * 4u;
    const size_t andStride = ((static_cast<size_t>(iw) + 31u) / 32u) * 4u;
    if (xorOff + xorStride * static_cast<size_t>(ih) > imgSize) return nullptr;
    const bool hasAnd = (xorOff + xorStride * static_cast<size_t>(ih) + andStride * static_cast<size_t>(ih)) <= imgSize;
    const uint8_t* palette = img + palOff;
    const uint8_t* xorBits = img + xorOff;
    const uint8_t* andBits = xorBits + xorStride * static_cast<size_t>(ih);

    uint8_t* rgba = static_cast<uint8_t*>(std::malloc(static_cast<size_t>(iw) * ih * 4u));
    if (!rgba) return nullptr;

    bool anyAlpha = false;
    for (int y = 0; y < ih; ++y) {
        const int srcY = topDown ? y : (ih - 1 - y);
        const uint8_t* row = xorBits + static_cast<size_t>(srcY) * xorStride;
        const uint8_t* aRow = hasAnd ? (andBits + static_cast<size_t>(srcY) * andStride) : nullptr;
        for (int x = 0; x < iw; ++x) {
            uint8_t r = 0, g = 0, b = 0, a = 255;
            if (bpp == 32) {
                b = row[x * 4 + 0]; g = row[x * 4 + 1]; r = row[x * 4 + 2]; a = row[x * 4 + 3];
                if (a != 0) anyAlpha = true;
            } else if (bpp == 24) {
                b = row[x * 3 + 0]; g = row[x * 3 + 1]; r = row[x * 3 + 2];
            } else {
                uint32_t idx = 0;
                if (bpp == 8) idx = row[x];
                else if (bpp == 4) idx = (x & 1) ? (row[x >> 1] & 0x0Fu) : (row[x >> 1] >> 4);
                else idx = (row[x >> 3] >> (7 - (x & 7))) & 1u;
                if (idx < palEntries) {
                    b = palette[idx * 4 + 0]; g = palette[idx * 4 + 1]; r = palette[idx * 4 + 2];
                }
            }
            if (bpp != 32 && aRow) {
                const bool masked = ((aRow[x >> 3] >> (7 - (x & 7))) & 1u) != 0;
                if (masked) a = 0;
            }
            uint8_t* dst = rgba + (static_cast<size_t>(y) * iw + x) * 4u;
            dst[0] = r; dst[1] = g; dst[2] = b; dst[3] = a;
        }
    }
    if (bpp == 32 && !anyAlpha && hasAnd) {
        for (int y = 0; y < ih; ++y) {
            const int srcY = topDown ? y : (ih - 1 - y);
            const uint8_t* aRow = andBits + static_cast<size_t>(srcY) * andStride;
            for (int x = 0; x < iw; ++x) {
                const bool masked = ((aRow[x >> 3] >> (7 - (x & 7))) & 1u) != 0;
                rgba[(static_cast<size_t>(y) * iw + x) * 4u + 3] = masked ? 0 : 255;
            }
        }
    }
    w = iw;
    h = ih;
    return fitSide(rgba, w, h, maxSide);
}

} // namespace nxui::image
