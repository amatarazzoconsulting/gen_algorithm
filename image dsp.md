

1. **RGBA float32 only.** All pixels are `{r, g, b, a}` with values in `[0.0, 1.0]` (scene-referred linear light). No integer formats, no sRGB encoding internally. Conversion functions provided at boundaries.
2. **MapDB memory source I/O.** Images are stored as `backend: memory` tables with columns `{id, width, height, data}` where `data` is a flat `float32[]` blob in RGBA order. All functions read/write through the container ABI.
3. **ABI-mixable inputs.** Every function accepts either a MapDB table reference (`container://table/id`) or a direct buffer pointer. This allows mixing persisted images, pipeline intermediates, and procedurally generated buffers in the same call.
4. **Block-parallel.** All operations support tiled parallel execution. Tile size is configurable; default 64×64.
5. **RT-safe subset.** Functions marked `rt_safe: true` perform no allocation, no locking, no I/O — suitable for real-time video/generative graphics pipelines.
6. **Scene-referred linear.** All filtering, blending, and effects operate in linear light. Tone mapping and gamma are explicit final-stage operations.

---

## MapDB Image Storage Schema

```yaml
# Standard image table schema for libgencalc_image
- name: images
  backend: memory                    # or mapdb for persistence
  columns:
    - { name: id, type: text, primary_key: true }
    - { name: width, type: int }
    - { name: height, type: int }
    - { name: channels, type: int, default: 4 }      # Always 4 (RGBA)
    - { name: data, type: blob }                      # float32[width*height*4]
    - { name: color_space, type: enum, values: [linear_srgb, linear_rec709, linear_rec2020, xyz], default: linear_srgb }
    - { name: metadata, type: json }                  # EXIF, ICC profile ref, etc.
```

Pixel layout in `data` blob: `[R₀G₀B₀A₀ R₁G₁B₁A₁ ... ]` row-major, top-to-bottom, left-to-right. Each channel is IEEE 754 float32.

---

## Complete Header Catalog

### Core (`<gencalc/image/types.hpp>`)

```cpp
#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
#include <functional>

namespace gencalc::image {

// ── Pixel type ───────────────────────────────────────────────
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
};

// ── Image buffer (non-owning view or owning) ─────────────────
struct ImageBuffer {
    float* data;          // RGBA float32, row-major
    int width;
    int height;
    bool owns_data;       // If true, destructor frees data

    ImageBuffer();
    ImageBuffer(int w, int h);                           // Allocating constructor
    ImageBuffer(float* external_data, int w, int h);     // Non-owning view
    ~ImageBuffer();

    // Move semantics, no copy
    ImageBuffer(ImageBuffer&&) noexcept;
    ImageBuffer& operator=(ImageBuffer&&) noexcept;
    ImageBuffer(const ImageBuffer&) = delete;
    ImageBuffer& operator=(const ImageBuffer&) = delete;

    RGBA get_pixel(int x, int y) const;
    void set_pixel(int x, int y, const RGBA& c);
    RGBA* row_ptr(int y);
    const RGBA* row_ptr(int y) const;
    size_t pixel_count() const { return size_t(width) * height; }
    size_t byte_size() const { return pixel_count() * sizeof(RGBA); }
};

// ── Input source abstraction (ABI mixing) ────────────────────
enum class SourceType {
    Buffer,         // Direct ImageBuffer pointer
    ContainerTable, // MapDB/memory table via gen_container ABI
    Procedural      // Generated on-the-fly via callback
};

struct ImageSource {
    SourceType type;

    // For Buffer:
    const ImageBuffer* buffer;

    // For ContainerTable:
    std::string table_name;
    std::string row_id;

    // For Procedural:
    std::function<void(ImageBuffer&)> generator;

    // Resolve to an ImageBuffer (loads from container if needed)
    ImageBuffer resolve() const;

    static ImageSource from_buffer(const ImageBuffer& buf);
    static ImageSource from_container(const std::string& table, const std::string& id);
    static ImageSource from_procedural(std::function<void(ImageBuffer&)> gen);
};

// ── Color spaces ─────────────────────────────────────────────
enum class ColorSpace {
    Linear_sRGB,
    Linear_Rec709,
    Linear_Rec2020,
    XYZ,
    sRGB_Gamma,       // Only for I/O boundaries
};

// ── Interpolation modes ──────────────────────────────────────
enum class Interpolation {
    Nearest,
    Bilinear,
    Bicubic,
    Lanczos2,
    Lanczos3,
    MitchellNetravali,
};

// ── Edge handling ────────────────────────────────────────────
enum class EdgeMode {
    Clamp,
    Wrap,
    Mirror,
    Transparent,      // Zero outside bounds
};

// ── Blend modes ──────────────────────────────────────────────
enum class BlendMode {
    Normal,
    Multiply,
    Screen,
    Overlay,
    SoftLight,
    HardLight,
    ColorDodge,
    ColorBurn,
    Difference,
    Exclusion,
    Hue,
    Saturation,
    Color,
    Luminosity,
    Add,
    Subtract,
    Divide,
};

// ── Tile parallelism config ──────────────────────────────────
struct ParallelConfig {
    int tile_width = 64;
    int tile_height = 64;
    int num_threads = 0;     // 0 = auto (hardware_concurrency)
    bool rt_safe = false;    // If true, no allocation in tiles
};

} // namespace gencalc::image
```

### I/O & Color Space (`<gencalc/image/io.hpp>`)

```cpp
#pragma once
#include <gencalc/image/types.hpp>
#include <string>

namespace gencalc::image::io {

// ── Container I/O ────────────────────────────────────────────
ImageBuffer load_from_container(const std::string& table, const std::string& id);
void save_to_container(const ImageBuffer& img, const std::string& table, const std::string& id);
bool exists_in_container(const std::string& table, const std::string& id);
void delete_from_container(const std::string& table, const std::string& id);

// ── File I/O (for import/export boundaries only) ─────────────
ImageBuffer load_png(const std::string& path);
ImageBuffer load_exr(const std::string& path);             // OpenEXR float
ImageBuffer load_hdr(const std::string& path);             // Radiance HDR
ImageBuffer load_jpeg(const std::string& path);            // Converted to linear
void save_png(const ImageBuffer& img, const std::string& path);
void save_exr(const ImageBuffer& img, const std::string& path);
void save_jpeg(const ImageBuffer& img, const std::string& path, int quality = 90);

// ── Color space conversion ───────────────────────────────────
void convert_colorspace(ImageBuffer& img, ColorSpace from, ColorSpace to);
RGBA convert_pixel(RGBA pixel, ColorSpace from, ColorSpace to);

// Gamma / tone mapping (boundary operations only)
void apply_gamma(ImageBuffer& img, float gamma = 2.2f);        // Linear → gamma
void remove_gamma(ImageBuffer& img, float gamma = 2.2f);       // Gamma → linear
void tonemap_reinhard(ImageBuffer& img, float white_point = 1.0f);
void tonemap_aces(ImageBuffer& img);
void tonemap_filmic(ImageBuffer& img, float shoulder = 0.22f, float toe = 0.3f);
void exposure_adjust(ImageBuffer& img, float stops);

// ── Format queries ───────────────────────────────────────────
struct ImageInfo {
    int width, height, channels;
    ColorSpace color_space;
    std::string format;
};
ImageInfo query_file(const std::string& path);
ImageInfo query_container(const std::string& table, const std::string& id);

} // namespace gencalc::image::io
```

### Filtering (`<gencalc/image/filter.hpp>`)

```cpp
#pragma once
#include <gencalc/image/types.hpp>
#include <vector>

namespace gencalc::image::filter {

// ── Convolution ──────────────────────────────────────────────
// General NxN convolution kernel
void convolve(const ImageSource& src, ImageBuffer& dst,
              const std::vector<float>& kernel, int kernel_w, int kernel_h,
              EdgeMode edge = EdgeMode::Clamp,
              const ParallelConfig& pc = {});

// Separable convolution (two 1D passes, much faster)
void convolve_separable(const ImageSource& src, ImageBuffer& dst,
                        const std::vector<float>& horiz, const std::vector<float>& vert,
                        EdgeMode edge = EdgeMode::Clamp,
                        const ParallelConfig& pc = {});

// ── Blur ─────────────────────────────────────────────────────
void box_blur(const ImageSource& src, ImageBuffer& dst, int radius,
              const ParallelConfig& pc = {});                     // O(1) per pixel via summed area

void gaussian_blur(const ImageSource& src, ImageBuffer& dst, float sigma,
                   const ParallelConfig& pc = {});                 // IIR approximation, RT-safe

void gaussian_blur_exact(const ImageSource& src, ImageBuffer& dst, float sigma,
                         const ParallelConfig& pc = {});            // True Gaussian kernel

void motion_blur(const ImageSource& src, ImageBuffer& dst,
                 float angle_deg, float distance,
                 const ParallelConfig& pc = {});

void radial_blur(const ImageSource& src, ImageBuffer& dst,
                 float center_x, float center_y, float strength,
                 const ParallelConfig& pc = {});

void bilateral_filter(const ImageSource& src, ImageBuffer& dst,
                      float spatial_sigma, float range_sigma,
                      const ParallelConfig& pc = {});

void median_filter(const ImageSource& src, ImageBuffer& dst, int radius,
                   const ParallelConfig& pc = {});

void kuwahara_filter(const ImageSource& src, ImageBuffer& dst, int radius,
                     const ParallelConfig& pc = {});               // Edge-preserving smoothing

// ── Sharpen ──────────────────────────────────────────────────
void sharpen(const ImageSource& src, ImageBuffer& dst, float amount = 1.0f,
             const ParallelConfig& pc = {});                       // Unsharp mask

void unsharp_mask(const ImageSource& src, ImageBuffer& dst,
                  float radius, float amount, float threshold,
                  const ParallelConfig& pc = {});

void deconvolution_sharpen(const ImageSource& src, ImageBuffer& dst,
                           float blur_sigma, int iterations = 20,
                           const ParallelConfig& pc = {});          // Richardson-Lucy

// ── Edge detection ───────────────────────────────────────────
void sobel(const ImageSource& src, ImageBuffer& dst,
           const ParallelConfig& pc = {});                          // Gradient magnitude

void prewitt(const ImageSource& src, ImageBuffer& dst,
             const ParallelConfig& pc = {});

void laplacian(const ImageSource& src, ImageBuffer& dst,
               const ParallelConfig& pc = {});

void canny_edge(const ImageSource& src, ImageBuffer& dst,
                float low_threshold, float high_threshold,
                float gaussian_sigma = 1.4f,
                const ParallelConfig& pc = {});

void scharr(const ImageSource& src, ImageBuffer& dst,
            const ParallelConfig& pc = {});

// ── Morphological ────────────────────────────────────────────
void erode(const ImageSource& src, ImageBuffer& dst, int radius,
           const ParallelConfig& pc = {});
void dilate(const ImageSource& src, ImageBuffer& dst, int radius,
            const ParallelConfig& pc = {});
void morph_open(const ImageSource& src, ImageBuffer& dst, int radius,
                const ParallelConfig& pc = {});                     // Erode then dilate
void morph_close(const ImageSource& src, ImageBuffer& dst, int radius,
                 const ParallelConfig& pc = {});                    // Dilate then erode
void morph_gradient(const ImageSource& src, ImageBuffer& dst, int radius,
                    const ParallelConfig& pc = {});                  // Dilate - erode
void morph_tophat(const ImageSource& src, ImageBuffer& dst, int radius,
                  const ParallelConfig& pc = {});                    // Src - open
void morph_blackhat(const ImageSource& src, ImageBuffer& dst, int radius,
                    const ParallelConfig& pc = {});                  // Close - src

// ── Frequency domain ─────────────────────────────────────────
void fft_forward(const ImageSource& src, ImageBuffer& dst_real, ImageBuffer& dst_imag);
void fft_inverse(const ImageSource& src_real, const ImageSource& src_imag, ImageBuffer& dst);
void frequency_filter(const ImageSource& src, ImageBuffer& dst,
                      std::function<float(float freq_x, float freq_y)> transfer_fn,
                      const ParallelConfig& pc = {});
void bandpass(const ImageSource& src, ImageBuffer& dst,
              float low_freq, float high_freq,
              const ParallelConfig& pc = {});
void notch_filter(const ImageSource& src, ImageBuffer& dst,
                  float freq_x, float freq_y, float radius,
                  const ParallelConfig& pc = {});

// ── Denoise ──────────────────────────────────────────────────
void nl_means(const ImageSource& src, ImageBuffer& dst,
              float h, int patch_radius = 3, int search_radius = 10,
              const ParallelConfig& pc = {});                       // Non-local means

void wavelet_denoise(const ImageSource& src, ImageBuffer& dst,
                     float threshold, int levels = 4,
                     const ParallelConfig& pc = {});

void guided_filter(const ImageSource& guide, const ImageSource& src, ImageBuffer& dst,
                   int radius, float epsilon,
                   const ParallelConfig& pc = {});

} // namespace gencalc::image::filter
```

### Transform (`<gencalc/image/transform.hpp>`)

```cpp
#pragma once
#include <gencalc/image/types.hpp>

namespace gencalc::image::transform {

// ── Resize ───────────────────────────────────────────────────
void resize(const ImageSource& src, ImageBuffer& dst,
            int new_width, int new_height,
            Interpolation interp = Interpolation::Lanczos3,
            const ParallelConfig& pc = {});

void resize_fit(const ImageSource& src, ImageBuffer& dst,
                int max_width, int max_height,
                Interpolation interp = Interpolation::Lanczos3,
                const ParallelConfig& pc = {});                  // Maintain aspect ratio

void resize_fill(const ImageSource& src, ImageBuffer& dst,
                 int target_width, int target_height,
                 Interpolation interp = Interpolation::Lanczos3,
                 const ParallelConfig& pc = {});                  // Crop to fill

void thumbnail(const ImageSource& src, ImageBuffer& dst,
               int max_dim = 256,
               const ParallelConfig& pc = {});                    // Fast downscale

// ── Crop & pad ───────────────────────────────────────────────
void crop(const ImageSource& src, ImageBuffer& dst,
          int x, int y, int width, int height);

void pad(const ImageSource& src, ImageBuffer& dst,
         int new_width, int new_height,
         RGBA fill_color = {0, 0, 0, 0},
         const std::string& anchor = "center");                   // center|top-left|etc.

// ── Geometric transforms ─────────────────────────────────────
void rotate_90(const ImageSource& src, ImageBuffer& dst);
void rotate_180(const ImageSource& src, ImageBuffer& dst);
void rotate_270(const ImageSource& src, ImageBuffer& dst);
void flip_horizontal(const ImageSource& src, ImageBuffer& dst);
void flip_vertical(const ImageSource& src, ImageBuffer& dst);

void rotate_arbitrary(const ImageSource& src, ImageBuffer& dst,
                      float angle_deg, float center_x = 0.5f, float center_y = 0.5f,
                      Interpolation interp = Interpolation::Bicubic,
                      EdgeMode edge = EdgeMode::Transparent,
                      const ParallelConfig& pc = {});

void affine_transform(const ImageSource& src, ImageBuffer& dst,
                      const float matrix[6],                      // [a,b,c,d,e,f] 2x3 affine
                      Interpolation interp = Interpolation::Bicubic,
                      EdgeMode edge = EdgeMode::Transparent,
                      const ParallelConfig& pc = {});

void perspective_transform(const ImageSource& src, ImageBuffer& dst,
                           const float src_corners[8],             // 4×(x,y) source
                           const float dst_corners[8],             // 4×(x,y) destination
                           Interpolation interp = Interpolation::Bicubic,
                           const ParallelConfig& pc = {});

// ── Distortion ───────────────────────────────────────────────
void barrel_distort(const ImageSource& src, ImageBuffer& dst,
                    float strength, float center_x = 0.5f, float center_y = 0.5f,
                    Interpolation interp = Interpolation::Bicubic,
                    const ParallelConfig& pc = {});

void pincushion_distort(const ImageSource& src, ImageBuffer& dst,
                        float strength, float center_x = 0.5f, float center_y = 0.5f,
                        Interpolation interp = Interpolation::Bicubic,
                        const ParallelConfig& pc = {});

void swirl(const ImageSource& src, ImageBuffer& dst,
           float strength, float radius, float center_x = 0.5f, float center_y = 0.5f,
           Interpolation interp = Interpolation::Bicubic,
           const ParallelConfig& pc = {});

void ripple(const ImageSource& src, ImageBuffer& dst,
            float amplitude, float wavelength, float angle_deg,
            Interpolation interp = Interpolation::Bicubic,
            const ParallelConfig& pc = {});

void displace(const ImageSource& src, const ImageSource& displacement_map,
              ImageBuffer& dst, float scale_x = 1.0f, float scale_y = 1.0f,
              Interpolation interp = Interpolation::Bicubic,
              const ParallelConfig& pc = {});

// ── Warp mesh ────────────────────────────────────────────────
void mesh_warp(const ImageSource& src, ImageBuffer& dst,
               const std::vector<float>& src_points,              // Nx2
               const std::vector<float>& dst_points,              // Nx2
               Interpolation interp = Interpolation::Bicubic,
               const ParallelConfig& pc = {});

} // namespace gencalc::image::transform
```

### Effects (`<gencalc/image/effects.hpp>`)

```cpp
#pragma once
#include <gencalc/image/types.hpp>

namespace gencalc::image::effects {

// ── Color adjustments ────────────────────────────────────────
void brightness_contrast(const ImageSource& src, ImageBuffer& dst,
                         float brightness, float contrast,
                         const ParallelConfig& pc = {});          // rt_safe

void levels(const ImageSource& src, ImageBuffer& dst,
            float in_black, float in_white, float gamma,
            float out_black, float out_white,
            const ParallelConfig& pc = {});                      // rt_safe

void curves(const ImageSource& src, ImageBuffer& dst,
            const std::vector<std::pair<float,float>>& curve_points,
            const ParallelConfig& pc = {});                      // Cubic spline through points

void hue_saturation(const ImageSource& src, ImageBuffer& dst,
                    float hue_shift, float saturation, float lightness,
                    const ParallelConfig& pc = {});              // HSL space

void color_balance(const ImageSource& src, ImageBuffer& dst,
                   float shadows_r, float shadows_g, float shadows_b,
                   float midtones_r, float midtones_g, float midtones_b,
                   float highlights_r, float highlights_g, float highlights_b,
                   const ParallelConfig& pc = {});

void selective_color(const ImageSource& src, ImageBuffer& dst,
                     float target_hue, float hue_range,
                     float cyan, float magenta, float yellow, float black,
                     const ParallelConfig& pc = {});

void vibrance(const ImageSource& src, ImageBuffer& dst, float amount,
              const ParallelConfig& pc = {});                    // Intelligent saturation

void white_balance(const ImageSource& src, ImageBuffer& dst,
                   float temp_kelvin, float tint,
                   const ParallelConfig& pc = {});

void channel_mixer(const ImageSource& src, ImageBuffer& dst,
                   const float matrix[3][3],                      // Output RGB = M × Input RGB
                   const ParallelConfig& pc = {});

void invert(const ImageSource& src, ImageBuffer& dst,
            const ParallelConfig& pc = {});                      // rt_safe

void posterize(const ImageSource& src, ImageBuffer& dst, int levels,
               const ParallelConfig& pc = {});

void threshold(const ImageSource& src, ImageBuffer& dst, float level,
               const ParallelConfig& pc = {});                    // rt_safe

void solarize(const ImageSource& src, ImageBuffer& dst, float threshold,
              const ParallelConfig& pc = {});

// ── Stylization ──────────────────────────────────────────────
void vignette(const ImageSource& src, ImageBuffer& dst,
              float strength, float midpoint, float roundness,
              const ParallelConfig& pc = {});                    // rt_safe

void grain(const ImageSource& src, ImageBuffer& dst,
           float intensity, float size, uint64_t seed = 0,
           const ParallelConfig& pc = {});                       // Film grain simulation

void bloom(const ImageSource& src, ImageBuffer& dst,
           float threshold, float intensity, float radius,
           const ParallelConfig& pc = {});                       // HDR bloom/glow

void lens_flare(const ImageSource& src, ImageBuffer& dst,
                float x, float y, float intensity, float size,
                const ParallelConfig& pc = {});

void chromatic_aberration(const ImageSource& src, ImageBuffer& dst,
                          float red_offset, float blue_offset,
                          float center_x = 0.5f, float center_y = 0.5f,
                          const ParallelConfig& pc = {});

void depth_of_field(const ImageSource& src, const ImageSource& depth_map,
                    ImageBuffer& dst, float focus_distance, float aperture,
                    float max_blur, const ParallelConfig& pc = {});

void tilt_shift(const ImageSource& src, ImageBuffer& dst,
                float focus_y, float focus_height, float blur_amount,
                const ParallelConfig& pc = {});

void pencil_sketch(const ImageSource& src, ImageBuffer& dst,
                   float detail, float contrast,
                   const ParallelConfig& pc = {});

void oil_paint(const ImageSource& src, ImageBuffer& dst,
               int radius, int levels,
               const ParallelConfig& pc = {});

void watercolor(const ImageSource& src, ImageBuffer& dst,
                float wetness, float edge_darkening,
                const ParallelConfig& pc = {});

void pixelate(const ImageSource& src, ImageBuffer& dst, int block_size,
              const ParallelConfig& pc = {});                    // rt_safe

void halftone(const ImageSource& src, ImageBuffer& dst,
              float dot_size, float angle_deg,
              const ParallelConfig& pc = {});

void dither(const ImageSource& src, ImageBuffer& dst, int num_colors,
            const std::string& method = "floyd_steinberg",       // floyd_steinberg|ordered|blue_noise
            const ParallelConfig& pc = {});

// ── Lighting ─────────────────────────────────────────────────
void ambient_occlusion(const ImageSource& depth_map, ImageBuffer& dst,
                       float radius, float intensity,
                       const ParallelConfig& pc = {});

void relight(const ImageSource& src, const ImageSource& normal_map,
             ImageBuffer& dst, float light_x, float light_y, float light_z,
             float light_intensity, float ambient,
             const ParallelConfig& pc = {});

void god_rays(const ImageSource& src, ImageBuffer& dst,
              float sun_x, float sun_y, float intensity, float decay,
              int samples = 64, const ParallelConfig& pc = {});

// ── Compositing helpers ──────────────────────────────────────
void premultiply_alpha(ImageBuffer& img, const ParallelConfig& pc = {});   // rt_safe
void unpremultiply_alpha(ImageBuffer& img, const ParallelConfig& pc = {}); // rt_safe
void extract_channel(const ImageSource& src, ImageBuffer& dst, int channel); // 0=R,1=G,2=B,3=A
void replace_channel(ImageBuffer& dst, const ImageSource& channel_src, int channel);

} // namespace gencalc::image::effects
```

### Compositing (`<gencalc/image/composite.hpp>`)

```cpp
#pragma once
#include <gencalc/image/types.hpp>

namespace gencalc::image::composite {

// ── Layer blending ───────────────────────────────────────────
void blend(const ImageSource& base, const ImageSource& top, ImageBuffer& dst,
           BlendMode mode, float opacity = 1.0f,
           const ParallelConfig& pc = {});                       // rt_safe for most modes

void blend_with_mask(const ImageSource& base, const ImageSource& top,
                     const ImageSource& mask, ImageBuffer& dst,
                     BlendMode mode, float opacity = 1.0f,
                     const ParallelConfig& pc = {});

// ── Alpha compositing ────────────────────────────────────────
void over(const ImageSource& fg, const ImageSource& bg, ImageBuffer& dst,
          const ParallelConfig& pc = {});                        // Porter-Duff "over", rt_safe

void atop(const ImageSource& fg, const ImageSource& bg, ImageBuffer& dst,
          const ParallelConfig& pc = {});

void inside(const ImageSource& fg, const ImageSource& bg, ImageBuffer& dst,
            const ParallelConfig& pc = {});

void outside(const ImageSource& fg, const ImageSource& bg, ImageBuffer& dst,
             const ParallelConfig& pc = {});

void xor_composite(const ImageSource& fg, const ImageSource& bg, ImageBuffer& dst,
                   const ParallelConfig& pc = {});

// ── Masking ──────────────────────────────────────────────────
void apply_mask(const ImageSource& src, const ImageSource& mask, ImageBuffer& dst,
                const ParallelConfig& pc = {});                   // Multiply alpha by mask luminance

void create_luminance_mask(const ImageSource& src, ImageBuffer& dst,
                           float black_point = 0.0f, float white_point = 1.0f,
                           const ParallelConfig& pc = {});

void create_alpha_mask(const ImageSource& src, ImageBuffer& dst,
                       float threshold = 0.5f, float feather = 0.0f,
                       const ParallelConfig& pc = {});

void gradient_mask(ImageBuffer& dst, int width, int height,
                   float start_x, float start_y, float end_x, float end_y,
                   float start_opacity = 1.0f, float end_opacity = 0.0f);

// ── Multi-layer composition ──────────────────────────────────
struct Layer {
    ImageSource source;
    BlendMode blend_mode = BlendMode::Normal;
    float opacity = 1.0f;
    ImageSource mask;                                           // Optional; empty = no mask
    float offset_x = 0.0f, offset_y = 0.0f;                    // Position offset
};

void compose_layers(const std::vector<Layer>& layers, ImageBuffer& dst,
                    const ParallelConfig& pc = {});

} // namespace gencalc::image::composite
```

### Generation (`<gencalc/image/generate.hpp>`)

```cpp
#pragma once
#include <gencalc/image/types.hpp>

namespace gencalc::image::generate {

// ── Solid & gradient ─────────────────────────────────────────
void solid(ImageBuffer& dst, int w, int h, RGBA color);
void linear_gradient(ImageBuffer& dst, int w, int h,
                     RGBA start, RGBA end, float angle_deg = 0.0f);
void radial_gradient(ImageBuffer& dst, int w, int h,
                     RGBA center, RGBA edge,
                     float cx = 0.5f, float cy = 0.5f, float radius = 0.5f);
void conic_gradient(ImageBuffer& dst, int w, int h,
                    const std::vector<std::pair<float, RGBA>>& color_stops,
                    float cx = 0.5f, float cy = 0.5f, float start_angle = 0.0f);

// ── Noise ────────────────────────────────────────────────────
void white_noise(ImageBuffer& dst, int w, int h, uint64_t seed = 0);
void value_noise(ImageBuffer& dst, int w, int h, float frequency,
                 int octaves = 4, float persistence = 0.5f, uint64_t seed = 0);
void perlin_noise(ImageBuffer& dst, int w, int h, float frequency,
                  int octaves = 4, float persistence = 0.5f, uint64_t seed = 0);
void simplex_noise(ImageBuffer& dst, int w, int h, float frequency,
                   int octaves = 4, float persistence = 0.5f, uint64_t seed = 0);
void worley_noise(ImageBuffer& dst, int w, int h, float frequency,
                  uint64_t seed = 0);                            // Cell noise / Voronoi
void blue_noise(ImageBuffer& dst, int w, int h, uint64_t seed = 0);

// ── Patterns ─────────────────────────────────────────────────
void checkerboard(ImageBuffer& dst, int w, int h,
                  int tile_size, RGBA color_a, RGBA color_b);
void grid(ImageBuffer& dst, int w, int h,
          int spacing, float line_width, RGBA line_color, RGBA bg_color);
void stripes(ImageBuffer& dst, int w, int h,
             float width, float angle_deg, RGBA color_a, RGBA color_b);

// ── Shapes ───────────────────────────────────────────────────
void filled_rectangle(ImageBuffer& dst, int x, int y, int w, int h, RGBA color);
void filled_circle(ImageBuffer& dst, float cx, float cy, float radius, RGBA color,
                   float feather = 0.0f);
void filled_ellipse(ImageBuffer& dst, float cx, float cy, float rx, float ry,
                    RGBA color, float rotation_deg = 0.0f);
void line_aa(ImageBuffer& dst, float x0, float y0, float x1, float y1,
             float width, RGBA color);                           // Anti-aliased line
void polygon_aa(ImageBuffer& dst, const std::vector<std::pair<float,float>>& vertices,
                RGBA fill, RGBA stroke = {0,0,0,0}, float stroke_width = 0.0f);

// ── Text (embedded bitmap font, no external deps) ────────────
void draw_text(ImageBuffer& dst, const std::string& text,
               float x, float y, float size, RGBA color,
               const std::string& align = "left");               // left|center|right

} // namespace gencalc::image::generate
```

### Analysis (`<gencalc/image/analysis.hpp>`)

```cpp
#pragma once
#include <gencalc/image/types.hpp>
#include <vector>

namespace gencalc::image::analysis {

struct Histogram {
    float bins[256];        // Normalized 0..1
    float mean;
    float median;
    float stddev;
    float min_val, max_val;
};

Histogram compute_histogram(const ImageSource& src, int channel = -1); // -1 = luminance
Histogram compute_histogram_rgba(const ImageSource& src, int channel);

struct PerceptualHash {
    uint64_t hash;
    int hamming_distance(const PerceptualHash& other) const;
};
PerceptualHash phash(const ImageSource& src, int hash_size = 8);
PerceptualHash dhash(const ImageSource& src);                   // Difference hash
PerceptualHash ahash(const ImageSource& src);                   // Average hash

float ssim(const ImageSource& a, const ImageSource& b);          // Structural similarity
float psnr(const ImageSource& a, const ImageSource& b);          // Peak signal-to-noise ratio
float mse(const ImageSource& a, const ImageSource& b);

struct DominantColors {
    std::vector<RGBA> colors;
    std::vector<float> weights;
};
DominantColors find_dominant_colors(const ImageSource& src, int k = 5);

float average_luminance(const ImageSource& src);
float dynamic_range(const ImageSource& src);                     // Stops (log2(max/min))
bool is_overexposed(const ImageSource& src, float threshold = 0.99f);
bool is_underexposed(const ImageSource& src, float threshold = 0.01f);

} // namespace gencalc::image::analysis
```

### C ABI (`<gencalc/image/abi.h>`)

```c
#ifndef GENCALC_IMAGE_ABI_H
#define GENCALC_IMAGE_ABI_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>

/* Opaque handle */
typedef void* img_handle_t;

/* Lifecycle */
img_handle_t img_create(int width, int height);
img_handle_t img_load_container(const char* table, const char* id);
void         img_save_container(img_handle_t h, const char* table, const char* id);
void         img_destroy(img_handle_t h);

/* Metadata */
int  img_width(img_handle_t h);
int  img_height(img_handle_t h);
int  img_channels(img_handle_t h);
void img_dimensions(img_handle_t h, int* w, int* h_out);

/* Pixel access */
void img_get_pixel(img_handle_t h, int x, int y, float* rgba);
void img_set_pixel(img_handle_t h, int x, int y, const float* rgba);
void* img_raw_data(img_handle_t h);                              /* float* RGBA row-major */
size_t img_byte_size(img_handle_t h);

/* Filter operations (src and dst are handles; pass NULL for in-place) */
int img_gaussian_blur(img_handle_t src, img_handle_t dst, float sigma);
int img_box_blur(img_handle_t src, img_handle_t dst, int radius);
int img_sharpen(img_handle_t src, img_handle_t dst, float amount);
int img_unsharp_mask(img_handle_t src, img_handle_t dst, float radius, float amount, float threshold);
int img_bilateral(img_handle_t src, img_handle_t dst, float spatial_sigma, float range_sigma);
int img_median(img_handle_t src, img_handle_t dst, int radius);
int img_sobel(img_handle_t src, img_handle_t dst);
int img_canny(img_handle_t src, img_handle_t dst, float low, float high, float sigma);
int img_erode(img_handle_t src, img_handle_t dst, int radius);
int img_dilate(img_handle_t src, img_handle_t dst, int radius);
int img_nl_means(img_handle_t src, img_handle_t dst, float h, int patch_r, int search_r);

/* Transform operations */
int img_resize(img_handle_t src, img_handle_t dst, int w, int h, int interpolation);
int img_crop(img_handle_t src, img_handle_t dst, int x, int y, int w, int h);
int img_rotate(img_handle_t src, img_handle_t dst, float angle_deg);
int img_flip_h(img_handle_t src, img_handle_t dst);
int img_flip_v(img_handle_t src, img_handle_t dst);
int img_barrel_distort(img_handle_t src, img_handle_t dst, float strength);
int img_swirl(img_handle_t src, img_handle_t dst, float strength, float radius);

/* Effect operations */
int img_brightness_contrast(img_handle_t src, img_handle_t dst, float brightness, float contrast);
int img_levels(img_handle_t src, img_handle_t dst, float in_b, float in_w, float gamma, float out_b, float out_w);
int img_hue_saturation(img_handle_t src, img_handle_t dst, float hue, float sat, float light);
int img_curves(img_handle_t src, img_handle_t dst, const float* points, int num_points);
int img_vignette(img_handle_t src, img_handle_t dst, float strength, float midpoint);
int img_grain(img_handle_t src, img_handle_t dst, float intensity, float size, uint64_t seed);
int img_bloom(img_handle_t src, img_handle_t dst, float threshold, float intensity, float radius);
int img_chromatic_aberration(img_handle_t src, img_handle_t dst, float r_off, float b_off);
int img_pixelate(img_handle_t src, img_handle_t dst, int block_size);
int img_posterize(img_handle_t src, img_handle_t dst, int levels);
int img_threshold(img_handle_t src, img_handle_t dst, float level);
int img_invert(img_handle_t src, img_handle_t dst);
int img_exposure(img_handle_t src, img_handle_t dst, float stops);
int img_tonemap_aces(img_handle_t src, img_handle_t dst);

/* Compositing */
int img_blend(img_handle_t base, img_handle_t top, img_handle_t dst,
              int blend_mode, float opacity);
int img_over(img_handle_t fg, img_handle_t bg, img_handle_t dst);
int img_apply_mask(img_handle_t src, img_handle_t mask, img_handle_t dst);

/* Generation */
int img_gen_solid(img_handle_t dst, float r, float g, float b, float a);
int img_gen_gradient(img_handle_t dst, float sr, float sg, float sb, float sa,
                     float er, float eg, float eb, float ea, float angle);
int img_gen_perlin(img_handle_t dst, float freq, int octaves, float persistence, uint64_t seed);
int img_gen_checkerboard(img_handle_t dst, int tile_size,
                         float ar, float ag, float ab, float aa,
                         float br, float bg, float bb, float ba);

/* Analysis */
int img_histogram(img_handle_t src, float* bins_256, int channel);
float img_average_luminance(img_handle_t src);
float img_ssim(img_handle_t a, img_handle_t b);
float img_psnr(img_handle_t a, img_handle_t b);
uint64_t img_phash(img_handle_t src);

/* Color space */
int img_convert_colorspace(img_handle_t h, int from_cs, int to_cs);
int img_apply_gamma(img_handle_t h, float gamma);
int img_remove_gamma(img_handle_t h, float gamma);

/* Version */
const char* img_version(void);

#ifdef __cplusplus
}
#endif
#endif /* GENCALC_IMAGE_ABI_H */
```

---

## Integration with gen_algo Pipelines

Images flow through gen_algo pipelines as MapDB memory sources:

```yaml
data:
  - name: frame_buffer
    backend: memory
    columns:
      - { name: id, type: text, primary_key: true }
      - { name: width, type: int }
      - { name: height, type: int }
      - { name: data, type: blob }

pipelines:
  - name: video_effect_chain
    precision: float32
    realtime: true
    sample_rate: 48000          # Video frame rate context
    block_size: 1               # One frame per "block"
    input:
      source: frame_buffer
      filter: "id = 'current_frame'"
    stages:
      - name: color_grade
        type: script
        script: |
          img = container.load_image("frame_buffer", "current_frame")
          graded = img.curves([(0,0),(0.25,0.20),(0.5,0.52),(0.75,0.80),(1,1)])
          graded = img.hue_saturation(graded, hue=5, sat=1.1, light=0)
          graded = img.vignette(graded, strength=0.3, midpoint=0.7)
          output.graded = graded
      - name: bloom_pass
        type: script
        script: |
          output.final = img.bloom(input.graded, threshold=0.8, intensity=0.4, radius=12)
    output:
      table: frame_buffer
      mode: upsert
```

The `img.*` calls in scripts resolve to `libgencalc_image` functions via the dispatch registry. All intermediate images stay in MapDB memory — zero file I/O, zero serialization overhead between stages.

---

## Summary

| Domain | Header | Functions | RT-Safe Subset |
|---|---|---|---|
| Core | `types.hpp` | RGBA, ImageBuffer, ImageSource, enums | ✅ All types |
| I/O | `io.hpp` | Container/file load/save, color space, tone map | ❌ File I/O only |
| Filter | `filter.hpp` | Blur, sharpen, edge, morph, FFT, denoise (30+) | ✅ gaussian_blur, box_blur, threshold |
| Transform | `transform.hpp` | Resize, crop, rotate, affine, distort, warp (20+) | ✅ flip, rotate_90/180/270 |
| Effects | `effects.hpp` | Color adjust, stylize, lighting, compositing helpers (35+) | ✅ brightness_contrast, levels, invert, threshold, vignette, pixelate |
| Composite | `composite.hpp` | Blend modes, Porter-Duff, masking, multi-layer (15+) | ✅ over, blend(Normal/Multiply/Add), premultiply |
| Generate | `generate.hpp` | Solid, gradient, noise, patterns, shapes, text (20+) | ✅ solid, gradient, noise |
| Analysis | `analysis.hpp` | Histogram, hash, SSIM, PSNR, dominant colors (12+) | ✅ average_luminance |
| ABI | `abi.h` | Complete C interface (60+ functions) | ✅ Marked subset |

**Total: 9 headers, 170+ functions, full C ABI, MapDB-native I/O, RGBA float32 throughout.**
