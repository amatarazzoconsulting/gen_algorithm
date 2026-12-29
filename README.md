<div align="center">

# gen_algo

**YAML pipelines → headless cppux ABI plugins. Math, DSP, image processing, 3D scene graphs, big integers — one compiler, one ABI.**

![version](https://img.shields.io/badge/gen__algo-1.4.0-blue)
![schema](https://img.shields.io/badge/schema-genalgo%2Fv1-informational)
![python](https://img.shields.io/badge/python-3.9%2B-3776ab)
![cpp](https://img.shields.io/badge/C%2B%2B-20-00599c)
![boost](https://img.shields.io/badge/Boost-Multiprecision%20%2B%20AVX-8e44ad)
![bigint](https://img.shields.io/badge/bigint-128%20%7C%20256%20%7C%20512%20%7C%201024%20%7C%20∞-orange)
![dsp](https://img.shields.io/badge/DSP-oscillators%20%7C%20filters%20%7C%20effects-yellowgreen)
![image](https://img.shields.io/badge/Image-170%2B%20ops%20%7C%20RGBA%20float32-9b59b6)
![scene](https://img.shields.io/badge/Scene%20Graph-tessellation%20%7C%20animation%20%7C%20IK-e67e22)
![platforms](https://img.shields.io/badge/platforms-linux%20%7C%20windows%20%7C%20macos-lightgrey)
![storage](https://img.shields.io/badge/storage-MapDB%20%7C%20memory%20%7C%20SQLite-2c3e50)
![license](https://img.shields.io/badge/license-MIT-green)

[What it does](#what-it-does) · [Feature set](#locked-feature-set) · [Quick start](#-quick-start) · [Examples](#-examples) · [CLI](#-cli) · [Libraries](#-library-catalog) · [Production Manual](MANUAL.md)

</div>

---

## What it does

`gen_algo.py` is an **algorithm compiler**. It reads a YAML pipeline definition with embedded dual-syntax math/science scripts and produces a **headless cppux ABI plugin** — no UI, just computation.

One tool. Five domains. One stable C ABI.

```
algo.yaml ──► gen_algo.py ──► C++ plugin + libraries + CMake ──► cmake --build
                                    │
                    ┌───────────────┼───────────────┐───────────────┐
                    ▼               ▼               ▼               ▼
              libgencalc.so   libgencalc_dsp.so  libgencalc_image.so  libgencalc_scene.so
              (math/linalg/   (osc/filt/env/    (filter/transform/   (graph/tess/anim/
               bigint/crypto)  effects/delay)     composite/effects)   skin/IK/cull)
                    │               │               │               │
                    └───────────────┴───────────────┴───────────────┘
                                    │
                              lib<name>_plugin.so ← stable C ABI
```

### The invariant

> **YAML declares *what*. Scripts declare *how*. The compiler proves correctness at build time. The ABI guarantees stability at runtime.**

---

## Locked Feature Set

This is the complete, frozen capability surface of `gen_algo` v1.4.0. Nothing is added or removed without a version bump.

### Core Compiler

| Feature | Status |
|---|---|
| YAML schema `genalgo/v1` parsing + validation | ✅ Locked |
| Dual-syntax math language (symbolic ↔ alphanumeric) | ✅ Locked |
| Function registry with descriptions (50+ math, 30+ DSP, 40+ image, 30+ scene) | ✅ Locked |
| Natural-language function search (keyword / embedding / LLM tiers) | ✅ Locked |
| C++ code generation from YAML + scripts | ✅ Locked |
| CMake build system generation with auto-detected flags | ✅ Locked |
| Full compilation orchestration (`--compile`) | ✅ Locked |
| Stable C ABI generation (extern "C", no C++ leakage) | ✅ Locked |
| Python bindings generation | ✅ Locked |
| Doxygen annotation from function descriptions | ✅ Locked |
| Diagnostic codes C0xx–C3xx | ✅ Locked |
| gen_data_component integration | ✅ Locked |

### Precision & Arithmetic

| Mode | C++ Type | Bits | AVX |
|---|---|---|---|
| `float32` | `float` | 32 | SSE/NEON |
| `float64` | `double` | 64 | HW FPU |
| `float128` | `boost::float128` | 128 | Partial |
| `decimal128` | `cpp_dec_float_50` | ~166 | No |
| `arbitrary` | `cpp_dec_float_100` | ~333 | ✅ AVX2 |
| `bigint` | `cpp_int` | Unlimited | ✅ AVX2 |

Big integer column types: `bigint128`, `bigint256`, `bigint512`, `bigint1024`, `bigint_arbitrary`.

### Pipeline Engine

| Feature | Status |
|---|---|
| Multi-stage sequential pipelines | ✅ Locked |
| Stage-level parallelism (`parallel: true`) | ✅ Locked |
| Chunk-level parallelism (`parallel_chunks: N`) | ✅ Locked |
| Script stages (dual-syntax math) | ✅ Locked |
| Function stages (external library dispatch) | ✅ Locked |
| Visitor stages (dataset traversal) | ✅ Locked |
| Aggregate stages (reduction operations) | ✅ Locked |
| AI inference stages | ✅ Locked |
| Geometry / probability stages | ✅ Locked |
| DSP node stages (`type: dsp_node`) | ✅ Locked |
| Real-time mode (`realtime: true`) | ✅ Locked |
| Cross-dataset joins via `container.lookup()` | ✅ Locked |
| Memory dataset for transient intermediates | ✅ Locked |
| MapDB dataset for persistent I/O | ✅ Locked |
| Audio buffer backend (`backend: audio_buffer`) | ✅ Locked |
| Parameter interpolation (sample-accurate automation) | ✅ Locked |

### libgencalc — Math & Numerics

| Domain | Functions | Header |
|---|---|---|
| Elementary math | sqrt, pow, exp, log, sin, cos, tan, gamma, erf, bessel, legendre (40+) | `<gencalc/math.hpp>` |
| Calculus | integrate (GK/Simpson/Romberg/GL), differentiate, partial, laplacian, divergence, curl | `<gencalc/numerics.hpp>` |
| Root finding | bisection, Newton, Brent-Dekker | `<gencalc/numerics.hpp>` |
| ODE solvers | RK4, RK45 adaptive, implicit Euler | `<gencalc/numerics.hpp>` |
| Interpolation | cubic Hermite, Lagrange, cubic spline | `<gencalc/numerics.hpp>` |
| Linear algebra | solve, LU, QR, Cholesky, SVD, eigenvalues, eigenvectors, CG, GMRES, sparse CSR | `<gencalc/linalg.hpp>` |
| Signal processing | FFT/IFFT, convolution, FIR/IIR, Butterworth, windows, spectral peaks | `<gencalc/signal.hpp>` |
| Geometry | Vec2/3/4, Mat3/4, distance, area, volume, transforms, ray/AABB/sphere intersection | `<gencalc/geometry.hpp>` |
| Probability | 10 distributions (PDF/CDF/quantile), sampling, MCMC, hypothesis tests | `<gencalc/probability.hpp>` |
| Statistics | mean, variance, correlation, regression, running stats | `<gencalc/stats.hpp>` |
| Quantum | inner product, expectation, commutator, tensor product, time evolution, measurement | `<gencalc/quantum.hpp>` |
| Big integer | mod, powm, gcd, inv_mod, primality, factorization, CRT, serialization | `<gencalc/bigint.hpp>` |
| Cryptography | SHA-256/512, HMAC, Merkle trees, ECDSA (P-256/P-384), RSA | `<gencalc/crypto.hpp>` |
| AI | inference, optimization, embeddings, similarity search | `<gencalc/ai.hpp>` |
| Parallel | parallel_for/reduce/map, thread pool | `<gencalc/parallel.hpp>` |

### libgencalc_dsp — Audio Synthesis & Processing

| Domain | Functions | Header |
|---|---|---|
| Oscillators | PolyBLEP saw/square/triangle, sine, wavetable, white noise | `<gencalc/dsp.hpp>` |
| Filters | SVF (LP/BP/HP/notch, 2-pole/4-pole), allpass, comb, Butterworth IIR | `<gencalc/dsp.hpp>` |
| Envelopes | ADSR (sample-accurate, exponential curves) | `<gencalc/dsp.hpp>` |
| Dynamics | Brickwall limiter, compressor | `<gencalc/dsp.hpp>` |
| Delay lines | Lock-free circular buffer, linear/cubic interpolation | `<gencalc/dsp.hpp>` |
| Effects | Chorus, stereo delay, plate reverb (Dattorro), distortion | `<gencalc/dsp.hpp>` |
| Utility | MIDI↔freq, dB↔linear, cents↔ratio, fade, crossfade | `<gencalc/dsp.hpp>` |

All DSP functions are RT-safe when marked: no allocation, no locks, bounded execution.

### libgencalc_image — Image Processing

| Domain | Functions | Header |
|---|---|---|
| Types | RGBA float32 pixel, ImageBuffer, ImageSource (ABI-mixable), ColorSpace, BlendMode | `<gencalc/image/types.hpp>` |
| I/O | Container load/save, PNG/EXR/HDR/JPEG file I/O, color space conversion, tone mapping | `<gencalc/image/io.hpp>` |
| Filtering | Box/Gaussian/motion/radial/bilateral/median/Kuwahara blur, unsharp mask, deconvolution | `<gencalc/image/filter.hpp>` |
| Edge detection | Sobel, Prewitt, Laplacian, Canny, Scharr | `<gencalc/image/filter.hpp>` |
| Morphological | Erode, dilate, open, close, gradient, tophat, blackhat | `<gencalc/image/filter.hpp>` |
| Frequency domain | FFT forward/inverse, frequency filter, bandpass, notch | `<gencalc/image/filter.hpp>` |
| Denoise | Non-local means, wavelet, guided filter | `<gencalc/image/filter.hpp>` |
| Transform | Resize (6 interpolation modes), crop, pad, rotate, affine, perspective, barrel/pincushion/swirl/ripple/displace/mesh warp | `<gencalc/image/transform.hpp>` |
| Color effects | Brightness/contrast, levels, curves, HSL, color balance, selective color, vibrance, white balance, channel mixer, invert, posterize, threshold, solarize | `<gencalc/image/effects.hpp>` |
| Stylization | Vignette, grain, bloom, lens flare, chromatic aberration, DOF, tilt-shift, pencil sketch, oil paint, watercolor, pixelate, halftone, dither | `<gencalc/image/effects.hpp>` |
| Lighting | Ambient occlusion, relight, god rays | `<gencalc/image/effects.hpp>` |
| Compositing | 17 blend modes, Porter-Duff (over/atop/inside/outside/xor), masking, multi-layer compose | `<gencalc/image/composite.hpp>` |
| Generation | Solid, gradients (linear/radial/conic), noise (white/value/Perlin/simplex/Worley/blue), patterns, shapes, text | `<gencalc/image/generate.hpp>` |
| Analysis | Histogram, perceptual hash (pHash/dHash/aHash), SSIM, PSNR, dominant colors, luminance, dynamic range | `<gencalc/image/analysis.hpp>` |
| C ABI | 60+ functions, opaque handle, container-native I/O | `<gencalc/image/abi.h>` |

All images are RGBA float32 in scene-referred linear light. All functions accept `ImageSource` for ABI mixing of container/buffer/procedural inputs.

### libgencalc_scene — 3D Scene Graph, Tessellation & Animation

| Domain | Functions | Header |
|---|---|---|
| Types | Vec3, Quat, Transform, AABB, BoundingSphere, Frustum, vertex formats (PNT/PNTBT/Skinned/Subdiv), Topology | `<gencalc/scene/types.hpp>` |
| Scene graph | Node CRUD, hierarchy traversal, world transform propagation, spatial queries (frustum/sphere/AABB/ray), BVH index | `<gencalc/scene/graph.hpp>` |
| Tessellation | Loop, Catmull-Clark, Butterfly, √3, PN-Triangles, Phong; adaptive factors; displacement mapping; normal recomputation; LOD chain generation; caching | `<gencalc/scene/tessellation.hpp>` |
| Animation | Keyframe tracks (float/Vec3/Quat), clips, playback state, evaluation, pose application, additive/override/layer blending, blend trees (1D/2D/additive/state machine) | `<gencalc/scene/animation.hpp>` |
| IK | CCD, FABRIK, two-bone solver, procedural modifiers (look-at, foot IK, ragdoll blend, breathing, walk cycle), retargeting | `<gencalc/scene/animation.hpp>` |
| Skeleton | Bone hierarchy, bind pose, skin matrix computation, dual quaternion skinning, GPU buffer packing | `<gencalc/scene/skeleton.hpp>` |
| Skinning | Linear blend skinning, dual quaternion skinning, normal/tangent skinning, morph targets, combined morph→skin | `<gencalc/scene/skinning.hpp>` |
| Render pipeline | Draw commands, frustum culling, occlusion culling, LOD selection, sorting (front-to-back/material/distance), full frame preparation | `<gencalc/scene/render_pipeline.hpp>` |
| C ABI | Node/mesh/animation/skeleton/tessellation/culling/IK functions | `<gencalc/scene/abi.h>` |

All scene data lives in GenContainer tables (memory for RT, MapDB for persistence). All geometry operations are parallelized.

### Storage Backends

| Backend | Use Case |
|---|---|
| `mapdb` | Persistent datasets, hash-indexed lookup, large numerical data |
| `memory` | Transient intermediates, RT audio/video buffers, scene state |
| `audio_buffer` | Lock-free ring buffer for sample-accurate audio I/O |
| `sqlite` | Relational queries, reporting, export |

### Build System

| Feature | Status |
|---|---|
| Auto-detect compiler (gcc/clang/msvc) | ✅ |
| Platform-specific flags (AVX2/FMA/pthread) | ✅ |
| Boost.Multiprecision discovery | ✅ |
| Optimization level control (O0–Os) | ✅ |
| Debug mode with symbols | ✅ |
| Extra user flags | ✅ |
| Static/shared linking | ✅ |
| Install targets | ✅ |
| Multi-library builds (plugin + math + DSP + image + scene) | ✅ |

---

## 🚀 Quick Start

```bash
git clone https://github.com/amatarazzoconsulting/gen_algo.git
cd gen_algo && pip install pyyaml

# Validate
python gen_algo.py validate --spec examples/polysynth.yaml --strict

# Generate + compile (auto-detects everything)
python gen_algo.py build --spec examples/polysynth.yaml --out gen/synth --compile

# Search functions
python gen_algo.py search "band-limited sawtooth oscillator"
python gen_algo.py search "adaptive tessellation camera distance"
python gen_algo.py search "ECDSA signature verification big integer"

# List by domain
python gen_algo.py functions --domain dsp
python gen_algo.py functions --domain image --format json
python gen_algo.py functions --domain scene
```

---

## 📚 Examples

### Polysynth Voice (DSP, float32, RT)

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: polysynth_voice, version: 1.0.0 }
data:
  - { name: voice_state, backend: memory, columns: [...] }
  - { name: audio_out, backend: audio_buffer, block_size: 256, sample_rate: 48000 }
pipelines:
  - name: voice
    precision: float32
    realtime: true
    input: { source: voice_state, filter: "active = true" }
    stages:
      - name: osc1
        type: dsp_node
        node: oscillator
        script: |
          freq = midi_to_freq(state.note + params.osc1_octave * 12)
          out = polyblep_saw(state.osc1_phase, freq, sample_rate, block_size)
          output.osc1 = out * params.osc1_level
      - name: filter
        type: dsp_node
        node: svf_filter
        script: |
          cutoff = params.filter_cutoff * (1.0 + state.env_level * params.filter_env_amt)
          lp, bp, hp = svf_process(input.osc1, cutoff, params.resonance, sample_rate, block_size)
          output.filtered = lp
      - name: envelope
        type: dsp_node
        node: adsr_envelope
        script: |
          env = adsr_process(state.env_stage, state.env_level, state.gate,
                             params.attack, params.decay, params.sustain, params.release,
                             sample_rate, block_size)
          output.out = input.filtered * env.output
    output: { table: audio_out, mode: append }
build: { optimize: O3, flags: ["-march=native", "-ffast-math"] }
```

### Image Post-Process Chain (float32, parallel)

```yaml
pipelines:
  - name: post_process
    precision: float32
    parallel: true
    input: { source: rendered_frame }
    stages:
      - name: bloom
        type: script
        script: |
          output.bloomed = img.bloom(input.frame, threshold=0.8, intensity=0.4, radius=12)
      - name: color_grade
        type: script
        script: |
          graded = img.curves(input.bloomed, [(0,0),(0.25,0.22),(0.5,0.52),(0.75,0.80),(1,1)])
          graded = img.vignette(graded, strength=0.3, midpoint=0.7)
          output.graded = graded
      - name: tonemap
        type: script
        script: |
          output.final = img.tonemap_aces(input.graded)
    output: { table: display_frame, mode: replace }
```

### Animated Tessellated Character (float32, RT, scene graph)

```yaml
pipelines:
  - name: character_frame
    precision: float32
    parallel: true
    realtime: true
    stages:
      - name: animate
        type: script
        script: |
          pose = animation.evaluate(clip, time)
          pose = animation.apply_look_at(pose, "head", camera_target, 0.8)
          pose = animation.apply_foot_ik(pose, "foot_l", ground_y, "hip")
          skeleton.apply_pose(pose, "nodes", "transforms")
      - name: skin
        type: script
        parallel_chunks: 8
        script: |
          mats = skeleton.compute_skin_matrices(skel, pose)
          skinning.skin_vertices_lbs(base_mesh, skinned, mats)
      - name: tessellate
        type: script
        parallel_chunks: 8
        script: |
          result = tessellation.subdivide_adaptive(
              skinned, indices, Patches_3, PN_Triangles,
              camera_pos, fov, viewport_h, target_error=1.0)
          output.vertices = result.vertices
          output.indices = result.indices
      - name: cull
        type: script
        script: |
          visible = render.frustum_cull("transforms", "bounds", frustum)
          render.sort_draw_commands(visible, FrontToBack)
          container.write("draw_commands", visible)
    output: { table: draw_commands, mode: replace }
```

### Crypto Integrity Ledger (bigint, parallel)

```yaml
pipelines:
  - name: verify_chain
    precision: bigint
    parallel: true
    input: { source: integrity_ledger, filter: "verified = false" }
    stages:
      - name: verify
        type: script
        parallel_chunks: 16
        script: |
          prev = container.lookup_prev("integrity_ledger", input.sensor_id, input.chain_hash)
          expected = hmac_sha512_bigint(prev.chain_hash, input.data_hash)
          valid = ecdsa_verify_bigint(input.data_hash || input.merkle_root,
                                       input.sig_r, input.sig_s, public_key)
          output.verified = (input.chain_hash == expected) && valid
    output: { table: integrity_ledger, mode: upsert }
```

---

## ⌨️ CLI

| Command | Purpose |
|---|---|
| `build --spec FILE [--compile]` | Validate → generate → optionally compile |
| `validate --spec FILE` | Validate only |
| `search QUERY...` | Natural-language function search |
| `functions [--domain X]` | List registered functions |
| `schema` | Print annotated schema |

**Key `build` flags:** `--compile` · `--out DIR` · `--gdc PATH` · `--jobs N` · `--strict` · `--report text|json`

| Exit | Meaning |
|---|---|
| 0 | Success |
| 1 | Validation error |
| 4 | Compilation failed |
| 10 | Missing dependency |

---

## 📦 Library Catalog

| Library | Headers | Functions | Domains |
|---|---|---|---|
| **libgencalc** | 17 | 200+ | math, numerics, linalg, signal, geometry, probability, stats, quantum, bigint, crypto, ai, parallel |
| **libgencalc_dsp** | 1 | 30+ | oscillators, filters, envelopes, dynamics, delay, effects, utility |
| **libgencalc_image** | 9 | 170+ | filter, transform, effects, composite, generate, analysis, io, types, ABI |
| **libgencalc_scene** | 7 | 80+ | graph, tessellation, animation, skeleton, skinning, render_pipeline, ABI |

**Total: 34 headers, 480+ functions, 5 libraries, 1 stable C ABI per library.**

---

## 🔗 Integration

| With | How |
|---|---|
| **gen_application** | Delegates `calculations:` to gen_algo; loads plugins via ABI |
| **gen_data_component** | Called by gen_algo for MapDB/memory/audio_buffer data layers |
| **gen_container** | All I/O through container ABI; shared instances across libraries |
| **Boost.Multiprecision** | Linked for arbitrary decimal + bigint; AVX2 accelerated |
| **cppux host** | Loads `.so` plugins; calls stable C ABI |
| **`.ps` scripts** | `calc.run()`, `img.*`, `dsp.*`, `scene.*` via Python bindings |

## 🤝 Contributing

New functions: add to `FUNCTION_REGISTRY` with dual syntax + description + domain. New DSP nodes: extend `<gencalc/dsp.hpp>` + registry. New image ops: extend appropriate `<gencalc/image/*.hpp>` + registry. New scene features: extend `<gencalc/scene/*.hpp>` + registry. Always validate:

```bash
python gen_algo.py validate --spec examples/*.yaml --strict
python gen_algo.py build --spec examples/polysynth.yaml --out gen/test --compile
```

## 📜 License

MIT — see [LICENSE](LICENSE).

## 🔭 Related

| Project | Description |
|---|---|
| [gen_application](https://github.com/amatarazzoconsulting/gen_application) | Application factory (UI + grants + .ps) |
| [gen_data_component](https://github.com/amatarazzoconsulting/gen_data_component) | GenContainer C++ data layer generator |
| [genetic_cipher](https://github.com/amatarazzoconsulting/genetic_cipher) | CNSA 2.0 sealed cipher components |
| [gen_kernel](https://github.com/amatarazzoconsulting/gen_kernel) | YAML-driven OS build factory |

---

<div align="center">

**Part of the GenContainer family · © 2026 Anthony Matarazzo**

*YAML declares. Scripts compute. C++ executes. One compiler, five domains, one ABI.*

</div>
```
