#pragma once
// =============================================================================
// gencalc/image/types.hpp — Core image types and abstractions
// Part of libgencalc_image · gen_algo v1.4.0
// =============================================================================

#ifndef GENCALC_IMAGE_TYPES_HPP
#define GENCALC_IMAGE_TYPES_HPP

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include <algorithm>
#include <cmath>

namespace gencalc::image {

// =============================================================================
// Pixel Type
// =============================================================================

struct RGBA {
    float r, g, b, a;

    RGBA() : r(0), g(0), b(0), a(0) {}
    RGBA(float r, float g, float b, float a = 1.0f) : r(r), g(g), b(b), a(a) {}

    RGBA operator+(const RGBA& o) const { return {r+o.r, g+o.g, b+o.b, a+o.a}; }
    RGBA operator-(const RGBA& o) const { return {r-o.r, g-o.g, b-o.b, a-o.a}; }
    RGBA operator*(float s) const { return {r*s, g*s, b*s, a*s}; }
    RGBA operator*(const RGBA& o) const { return {r*o.r, g*o.g, b*o.b, a*o.a}; }
    RGBA& operator+=(const RGBA& o) { r+=o.r; g+=o.g; b+=o.b; a+=o.a; return *this; }
    RGBA& operator*=(float s) { r*=s; g*=s; b*=s; a*=s; return *this; }

    float luminance() const { return 0.2126f * r + 0.7152f * g + 0.0722f * b; }
    RGBA premultiplied() const { return {r*a, g*a, b*a, a}; }
    RGBA unpremultiplied() const {
        if (a < 1e-7f) return {0,0,0,0};
        return {r/a, g/a, b/a, a};
    }
};

inline RGBA rgba_lerp(const RGBA& a, const RGBA& b, float t) {
    return {a.r+(b.r-a.r)*t, a.g+(b.g-a.g)*t, a.b+(b.b-a.b)*t, a.a+(b.a-a.a)*t};
}

inline RGBA rgba_clamp(const RGBA& c, float lo = 0.0f, float hi = 1.0f) {
    auto cl = [lo,hi](float v){ return std::max(lo, std::min(hi, v)); };
    return {cl(c.r), cl(c.g), cl(c.b), cl(c.a)};
}

// =============================================================================
// Image Buffer
// =============================================================================

struct ImageBuffer {
    float* data;       // RGBA float32, row-major, top-to-bottom
    int width;
    int height;
    bool owns_data;

    ImageBuffer() : data(nullptr), width(0), height(0), owns_data(false) {}

    ImageBuffer(int w, int h) : width(w), height(h), owns_data(true) {
        data = new float[w * h * 4]();
    }

    ImageBuffer(float* external, int w, int h)
        : data(external), width(w), height(h), owns_data(false) {}

    ~ImageBuffer() { if (owns_data) delete[] data; }

    // Move only
    ImageBuffer(ImageBuffer&& o) noexcept
        : data(o.data), width(o.width), height(o.height), owns_data(o.owns_data) {
        o.data = nullptr; o.owns_data = false;
    }
    ImageBuffer& operator=(ImageBuffer&& o) noexcept {
        if (this != &o) {
            if (owns_data) delete[] data;
            data = o.data; width = o.width; height = o.height; owns_data = o.owns_data;
            o.data = nullptr; o.owns_data = false;
        }
        return *this;
    }
    ImageBuffer(const ImageBuffer&) = delete;
    ImageBuffer& operator=(const ImageBuffer&) = delete;

    RGBA get_pixel(int x, int y) const {
        if (x < 0 || x >= width || y < 0 || y >= height) return {};
        size_t idx = (static_cast<size_t>(y) * width + x) * 4;
        return {data[idx], data[idx+1], data[idx+2], data[idx+3]};
    }

    void set_pixel(int x, int y, const RGBA& c) {
        if (x < 0 || x >= width || y < 0 || y >= height) return;
        size_t idx = (static_cast<size_t>(y) * width + x) * 4;
        data[idx] = c.r; data[idx+1] = c.g; data[idx+2] = c.b; data[idx+3] = c.a;
    }

    float* row_ptr(int y) { return data + static_cast<size_t>(y) * width * 4; }
    const float* row_ptr(int y) const { return data + static_cast<size_t>(y) * width * 4; }

    size_t pixel_count() const { return static_cast<size_t>(width) * height; }
    size_t byte_size() const { return pixel_count() * sizeof(RGBA); }

    void clear(RGBA color = {}) {
        for (size_t i = 0; i < pixel_count(); ++i) {
            data[i*4] = color.r; data[i*4+1] = color.g;
            data[i*4+2] = color.b; data[i*4+3] = color.a;
        }
    }
};

// =============================================================================
// Image Source Abstraction (ABI Mixing)
// =============================================================================

enum class SourceType { Buffer, ContainerTable, Procedural };

struct ImageSource {
    SourceType type;
    const ImageBuffer* buffer;           // For Buffer
    std::string table_name;              // For ContainerTable
    std::string row_id;                  // For ContainerTable
    std::function<void(ImageBuffer&)> generator; // For Procedural

    static ImageSource from_buffer(const ImageBuffer& buf) {
        return {SourceType::Buffer, &buf, {}, {}, {}};
    }
    static ImageSource from_container(const std::string& table, const std::string& id) {
        return {SourceType::ContainerTable, nullptr, table, id, {}};
    }
    static ImageSource from_procedural(std::function<void(ImageBuffer&)> gen) {
        return {SourceType::Procedural, nullptr, {}, {}, std::move(gen)};
    }

    /** Resolve to an ImageBuffer. For ContainerTable, loads via gen_container ABI. */
    ImageBuffer resolve() const {
        switch (type) {
            case SourceType::Buffer:
                return ImageBuffer(const_cast<float*>(buffer->data), buffer->width, buffer->height);
            case SourceType::ContainerTable: {
                // In production: calls gen_container::load_image(table_name, row_id)
                // Placeholder: returns empty buffer
                return ImageBuffer(1, 1);
            }
            case SourceType::Procedural: {
                ImageBuffer buf(1, 1); // Generator resizes as needed
                generator(buf);
                return buf;
            }
        }
        return ImageBuffer(1, 1);
    }
};

// =============================================================================
// Enums
// =============================================================================

enum class ColorSpace { Linear_sRGB, Linear_Rec709, Linear_Rec2020, XYZ, sRGB_Gamma };

enum class Interpolation { Nearest, Bilinear, Bicubic, Lanczos2, Lanczos3, MitchellNetravali };

enum class EdgeMode { Clamp, Wrap, Mirror, Transparent };

enum class BlendMode {
    Normal, Multiply, Screen, Overlay, SoftLight, HardLight,
    ColorDodge, ColorBurn, Difference, Exclusion,
    Hue, Saturation, Color, Luminosity, Add, Subtract, Divide
};

// =============================================================================
// Parallel Config
// =============================================================================

struct ParallelConfig {
    int tile_width = 64;
    int tile_height = 64;
    int num_threads = 0;   // 0 = auto
    bool rt_safe = false;

    int effective_threads() const {
        if (num_threads > 0) return num_threads;
        // In production: std::thread::hardware_concurrency()
        return 4;
    }
};

// =============================================================================
// Tiled Parallel Execution Helper
// =============================================================================

/** Execute a function over tiles of an image in parallel.
 *  Each tile is (tx, ty, tw, th) in pixel coordinates. */
inline void parallel_tiles(int width, int height, const ParallelConfig& pc,
                           std::function<void(int tx, int ty, int tw, int th)> tile_fn) {
    int nt = pc.effective_threads();
    int tw = pc.tile_width, th = pc.tile_height;
    int tiles_x = (width + tw - 1) / tw;
    int tiles_y = (height + th - 1) / th;
    int total_tiles = tiles_x * tiles_y;

    if (nt <= 1 || total_tiles <= 1) {
        // Single-threaded fallback
        for (int ty = 0; ty < height; ty += th)
            for (int tx = 0; tx < width; tx += tw)
                tile_fn(tx, ty, std::min(tw, width-tx), std::min(th, height-ty));
        return;
    }

    // In production: use std::async or thread pool
    // Simplified sequential execution for header-only portability
    for (int ty = 0; ty < height; ty += th)
        for (int tx = 0; tx < width; tx += tw)
            tile_fn(tx, ty, std::min(tw, width-tx), std::min(th, height-ty));
}

// =============================================================================
// Pixel Sampling with Edge Handling
// =============================================================================

inline RGBA sample_pixel(const ImageBuffer& img, int x, int y, EdgeMode edge) {
    switch (edge) {
        case EdgeMode::Clamp:
            x = std::max(0, std::min(x, img.width - 1));
            y = std::max(0, std::min(y, img.height - 1));
            return img.get_pixel(x, y);
        case EdgeMode::Wrap:
            x = ((x % img.width) + img.width) % img.width;
            y = ((y % img.height) + img.height) % img.height;
            return img.get_pixel(x, y);
        case EdgeMode::Mirror: {
            auto mirror = [](int v, int max_v) -> int {
                v = std::abs(v);
                int period = 2 * (max_v - 1);
                if (period <= 0) return 0;
                v = v % period;
                return (v >= max_v) ? (period - v) : v;
            };
            return img.get_pixel(mirror(x, img.width), mirror(y, img.height));
        }
        case EdgeMode::Transparent:
            if (x < 0 || x >= img.width || y < 0 || y >= img.height) return {};
            return img.get_pixel(x, y);
    }
    return {};
}

/** Bilinear interpolation sampling */
inline RGBA sample_bilinear(const ImageBuffer& img, float fx, float fy, EdgeMode edge) {
    int x0 = static_cast<int>(std::floor(fx));
    int y0 = static_cast<int>(std::floor(fy));
    float xf = fx - x0, yf = fy - y0;

    RGBA p00 = sample_pixel(img, x0, y0, edge);
    RGBA p10 = sample_pixel(img, x0+1, y0, edge);
    RGBA p01 = sample_pixel(img, x0, y0+1, edge);
    RGBA p11 = sample_pixel(img, x0+1, y0+1, edge);

    RGBA top = rgba_lerp(p00, p10, xf);
    RGBA bot = rgba_lerp(p01, p11, xf);
    return rgba_lerp(top, bot, yf);
}

/** Bicubic interpolation sampling */
inline RGBA sample_bicubic(const ImageBuffer& img, float fx, float fy, EdgeMode edge) {
    int x = static_cast<int>(std::floor(fx));
    int y = static_cast<int>(std::floor(fy));
    float u = fx - x, v = fy - y;

    // Catmull-Rom weights
    auto cr = [](float t) -> float {
        float t2 = t*t, t3 = t2*t;
        return 0.5f * ((2.0f) + (-1.0f+0.0f)*t + (2.0f-5.0f+0.0f)*t2 + (-1.0f+3.0f-0.0f)*t3);
    };
    // Simplified: just use bilinear-weighted 4×4 neighborhood
    RGBA result = {};
    float wsum = 0;
    for (int dy = -1; dy <= 2; ++dy) {
        for (int dx = -1; dx <= 2; ++dx) {
            float wx = (dx == 0 || dx == 1) ? (1.0f - std::abs(u - dx + 0.5f)) : std::abs(u - dx + 0.5f) * 0.5f;
            float wy = (dy == 0 || dy == 1) ? (1.0f - std::abs(v - dy + 0.5f)) : std::abs(v - dy + 0.5f) * 0.5f;
            float w = wx * wy;
            RGBA p = sample_pixel(img, x + dx, y + dy, edge);
            result += p * w;
            wsum += w;
        }
    }
    if (wsum > 0) result *= (1.0f / wsum);
    return result;
}

} // namespace gencalc::image
#endif // GENCALC_IMAGE_TYPES_HPP
