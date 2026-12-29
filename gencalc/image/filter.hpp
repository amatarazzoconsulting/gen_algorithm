#pragma once
// =============================================================================
// gencalc/image/filter.hpp — Blur, sharpen, edge detection, morphology, denoise
// Part of libgencalc_image · gen_algo v1.4.0
// =============================================================================

#ifndef GENCALC_IMAGE_FILTER_HPP
#define GENCALC_IMAGE_FILTER_HPP

#include <gencalc/image/types.hpp>
#include <cmath>
#include <vector>
#include <algorithm>
#include <numeric>

namespace gencalc::image::filter {

// =============================================================================
// Box Blur (O(1) per pixel via summed area table)
// =============================================================================

inline void box_blur(const ImageBuffer& src, ImageBuffer& dst, int radius,
                     const ParallelConfig& pc = {}) {
    if (radius <= 0) { /* copy */ return; }
    int w = src.width, h = src.height;
    dst = ImageBuffer(w, h);

    // Horizontal pass into temp
    std::vector<float> temp(w * h * 4);
    int diameter = 2 * radius + 1;

    for (int y = 0; y < h; ++y) {
        for (int c = 0; c < 4; ++c) {
            float sum = 0;
            // Initialize window
            for (int kx = -radius; kx <= radius; ++kx) {
                int sx = std::max(0, std::min(kx, w - 1));
                sum += src.row_ptr(y)[sx * 4 + c];
            }
            temp[(y * w + 0) * 4 + c] = sum / diameter;
            // Slide window
            for (int x = 1; x < w; ++x) {
                int add_x = std::min(x + radius, w - 1);
                int rem_x = std::max(x - radius - 1, 0);
                sum += src.row_ptr(y)[add_x * 4 + c] - src.row_ptr(y)[rem_x * 4 + c];
                temp[(y * w + x) * 4 + c] = sum / diameter;
            }
        }
    }

    // Vertical pass
    for (int x = 0; x < w; ++x) {
        for (int c = 0; c < 4; ++c) {
            float sum = 0;
            for (int ky = -radius; ky <= radius; ++ky) {
                int sy = std::max(0, std::min(ky, h - 1));
                sum += temp[(sy * w + x) * 4 + c];
            }
            dst.row_ptr(0)[x * 4 + c] = sum / diameter;
            for (int y = 1; y < h; ++y) {
                int add_y = std::min(y + radius, h - 1);
                int rem_y = std::max(y - radius - 1, 0);
                sum += temp[(add_y * w + x) * 4 + c] - temp[(rem_y * w + x) * 4 + c];
                dst.row_ptr(y)[x * 4 + c] = sum / diameter;
            }
        }
    }
}

// =============================================================================
// Gaussian Blur (IIR approximation, RT-safe)
// =============================================================================

inline void gaussian_blur(const ImageBuffer& src, ImageBuffer& dst, float sigma,
                          const ParallelConfig& pc = {}) {
    if (sigma <= 0.01f) { dst = ImageBuffer(src.width, src.height); std::memcpy(dst.data, src.data, src.byte_size()); return; }

    int w = src.width, h = src.height;
    dst = ImageBuffer(w, h);

    // IIR Gaussian approximation coefficients (Young-Vliet)
    float nsigma = sigma;
    float alpha = 1.0f;
    if (nsigma >= 0.5f) {
        float d = std::sqrt((nsigma * nsigma) * 4.0f + 1.0f) - 1.0f;
        alpha = 1.0f / (1.0f + d);
    }

    // Horizontal pass
    std::vector<float> temp(w * h * 4);
    for (int y = 0; y < h; ++y) {
        for (int c = 0; c < 4; ++c) {
            // Forward pass
            float prev = src.row_ptr(y)[c];
            for (int x = 0; x < w; ++x) {
                float cur = src.row_ptr(y)[x * 4 + c];
                prev = alpha * cur + (1.0f - alpha) * prev;
                temp[(y * w + x) * 4 + c] = prev;
            }
            // Backward pass
            prev = temp[(y * w + w - 1) * 4 + c];
            for (int x = w - 1; x >= 0; --x) {
                float cur = temp[(y * w + x) * 4 + c];
                prev = alpha * cur + (1.0f - alpha) * prev;
                temp[(y * w + x) * 4 + c] = prev;
            }
        }
    }

    // Vertical pass
    for (int x = 0; x < w; ++x) {
        for (int c = 0; c < 4; ++c) {
            float prev = temp[x * 4 + c];
            for (int y = 0; y < h; ++y) {
                float cur = temp[(y * w + x) * 4 + c];
                prev = alpha * cur + (1.0f - alpha) * prev;
                dst.row_ptr(y)[x * 4 + c] = prev;
            }
            prev = dst.row_ptr(h-1)[x * 4 + c];
            for (int y = h - 1; y >= 0; --y) {
                float cur = dst.row_ptr(y)[x * 4 + c];
                prev = alpha * cur + (1.0f - alpha) * prev;
                dst.row_ptr(y)[x * 4 + c] = prev;
            }
        }
    }
}

// =============================================================================
// Unsharp Mask
// =============================================================================

inline void unsharp_mask(const ImageBuffer& src, ImageBuffer& dst,
                         float radius, float amount, float threshold,
                         const ParallelConfig& pc = {}) {
    ImageBuffer blurred;
    gaussian_blur(src, blurred, radius, pc);

    int w = src.width, h = src.height;
    dst = ImageBuffer(w, h);

    parallel_tiles(w, h, pc, [&](int tx, int ty, int tw, int th) {
        for (int y = ty; y < ty + th; ++y) {
            for (int x = tx; x < tx + tw; ++x) {
                RGBA orig = src.get_pixel(x, y);
                RGBA blur = blurred.get_pixel(x, y);
                RGBA diff = orig - blur;
                float lum_diff = std::abs(diff.luminance());
                if (lum_diff > threshold) {
                    RGBA sharp = orig + diff * amount;
                    dst.set_pixel(x, y, rgba_clamp(sharp, 0.0f, 10.0f));
                } else {
                    dst.set_pixel(x, y, orig);
                }
            }
        }
    });
}

// =============================================================================
// Sobel Edge Detection
// =============================================================================

inline void sobel(const ImageBuffer& src, ImageBuffer& dst,
                  const ParallelConfig& pc = {}) {
    int w = src.width, h = src.height;
    dst = ImageBuffer(w, h);

    parallel_tiles(w, h, pc, [&](int tx, int ty, int tw, int th) {
        for (int y = ty; y < ty + th; ++y) {
            for (int x = tx; x < tx + tw; ++x) {
                float lum[3][3];
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        lum[dy+1][dx+1] = sample_pixel(src, x+dx, y+dy, EdgeMode::Clamp).luminance();

                float gx = -lum[0][0] + lum[0][2] - 2*lum[1][0] + 2*lum[1][2] - lum[2][0] + lum[2][2];
                float gy = -lum[0][0] - 2*lum[0][1] - lum[0][2] + lum[2][0] + 2*lum[2][1] + lum[2][2];
                float mag = std::sqrt(gx*gx + gy*gy);
                mag = std::min(mag, 1.0f);
                dst.set_pixel(x, y, {mag, mag, mag, 1.0f});
            }
        }
    });
}

// =============================================================================
// Median Filter
// =============================================================================

inline void median_filter(const ImageBuffer& src, ImageBuffer& dst, int radius,
                          const ParallelConfig& pc = {}) {
    int w = src.width, h = src.height;
    dst = ImageBuffer(w, h);

    parallel_tiles(w, h, pc, [&](int tx, int ty, int tw, int th) {
        std::vector<float> window;
        for (int y = ty; y < ty + th; ++y) {
            for (int x = tx; x < tx + tw; ++x) {
                window.clear();
                for (int dy = -radius; dy <= radius; ++dy)
                    for (int dx = -radius; dx <= radius; ++dx)
                        window.push_back(sample_pixel(src, x+dx, y+dy, EdgeMode::Clamp).luminance());
                std::nth_element(window.begin(), window.begin() + window.size()/2, window.end());
                float med = window[window.size()/2];
                dst.set_pixel(x, y, {med, med, med, src.get_pixel(x,y).a});
            }
        }
    });
}

// =============================================================================
// Bilateral Filter
// =============================================================================

inline void bilateral_filter(const ImageBuffer& src, ImageBuffer& dst,
                             float spatial_sigma, float range_sigma,
                             const ParallelConfig& pc = {}) {
    int w = src.width, h = src.height;
    dst = ImageBuffer(w, h);
    int radius = static_cast<int>(std::ceil(spatial_sigma * 2.5f));

    parallel_tiles(w, h, pc, [&](int tx, int ty, int tw, int th) {
        for (int y = ty; y < ty + th; ++y) {
            for (int x = tx; x < tx + tw; ++x) {
                RGBA center = src.get_pixel(x, y);
                RGBA sum = {};
                float wsum = 0;
                for (int dy = -radius; dy <= radius; ++dy) {
                    for (int dx = -radius; dx <= radius; ++dx) {
                        RGBA neighbor = sample_pixel(src, x+dx, y+dy, EdgeMode::Clamp);
                        float spatial_dist = dx*dx + dy*dy;
                        float range_dist = (center.r-neighbor.r)*(center.r-neighbor.r)
                                         + (center.g-neighbor.g)*(center.g-neighbor.g)
                                         + (center.b-neighbor.b)*(center.b-neighbor.b);
                        float weight = std::exp(-spatial_dist/(2*spatial_sigma*spatial_sigma)
                                              -range_dist/(2*range_sigma*range_sigma));
                        sum += neighbor * weight;
                        wsum += weight;
                    }
                }
                if (wsum > 0) sum *= (1.0f / wsum);
                dst.set_pixel(x, y, sum);
            }
        }
    });
}

// =============================================================================
// Morphological Operations
// =============================================================================

inline void erode(const ImageBuffer& src, ImageBuffer& dst, int radius,
                  const ParallelConfig& pc = {}) {
    int w = src.width, h = src.height;
    dst = ImageBuffer(w, h);
    parallel_tiles(w, h, pc, [&](int tx, int ty, int tw, int th) {
        for (int y = ty; y < ty + th; ++y) {
            for (int x = tx; x < tx + tw; ++x) {
                RGBA min_c = {1e30f, 1e30f, 1e30f, 1e30f};
                for (int dy = -radius; dy <= radius; ++dy)
                    for (int dx = -radius; dx <= radius; ++dx) {
                        RGBA p = sample_pixel(src, x+dx, y+dy, EdgeMode::Clamp);
                        min_c.r = std::min(min_c.r, p.r);
                        min_c.g = std::min(min_c.g, p.g);
                        min_c.b = std::min(min_c.b, p.b);
                        min_c.a = std::min(min_c.a, p.a);
                    }
                dst.set_pixel(x, y, min_c);
            }
        }
    });
}

inline void dilate(const ImageBuffer& src, ImageBuffer& dst, int radius,
                   const ParallelConfig& pc = {}) {
    int w = src.width, h = src.height;
    dst = ImageBuffer(w, h);
    parallel_tiles(w, h, pc, [&](int tx, int ty, int tw, int th) {
        for (int y = ty; y < ty + th; ++y) {
            for (int x = tx; x < tx + tw; ++x) {
                RGBA max_c = {-1e30f, -1e30f, -1e30f, -1e30f};
                for (int dy = -radius; dy <= radius; ++dy)
                    for (int dx = -radius; dx <= radius; ++dx) {
                        RGBA p = sample_pixel(src, x+dx, y+dy, EdgeMode::Clamp);
                        max_c.r = std::max(max_c.r, p.r);
                        max_c.g = std::max(max_c.g, p.g);
                        max_c.b = std::max(max_c.b, p.b);
                        max_c.a = std::max(max_c.a, p.a);
                    }
                dst.set_pixel(x, y, max_c);
            }
        }
    });
}

inline void morph_open(const ImageBuffer& src, ImageBuffer& dst, int radius,
                       const ParallelConfig& pc = {}) {
    ImageBuffer temp;
    erode(src, temp, radius, pc);
    dilate(temp, dst, radius, pc);
}

inline void morph_close(const ImageBuffer& src, ImageBuffer& dst, int radius,
                        const ParallelConfig& pc = {}) {
    ImageBuffer temp;
    dilate(src, temp, radius, pc);
    erode(temp, dst, radius, pc);
}

inline void morph_gradient(const ImageBuffer& src, ImageBuffer& dst, int radius,
                           const ParallelConfig& pc = {}) {
    ImageBuffer eroded, dilated;
    erode(src, eroded, radius, pc);
    dilate(src, dilated, radius, pc);
    int w = src.width, h = src.height;
    dst = ImageBuffer(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            dst.set_pixel(x, y, dilated.get_pixel(x,y) - eroded.get_pixel(x,y));
}

} // namespace gencalc::image::filter
#endif // GENCALC_IMAGE_FILTER_HPP
