/* =============================================================================
 * gencalc/image/abi.h — Stable C ABI for image processing plugin
 * Part of libgencalc_image · gen_algo v1.4.0
 * ============================================================================= */
#ifndef GENCALC_IMAGE_ABI_H
#define GENCALC_IMAGE_ABI_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>

typedef void* img_handle_t;

/* ── Lifecycle ──────────────────────────────────────────────── */
img_handle_t img_create(int width, int height);
img_handle_t img_load_container(const char* table, const char* id);
void         img_save_container(img_handle_t h, const char* table, const char* id);
void         img_destroy(img_handle_t h);

/* ── Metadata ───────────────────────────────────────────────── */
int    img_width(img_handle_t h);
int    img_height(img_handle_t h);
void   img_dimensions(img_handle_t h, int* w, int* h_out);
size_t img_byte_size(img_handle_t h);

/* ── Pixel Access ───────────────────────────────────────────── */
void   img_get_pixel(img_handle_t h, int x, int y, float* rgba);
void   img_set_pixel(img_handle_t h, int x, int y, const float* rgba);
void*  img_raw_data(img_handle_t h);

/* ── Filtering ──────────────────────────────────────────────── */
int img_box_blur(img_handle_t src, img_handle_t dst, int radius);
int img_gaussian_blur(img_handle_t src, img_handle_t dst, float sigma);
int img_unsharp_mask(img_handle_t src, img_handle_t dst, float radius, float amount, float threshold);
int img_bilateral(img_handle_t src, img_handle_t dst, float spatial_sigma, float range_sigma);
int img_median(img_handle_t src, img_handle_t dst, int radius);
int img_sobel(img_handle_t src, img_handle_t dst);
int img_erode(img_handle_t src, img_handle_t dst, int radius);
int img_dilate(img_handle_t src, img_handle_t dst, int radius);
int img_morph_open(img_handle_t src, img_handle_t dst, int radius);
int img_morph_close(img_handle_t src, img_handle_t dst, int radius);
int img_morph_gradient(img_handle_t src, img_handle_t dst, int radius);

/* ── Transform ──────────────────────────────────────────────── */
int img_resize(img_handle_t src, img_handle_t dst, int w, int h, int interpolation);
int img_crop(img_handle_t src, img_handle_t dst, int x, int y, int w, int h);
int img_rotate_90(img_handle_t src, img_handle_t dst);
int img_rotate_180(img_handle_t src, img_handle_t dst);
int img_flip_h(img_handle_t src, img_handle_t dst);
int img_flip_v(img_handle_t src, img_handle_t dst);

/* ── Effects ────────────────────────────────────────────────── */
int img_brightness_contrast(img_handle_t src, img_handle_t dst, float brightness, float contrast);
int img_levels(img_handle_t src, img_handle_t dst, float in_b, float in_w, float gamma, float out_b, float out_w);
int img_hue_saturation(img_handle_t src, img_handle_t dst, float hue, float sat, float light);
int img_vignette(img_handle_t src, img_handle_t dst, float strength, float midpoint);
int img_grain(img_handle_t src, img_handle_t dst, float intensity, float size, uint64_t seed);
int img_bloom(img_handle_t src, img_handle_t dst, float threshold, float intensity, float radius);
int img_chromatic_aberration(img_handle_t src, img_handle_t dst, float r_offset, float b_offset);
int img_pixelate(img_handle_t src, img_handle_t dst, int block_size);
int img_posterize(img_handle_t src, img_handle_t dst, int levels);
int img_threshold(img_handle_t src, img_handle_t dst, float level);
int img_invert(img_handle_t src, img_handle_t dst);
int img_exposure(img_handle_t src, img_handle_t dst, float stops);
int img_tonemap_aces(img_handle_t src, img_handle_t dst);

/* ── Compositing ────────────────────────────────────────────── */
int img_blend(img_handle_t base, img_handle_t top, img_handle_t dst, int blend_mode, float opacity);
int img_over(img_handle_t fg, img_handle_t bg, img_handle_t dst);
int img_apply_mask(img_handle_t src, img_handle_t mask, img_handle_t dst);

/* ── Generation ─────────────────────────────────────────────── */
int img_gen_solid(img_handle_t dst, float r, float g, float b, float a);
int img_gen_linear_gradient(img_handle_t dst, float sr, float sg, float sb, float sa,
                            float er, float eg, float eb, float ea, float angle);
int img_gen_perlin_noise(img_handle_t dst, float freq, int octaves, float persistence, uint64_t seed);
int img_gen_checkerboard(img_handle_t dst, int tile_size,
                         float ar, float ag, float ab, float aa,
                         float br, float bg, float bb, float ba);

/* ── Analysis ───────────────────────────────────────────────── */
int   img_histogram(img_handle_t src, float* bins_256, int channel);
float img_average_luminance(img_handle_t src);
float img_ssim(img_handle_t a, img_handle_t b);
float img_psnr(img_handle_t a, img_handle_t b);
uint64_t img_phash(img_handle_t src);

/* ── Color Space ────────────────────────────────────────────── */
int img_convert_colorspace(img_handle_t h, int from_cs, int to_cs);
int img_apply_gamma(img_handle_t h, float gamma);
int img_remove_gamma(img_handle_t h, float gamma);

/* ── Version ────────────────────────────────────────────────── */
const char* img_version(void);

#ifdef __cplusplus
}
#endif
#endif /* GENCALC_IMAGE_ABI_H */
