# gen_algo — Production Manual

**Version 1.4.0 · Schema `genalgo/v1` · Locked Feature Set**

---

## Table of Contents

1. [Overview](#1-overview)
2. [Installation](#2-installation)
3. [Architecture](#3-architecture)
4. [YAML Format Reference](#4-yaml-format-reference)
5. [Dual-Syntax Math Language](#5-dual-syntax-math-language)
6. [Function Registry](#6-function-registry)
7. [Pipeline Engine](#7-pipeline-engine)
8. [Precision & Arithmetic](#8-precision--arithmetic)
9. [Storage Backends](#9-storage-backends)
10. [libgencalc — Math & Numerics](#10-libgencalc--math--numerics)
11. [libgencalc_dsp — Audio Synthesis & Processing](#11-libgencalc_dsp--audio-synthesis--processing)
12. [libgencalc_image — Image Processing](#12-libgencalc_image--image-processing)
13. [libgencalc_scene — 3D Scene Graph, Tessellation & Animation](#13-libgencalc_scene--3d-scene-graph-tessellation--animation)
14. [C ABI Reference](#14-c-abi-reference)
15. [Build System](#15-build-system)
16. [CLI Reference](#16-cli-reference)
17. [Worked Examples](#17-worked-examples)
18. [Diagnostics Reference](#18-diagnostics-reference)
19. [Output Structure](#19-output-structure)
20. [Integration](#20-integration)
21. [Operations & Troubleshooting](#21-operations--troubleshooting)
22. [Appendices](#22-appendices)

---

## 1. Overview

### 1.1 What gen_algo is

`gen_algo.py` is an **algorithm compiler**. It reads a single YAML file containing pipeline definitions with embedded dual-syntax math/science scripts, and produces:

- A **headless cppux ABI plugin** (`.so`/`.dll`) exposing a stable C interface
- One or more **domain libraries** (math, DSP, image, scene graph) linked via Boost.Multiprecision + AVX
- A complete **CMake build system** with auto-detected compiler flags
- **Python bindings** for calling pipelines from `.ps` scripts
- A **searchable function catalog** with natural-language search

It is not an interpreter, notebook, or runtime. It is a **compiler** that transforms declarative mathematical specifications into optimized, type-safe, parallel-capable C++ code.

### 1.2 The invariant

> **YAML declares *what*. Scripts declare *how*. The compiler proves correctness at build time. The ABI guarantees stability at runtime.**

### 1.3 Five domains, one tool

| Domain | Library | Headers | Functions |
|---|---|---|---|
| Math & Numerics | libgencalc | 17 | 200+ |
| Audio DSP | libgencalc_dsp | 1 | 30+ |
| Image Processing | libgencalc_image | 9 | 170+ |
| 3D Scene Graph | libgencalc_scene | 7 | 80+ |
| Big Integer / Crypto | libgencalc (bigint/crypto) | 2 | 30+ |

**Total: 34 headers, 480+ functions, 5 libraries, 1 stable C ABI per library.**

### 1.4 Two languages, two jobs

| Language | Builds | Role |
|---|---|---|
| `.ps` | Applications (UI, forms, flows, projections) | Calls plugins via ABI |
| cxx / math script | Algorithms (pipelines, stages, formulas) | Compiled into plugins |

---

## 2. Installation

### 2.1 Requirements

| Component | Minimum | Recommended |
|---|---|---|
| Python | 3.9 | 3.11+ |
| PyYAML | any | latest |
| C++ compiler | gcc 10 / clang 12 / MSVC 19.29 | gcc 13 / clang 17 / MSVC 19.38 |
| CMake | 3.20 | 3.28+ |
| Boost | 1.75 | 1.84+ (Multiprecision header-only) |
| CPU | x86-64 or ARM64 | AVX2+FMA capable |
| RAM | 4 GB | 16 GB+ (for large tessellation/image pipelines) |

### 2.2 Sibling tools

| Tool | Required | Purpose |
|---|---|---|
| `gen_data_component.py` | For `--compile` | Builds MapDB/memory data layer |
| `gen-desktop` | For `.ps` compilation | AOT/VM bytecode compiler |
| `gcgen` | For vault/sealed artifacts | Genetic cipher key sealing |
| cppux runtime | For running plugins | Hosts ABI plugins |

Missing tools produce warnings, not failures. Emission always succeeds; compilation degrades gracefully.

### 2.3 Install

```bash
git clone https://github.com/amatarazzoconsulting/gen_algo.git
cd gen_algo
pip install pyyaml
python gen_algo.py --version
# gen_algo 1.4.0 (genalgo/v1)
```

---

## 3. Architecture

### 3.1 Compilation pipeline

```
algo.yaml
    │
    ▼
┌──────────────────────┐
│  AlgoSpecParser      │ ← Parse + validate YAML (C0xx diagnostics)
└──────────┬───────────┘
           │
    ┌──────▼──────────┐
    │ ScriptCompiler   │ ← Normalize symbolic → alphanumeric
    │                  │ ← Validate against FUNCTION_REGISTRY
    │                  │ ← Emit typed C++ with Doxygen
    └──────┬──────────┘
           │
    ┌──────▼──────────────┐
    │ PluginGenerator     │ ← Generate .hpp/.cpp/abi.h/CMakeLists.txt
    │                     │ ← Generate Python bindings
    │                     │ ← Generate function_catalog.json
    └──────┬──────────────┘
           │
    ┌──────▼──────────────────┐
    │ emit_data_component     │ ← Call gen_data_component.py
    └──────┬──────────────────┘
           │
    ┌──────▼──────────┐
    │ run_build        │ ← cmake configure + build (with --compile)
    └──────┬──────────┘
           │
           ▼
    gen/<name>/
    ├── lib<name>_plugin.so
    ├── libgencalc_<name>.so
    ├── <name>_bindings.py
    ├── function_catalog.json
    ├── algo_manifest.json
    └── build/
```

### 3.2 Runtime architecture

```
Host Application (.ps / C++ / Python)
    │
    ├── algo_create(config_json)
    ├── algo_run(handle, "pipeline", params_json)
    ├── algo_result(handle, "pipeline", out_buf, max_len)
    ├── algo_cancel(handle, "pipeline")
    │
    ▼
lib<name>_plugin.so (stable C ABI)
    │
    ├── Pipeline Stage 1 (script/function/dsp_node/visitor)
    ├── Pipeline Stage 2 (parallel_chunks: N)
    ├── ...
    ├── Pipeline Stage N
    │
    ▼
GenContainer (MapDB / memory / audio_buffer)
    │
    ├── Input tables ← read
    ├── Output tables ← write
    ├── Intermediate tables ← transient
    │
    ▼
libgencalc*.so (Boost.Multiprecision + AVX)
```

### 3.3 Data flow model

All data flows through GenContainer tables. Pipelines never hold raw pointers across stage boundaries. This enables:

- Zero-copy sharing between pipelines
- Persistent storage via MapDB
- Transient intermediates via memory backend
- Lock-free audio I/O via audio_buffer backend
- Cross-library interop (image → DSP → scene graph)

---

## 4. YAML Format Reference

### 4.1 Top-level structure

```yaml
apiVersion: genalgo/v1          # Required. Exact string.
kind: algorithm                 # Required. Exact string.

metadata:                       # Required
  name: <string>                # Required. [a-z][a-z0-9_]{0,63}
  version: <semver>             # Optional. Default "1.0.0"
  description: <string>         # Optional
  author: <string>              # Optional

data: [...]                     # Required. At least one source.
forms: [...]                    # Optional. Scientist input forms.
pipelines: [...]                # Required. At least one pipeline.
build: {...}                    # Optional. Compiler overrides.
```

### 4.2 `metadata`

| Key | Type | Required | Description |
|---|---|---|---|
| `name` | string | Yes | Identifier. `[a-z][a-z0-9_]{0,63}`. Used for namespaces, file names, ABI symbols |
| `version` | semver | No | Component version. Default `1.0.0` |
| `description` | string | No | Human-readable description |
| `author` | string | No | Author or team name |

### 4.3 `data`

List of GenContainer data sources:

```yaml
data:
  - name: <table_name>            # Required. Unique within spec.
    backend: <backend>            # Required. See §9.
    path: <string>                # Required for mapdb/sqlite. $STATE/ supported.
    access: read | readwrite      # Optional. Default readwrite.
    columns:                      # Required. At least one.
      - name: <col_name>          # Required.
        type: <type>              # Required. See type table below.
        primary_key: <bool>       # Optional.
        precision: <int>          # For decimal type.
        values: [<enum_vals>]     # For enum type.
        default: <any>            # Optional.
        sealed: <bool>            # Optional. Encrypt at rest.
    indexes:                      # Optional.
      - { name: <str>, columns: [<str>] }
    seed: [{<col>: <val>}]       # Optional. Initial rows.
    realtime: <bool>              # For audio_buffer. Lock-free ring buffer.
    block_size: <int>             # For audio_buffer. Samples per block.
    sample_rate: <int>            # For audio_buffer. Hz.
    channels: <int>               # For audio_buffer. Default 2.
    ring_buffer_frames: <int>     # For audio_buffer. Ring capacity.
```

**Column types:**

| Type | C++ (float pipeline) | C++ (bigint pipeline) | Notes |
|---|---|---|---|
| `uuid` | `std::string` | `std::string` | |
| `text` | `std::string` | `std::string` | |
| `memo` | `std::string` | `std::string` | |
| `blob` | `std::vector<uint8_t>` | `std::vector<uint8_t>` | Raw bytes |
| `int` | `int64_t` | `cpp_int` | |
| `real` | `double` | `double` | |
| `decimal` | `cpp_dec_float_50` | `cpp_dec_float_50` | Requires `precision:` |
| `money` | `cpp_dec_float_50` | `cpp_dec_float_50` | |
| `bool` | `bool` | `bool` | |
| `date` | `std::string` | `std::string` | ISO 8601 |
| `time` | `std::string` | `std::string` | ISO 8601 |
| `datetime` | `std::string` | `std::string` | ISO 8601 |
| `json` | `std::string` | `std::string` | JSON string |
| `enum` | `std::string` | `std::string` | Validated against `values:` |
| `ref` | `std::string` | `std::string` | Foreign key |
| `bigint128` | — | `int128_t` | bigint pipeline only |
| `bigint256` | — | `int256_t` | bigint pipeline only |
| `bigint512` | — | `int512_t` | bigint pipeline only |
| `bigint1024` | — | `int1024_t` | bigint pipeline only |
| `bigint_arbitrary` | — | `cpp_int` | bigint pipeline only |

### 4.4 `forms`

Optional scientist input parameter forms. Follows genapp/v1 form schema:

```yaml
forms:
  - name: <form_name>
    table: <table_name>
    fields:
      <field_name>:
        type: <field_type>        # text|int|decimal|combo|radio|slider|bool|...
        required: <bool>
        default: <any>
        label: <string>
        options: [<vals>]         # For combo/radio
        source: { query: <sql> }  # For dynamic combo
        min: <num>                # For slider/int/decimal
        max: <num>
        step: <num>               # For slider
```

### 4.5 `pipelines`

```yaml
pipelines:
  - name: <pipeline_name>         # Required. Unique.
    precision: <precision>        # Optional. Default float64.
    parallel: <bool>              # Optional. Default false.
    realtime: <bool>              # Optional. Default false.
    sample_rate: <int>            # Optional. For audio/DSP pipelines.
    block_size: <int>             # Optional. For audio/DSP pipelines.
    input:                        # Optional.
      source: <table_name>        # References data[].name
      filter: <string>            # SQL WHERE. ${params.x} interpolation.
    stages:                       # Required. At least one.
      - name: <stage_name>        # Required. Unique within pipeline.
        type: <stage_type>        # Required. See §7.
        script: |                 # For type: script
          <dual-syntax math code>
        parallel_chunks: <int>    # Optional. Thread count.
        node: <dsp_node_name>     # For type: dsp_node
        library: <string>         # For type: function
        function: <string>        # For type: function/aggregate
        visitor: <string>         # For type: visitor
        channel: <string>         # For type: ai_inference
        params: {<k>: <v>}       # Optional. Stage parameters.
        audio_rate: <bool>        # For dsp_node. Sample-rate processing.
    output:                       # Optional.
      table: <table_name>
      mode: append|replace|upsert # Default append.
    schedule: <schedule>          # Optional. on_demand|on_commit|cron.
```

### 4.6 `build`

```yaml
build:
  compiler: gcc|clang|msvc        # Optional. Auto-detected.
  optimize: O0|O1|O2|O3|Os       # Optional. Default O3.
  debug: <bool>                   # Optional. Default false.
  flags: [<extra CXXFLAGS>]      # Optional.
  boost_path: <path>              # Optional. Boost root.
  gencalc_path: <path>            # Optional. libgencalc root.
  cppux_path: <path>              # Optional. cppux include/lib.
  gencontainer_path: <path>       # Optional. gen_container include/lib.
  static_link: <bool>             # Optional. Default false.
```

---

## 5. Dual-Syntax Math Language

### 5.1 Principle

Every mathematical operation has **two equivalent representations**. Both compile to identical C++. Scientists use whichever reads naturally.

### 5.2 Complete symbol table

#### Core Math

| Symbolic | Alphanumeric | C++ Target |
|---|---|---|
| `√x` | `sqrt(x)` | `boost::multiprecision::sqrt` |
| `\|x\|` | `abs(x)` | `boost::multiprecision::abs` |
| `x²` | `pow(x, 2)` | `boost::multiprecision::pow` |
| `x³` | `pow(x, 3)` | `boost::multiprecision::pow` |
| `eˣ` | `exp(x)` | `boost::multiprecision::exp` |
| `ln(x)` | `log(x)` | `boost::multiprecision::log` |
| `sin(θ)` | `sin(x)` | `boost::multiprecision::sin` |
| `cos(θ)` | `cos(x)` | `boost::multiprecision::cos` |
| `tan(θ)` | `tan(x)` | `boost::multiprecision::tan` |
| `π` | `pi` | `boost::math::constants::pi<T>()` |
| `∞` | `INFINITY` | `std::numeric_limits<T>::infinity()` |

#### Calculus & PDE

| Symbolic | Alphanumeric | C++ Target |
|---|---|---|
| `∫ f dx` | `integrate(f, domain)` | `gencalc::numerics::integrate` |
| `df/dx` | `differentiate(f, x)` | `gencalc::numerics::differentiate` |
| `∂f/∂x` | `partial(f, x)` | `gencalc::numerics::partial_derivative` |
| `∇²f` | `laplacian(f)` | `gencalc::numerics::laplacian` |
| `∇·F` | `divergence(F)` | `gencalc::numerics::divergence` |
| `∇×F` | `curl(F)` | `gencalc::numerics::curl` |

#### Linear Algebra

| Symbolic | Alphanumeric | C++ Target |
|---|---|---|
| `Ax=b` | `solve(A, b)` | `gencalc::linalg::solve` |
| `λᵢ(M)` | `eigenvalues(M)` | `gencalc::linalg::eigenvalues` |
| `det(A)` | `determinant(A)` | `gencalc::linalg::determinant` |
| `A⁻¹` | `inverse(A)` | `gencalc::linalg::inverse` |
| `Aᵀ` | `transpose(A)` | `gencalc::linalg::transpose` |
| `Tr(A)` | `trace(A)` | `gencalc::linalg::trace` |
| `A·B` | `dot(A, B)` | `gencalc::geometry::dot_product` |
| `A×B` | `cross(A, B)` | `gencalc::geometry::cross_product` |
| `\|ψ\|²` | `norm_squared(v)` | `gencalc::linalg::norm_squared` |

#### Quantum Mechanics

| Symbolic | Alphanumeric | C++ Target |
|---|---|---|
| `⟨a\|O\|b⟩` | `inner_product(a, O, b)` | `gencalc::quantum::inner_product` |
| `⟨ψ\|O\|ψ⟩` | `expectation_value(ψ, O)` | `gencalc::quantum::expectation_value` |
| `[A,B]` | `commutator(A, B)` | `gencalc::quantum::commutator` |
| `A⊗B` | `tensor_product(A, B)` | `gencalc::quantum::tensor_product` |
| `ℏ` | `hbar` | `gencalc::constants::hbar` |

#### Signal Processing

| Symbolic | Alphanumeric | C++ Target |
|---|---|---|
| `𝓕{f}` | `fft(signal)` | `gencalc::signal::fft` |
| `𝓕⁻¹{F}` | `ifft(spectrum)` | `gencalc::signal::ifft` |
| `f*g` | `convolve(f, g)` | `gencalc::signal::convolve` |

#### Geometry

| Symbolic | Alphanumeric | C++ Target |
|---|---|---|
| `d(a,b)` | `distance(a, b, metric)` | `gencalc::geometry::distance` |
| `v̂` | `normalize(v)` | `gencalc::geometry::normalize` |

#### Probability & Statistics

| Symbolic | Alphanumeric | C++ Target |
|---|---|---|
| `X~𝒟` | `sample(dist, params, n)` | `gencalc::probability::sample` |
| `μ` | `mean(data)` | `gencalc::stats::mean` |
| `σ²` | `variance(data)` | `gencalc::stats::variance` |
| `ρ(X,Y)` | `correlation(X, Y)` | `gencalc::stats::correlation` |

#### Discrete / Parallel

| Symbolic | Alphanumeric | C++ Target |
|---|---|---|
| `Σ(i,a,b) expr` | `sum(i, a, b, expr)` | `gencalc::parallel::parallel_sum` |
| `Π(i,a,b) expr` | `product(i, a, b, expr)` | `gencalc::parallel::parallel_product` |
| `⊕(values)` | `reduce(op, values)` | `gencalc::parallel::reduce` |

#### Big Integer & Crypto

| Symbolic | Alphanumeric | C++ Target |
|---|---|---|
| `a mod n` | `bigint_mod(a, n)` | `gencalc::bigint::mod` |
| `aᵉ mod n` | `bigint_powm(a, e, n)` | `gencalc::bigint::powm` |
| `gcd(a,b)` | `bigint_gcd(a, b)` | `gencalc::bigint::gcd` |
| `prime?(n)` | `bigint_is_prime(n, rounds)` | `gencalc::bigint::is_prime` |
| `SHA256ₙ(d)` | `sha256_bigint(data)` | `gencalc::crypto::sha256_bigint` |
| `HMAC₅₁₂(k,m)` | `hmac_sha512_bigint(k, m)` | `gencalc::crypto::hmac_sha512_bigint` |
| `Sign(m,k)` | `ecdsa_sign_bigint(m, k)` | `gencalc::crypto::ecdsa_sign_bigint` |
| `Verify(m,r,s,Q)` | `ecdsa_verify_bigint(m,r,s,Q)` | `gencalc::crypto::ecdsa_verify_bigint` |

#### AI / ML

| Symbolic | Alphanumeric | C++ Target |
|---|---|---|
| `AI(m,x)` | `infer(channel, input)` | `gencalc::ai::infer` |
| `argmin f(x)` | `optimize(obj, bounds, method)` | `gencalc::ai::optimize` |
| `E(x)` | `embed(data, model)` | `gencalc::ai::embed` |

### 5.3 Greek letters

| Symbol | Name | | Symbol | Name |
|---|---|---|---|---|
| α | alpha | | ξ | xi |
| β | beta | | ρ | rho |
| γ | gamma | | σ | sigma |
| δ | delta | | τ | tau |
| ε | epsilon | | χ | chi |
| λ | lambda | | ψ | psi |
| μ | mu | | Ψ | Psi |
| ω | omega | | φ | phi |
| Ω | Omega | | θ | theta |
| π | pi | | ∂ | partial |
| ℏ | hbar | | ∇ | nabla |

### 5.4 Compilation rules

1. Symbolic patterns applied via regex in priority order (longest match first).
2. After normalization, all identifiers validated against `FUNCTION_REGISTRY`.
3. Unknown identifiers pass through as C++ variable names.
4. Field access: `input.col` → `in_row.col`, `output.col` → `out_row.col`, `params.x` → `p.at("x")`.
5. `for i in range(N)` → C++ for-loop with `size_t`.
6. Assignment `var = expr` → `numeric_t var = expr;`.
7. `bigint('0xDEAD')` → `boost::multiprecision::cpp_int("0xDEAD")`.

---

## 6. Function Registry

### 6.1 Structure

Every registered function carries:

```python
{
    "symbolic": "⟨a|O|b⟩",
    "signature": "inner_product(bra, op, ket)",
    "returns": "numeric_t",
    "description": "Quantum matrix element ⟨a|O|b⟩ = Σᵢⱼ aᵢ*Oᵢⱼbⱼ.",
    "domain": "quantum",
    "params": {"bra": "⟨a|", "op": "operator", "ket": "|b⟩"},
    "example": "E = inner_product(ψ, H, ψ)",
    "cpp": "gencalc::quantum::inner_product",
    "lib": "quantum"
}
```

### 6.2 Domains

| Domain | Count | Key Functions |
|---|---|---|
| `math` | 40+ | sqrt, pow, exp, log, sin, cos, gamma, erf, bessel |
| `calculus` | 7 | integrate, differentiate, partial, laplacian, divergence, curl, gradient |
| `linear_algebra` | 15+ | solve, eigenvalues, determinant, inverse, SVD, CG, GMRES |
| `quantum` | 10 | inner_product, expectation_value, commutator, tensor_product, evolve |
| `signal` | 10 | fft, ifft, convolve, fir, iir, butterworth, window |
| `geometry` | 15+ | distance, area, volume, normalize, ray intersection, transforms |
| `probability` | 15+ | sample, pdf, cdf, normal, poisson, MCMC, t_test |
| `stats` | 12 | mean, variance, correlation, regression, running_stats |
| `bigint` | 12 | mod, powm, gcd, inv_mod, is_prime, factorize, CRT |
| `crypto` | 8 | sha256, hmac, merkle, ecdsa_sign/verify, rsa |
| `ai` | 5 | infer, optimize, embed, search_similar |
| `dsp` | 30+ | polyblep_*, svf_process, adsr_process, delay_line, compressor |
| `image` | 170+ | blur, sharpen, edge, morph, resize, blend, composite, generate |
| `scene` | 80+ | transform, tessellate, animate, skin, cull, IK |
| `parallel` | 5 | parallel_for, parallel_reduce, parallel_map, thread_pool |

### 6.3 Searching

```bash
# Natural language
python gen_algo.py search "band-limited sawtooth oscillator anti-aliased"
python gen_algo.py search "adaptive tessellation camera distance"
python gen_algo.py search "ECDSA signature verification big integer"

# By domain
python gen_algo.py functions --domain dsp
python gen_algo.py functions --domain image --format json
python gen_algo.py functions --domain scene

# Full catalog export
python gen_algo.py functions --format json > full_catalog.json
```

---

## 7. Pipeline Engine

### 7.1 Stage types

| Type | Description | Required Keys |
|---|---|---|
| `script` | Embedded dual-syntax math/science code | `script` |
| `function` | External library function call | `library`, `function` |
| `visitor` | Dataset traversal with accumulator | `visitor` |
| `aggregate` | Reduction operation over dataset | `function` |
| `ai_inference` | AI model invocation via channel | `channel` |
| `dsp_node` | First-class DSP processing node | `node` |
| `geometry` | Geometric computation | `operation` |
| `probability` | Statistical/probabilistic computation | `operation` |

### 7.2 Execution model

```
Input Table → Load Rows → Stage 1 → Stage 2 → ... → Stage N → Write Output
                              │
                    ┌─────────┴─────────┐
                    │ parallel_chunks: N │
                    │ Thread 0: rows 0..K│
                    │ Thread 1: rows K..2K│
                    │ ...                │
                    └───────────────────┘
```

- Stages execute **sequentially** by default.
- Within a stage, `parallel_chunks: N` divides rows across N threads.
- When `parallel: true` at pipeline level, independent stages may execute concurrently.
- When `realtime: true`, no heap allocation, no locks, bounded latency.

### 7.3 Parameter interpolation

Parameters referenced as `${params.x}` support sample-accurate automation when the pipeline has `sample_rate` and `block_size` set. The compiler generates linear interpolation between parameter updates within each processing block.

### 7.4 Cross-dataset joins

Stages can reference multiple tables via container API:

```python
cal = container.lookup("calibration", input.sensor_id)
prev = container.lookup_prev("ledger", input.sensor_id, input.hash_chain)
```

The compiler validates that all referenced tables exist in `data:` and that accessed columns are defined.

---

## 8. Precision & Arithmetic

### 8.1 Precision modes

| Mode | C++ Type | Bits | AVX | Use Case |
|---|---|---|---|---|
| `float32` | `float` | 32 | SSE/NEON | Audio DSP, real-time graphics |
| `float64` | `double` | 64 | HW FPU | General purpose, reporting |
| `float128` | `boost::float128` | 128 | Partial | High-precision physics |
| `decimal128` | `cpp_dec_float_50` | ~166 | No | Exact decimal, finance |
| `arbitrary` | `cpp_dec_float_100` | ~333 | ✅ AVX2 | Quantum chemistry, metrology |
| `bigint` | `cpp_int` | Unlimited | ✅ AVX2 | Cryptography, number theory |

### 8.2 Per-pipeline selection

Each pipeline selects its own precision. Multiple precisions coexist in the same plugin:

```yaml
pipelines:
  - name: audio_voice
    precision: float32          # RT audio
  - name: crypto_verify
    precision: bigint           # Exact integer arithmetic
  - name: report_summary
    precision: float64          # Fast aggregation
```

### 8.3 Big integer column types

When a pipeline uses `precision: bigint`, columns may use `bigint128`, `bigint256`, `bigint512`, `bigint1024`, or `bigint_arbitrary`. These map to Boost.Multiprecision fixed-width and arbitrary-precision integer types.

Big integers cross the C ABI as hex strings via `algo_result_bigint()` and `algo_set_param_bigint()`.

### 8.4 AVX acceleration

When `precision: arbitrary` or `precision: bigint` is selected and the target CPU supports AVX2+FMA:

- Vectorized multi-word decimal/bigint arithmetic
- Parallel digit-block operations across 256-bit registers
- Fused multiply-add for inner products and matrix operations
- SIMD-accelerated normalization and comparison

The generated CMakeLists.txt automatically adds `-mavx2 -mfma -O3`.

---

## 9. Storage Backends

| Backend | Persistence | Latency | Use Case |
|---|---|---|---|
| `mapdb` | Disk | μs hash lookup | Large datasets, persistent state, indexed lookup |
| `memory` | RAM only | ns | Transient intermediates, scene state, FFT buffers |
| `audio_buffer` | Lock-free ring | Sample-accurate | Real-time audio I/O, zero-copy streaming |
| `sqlite` | Disk | ms | Relational queries, reporting, export |
| `postgresql` | Network | ms | Enterprise shared storage |
| `csv/json/xml` | Disk | ms | Import/export interchange |

### 9.1 Audio buffer specifics

```yaml
- name: audio_out
  backend: audio_buffer
  realtime: true
  block_size: 256
  sample_rate: 48000
  channels: 2
  ring_buffer_frames: 16384
  columns:
    - { name: frame, type: int, primary_key: true }
    - { name: left, type: real }
    - { name: right, type: real }
```

Lock-free single-producer/single-consumer ring buffer. No mutexes. Bounded latency = `ring_buffer_frames / sample_rate`.

### 9.2 Image storage convention

Images stored as flat RGBA float32 blobs in MapDB/memory:

```yaml
- name: images
  backend: memory
  columns:
    - { name: id, type: text, primary_key: true }
    - { name: width, type: int }
    - { name: height, type: int }
    - { name: data, type: blob }          # float32[w*h*4], RGBA row-major
    - { name: color_space, type: enum, values: [linear_srgb, linear_rec709, xyz] }
```

All image library functions read/write through this schema via `ImageSource` abstraction.

---

## 10. libgencalc — Math & Numerics

### 10.1 Headers

| Header | Contents |
|---|---|
| `<gencalc/types.hpp>` | Numeric type traits, precision selection, SIMD detection |
| `<gencalc/constants.hpp>` | Mathematical and physical constants to arbitrary precision |
| `<gencalc/math.hpp>` | Elementary functions (40+): sqrt, pow, exp, log, trig, hyperbolic, special |
| `<gencalc/numerics.hpp>` | Integration (GK/Simpson/Romberg/GL), differentiation, ODE solvers (RK4/RK45/implicit Euler), root finding (bisection/Newton/Brent), interpolation (cubic/Lagrange/spline) |
| `<gencalc/linalg.hpp>` | Dense/sparse linear algebra: solve, LU, QR, Cholesky, SVD, eigenvalues, CG, GMRES, CSR sparse |
| `<gencalc/signal.hpp>` | FFT/IFFT, convolution, FIR/IIR filters, Butterworth design, windowing, spectral analysis |
| `<gencalc/geometry.hpp>` | Vec2/3/4, Mat3/4, distances, areas, volumes, affine/perspective transforms, ray/AABB/sphere intersection, coordinate transforms |
| `<gencalc/probability.hpp>` | 10 distributions (PDF/CDF/quantile), sampling, MCMC, hypothesis tests (t-test, χ², KS, Mann-Whitney) |
| `<gencalc/stats.hpp>` | Descriptive stats, linear/polynomial regression, running online statistics |
| `<gencalc/quantum.hpp>` | Inner products, expectation values, commutators, tensor products, time evolution (explicit/RK4), measurement, Pauli operators |
| `<gencalc/bigint.hpp>` | Modular arithmetic, primality (Miller-Rabin), factorization (Pollard rho), CRT, bit manipulation, hex serialization |
| `<gencalc/crypto.hpp>` | SHA-256/512, HMAC, Merkle trees, ECDSA (P-256/P-384), RSA keygen/encrypt/decrypt |
| `<gencalc/ai.hpp>` | Model inference, numerical optimization (gradient descent/L-BFGS/Nelder-Mead/Bayesian/CMA-ES), embeddings, similarity search |
| `<gencalc/parallel.hpp>` | parallel_for/reduce/map, thread pool |
| `<gencalc/dispatch.hpp>` | Runtime ABI function dispatch table |
| `<gencalc/serialize.hpp>` | Hex/JSON serialization for ABI transport |
| `<gencalc/error.hpp>` | Error handling, NaN/Inf detection |
| `<gencalc/memory.hpp>` | RT-safe allocators, aligned memory, pool allocators |

All functions templated on numeric type T. All support float32 through arbitrary precision.

---

## 11. libgencalc_dsp — Audio Synthesis & Processing

### 11.1 Header: `<gencalc/dsp.hpp>`

| Category | Functions | RT-Safe |
|---|---|---|
| **Oscillators** | `polyblep_saw`, `polyblep_square`, `polyblep_triangle`, `sine_osc`, `wavetable_osc`, `white_noise` | ✅ All |
| **Filters** | `svf_process` (2-pole multimode LP/BP/HP/notch), `allpass_process`, `comb_filter`, `butterworth_lowpass/highpass/bandpass` | ✅ SVF, allpass, comb |
| **Envelopes** | `adsr_process` (sample-accurate, exponential curves) | ✅ |
| **Dynamics** | `brickwall_limiter`, `compressor` | ✅ |
| **Delay lines** | `DelayLine<T>` class (lock-free circular buffer, linear/cubic interp) | ✅ |
| **Effects** | Chorus (3-voice LFO-modulated), stereo delay (cross-feedback + damping), plate reverb (Dattorro topology) | ⚠️ Reverb uses pre-allocated buffers |
| **Utility** | `midi_to_freq`, `freq_to_midi`, `db_to_linear`, `linear_to_db`, `cents_to_ratio`, `fade_in/out`, `crossfade` | ✅ All |

### 11.2 Real-time safety contract

Functions marked RT-safe guarantee:
- No heap allocation
- No locks or atomics (except lock-free ring buffers)
- No syscalls or file I/O
- Bounded execution time per block
- All memory pre-allocated at initialization

### 11.3 Block processing model

All DSP functions operate on blocks of `block_size` samples. State (phase accumulators, filter memories, envelope levels, delay buffers) is passed by reference and updated in-place. This enables sample-accurate continuity across blocks without global state.

---

## 12. libgencalc_image — Image Processing

### 12.1 Design principles

- **RGBA float32 only.** Scene-referred linear light. No integer formats internally.
- **MapDB/memory native.** All I/O through container ABI. `ImageSource` abstraction mixes container, buffer, and procedural inputs.
- **Block-parallel.** All operations support tiled parallel execution (default 64×64).
- **RT-safe subset.** Functions marked RT-safe perform no allocation.

### 12.2 Headers

| Header | Contents | Function Count |
|---|---|---|
| `<gencalc/image/types.hpp>` | RGBA pixel, ImageBuffer, ImageSource, ColorSpace, Interpolation, EdgeMode, BlendMode, ParallelConfig | — |
| `<gencalc/image/io.hpp>` | Container load/save, PNG/EXR/HDR/JPEG file I/O, color space conversion, tone mapping (Reinhard/ACES/filmic), exposure | 15 |
| `<gencalc/image/filter.hpp>` | Convolution (general/separable), box/Gaussian/motion/radial/bilateral/median/Kuwahara blur, unsharp mask, deconvolution sharpen, Sobel/Prewitt/Laplacian/Canny/Scharr edge detection, erode/dilate/open/close/gradient/tophat/blackhat morphology, FFT frequency filtering, NL-means/wavelet/guided denoise | 35 |
| `<gencalc/image/transform.hpp>` | Resize (6 interpolation modes), crop, pad, rotate (90/180/270/arbitrary), flip, affine, perspective, barrel/pincushion/swirl/ripple/displace distortion, mesh warp | 20 |
| `<gencalc/image/effects.hpp>` | Brightness/contrast, levels, curves, HSL, color balance, selective color, vibrance, white balance, channel mixer, invert, posterize, threshold, solarize, vignette, grain, bloom, lens flare, chromatic aberration, DOF, tilt-shift, pencil sketch, oil paint, watercolor, pixelate, halftone, dither, ambient occlusion, relight, god rays, premultiply/unpremultiply alpha, channel extract/replace | 40 |
| `<gencalc/image/composite.hpp>` | 17 blend modes, Porter-Duff (over/atop/inside/outside/xor), masking (luminance/alpha/gradient), multi-layer composition | 15 |
| `<gencalc/image/generate.hpp>` | Solid, linear/radial/conic gradients, noise (white/value/Perlin/simplex/Worley/blue), checkerboard/grid/stripes patterns, shapes (rect/circle/ellipse/line/polygon), bitmap text | 20 |
| `<gencalc/image/analysis.hpp>` | Histogram, perceptual hash (pHash/dHash/aHash), SSIM, PSNR, MSE, dominant colors, average luminance, dynamic range, over/underexposure detection | 12 |
| `<gencalc/image/abi.h>` | Complete C ABI: 60+ functions, opaque handle, container-native I/O | 60+ |

**Total: 170+ functions across 9 headers.**

---

## 13. libgencalc_scene — 3D Scene Graph, Tessellation & Animation

### 13.1 Design principle

> **The scene graph is data, not code.** Nodes, transforms, meshes, materials, animations, skeletons, and poses are all GenContainer tables. Tessellation, skinning, culling, and LOD are compiled pipelines that read/write these tables.

### 13.2 Headers

| Header | Contents | Function Count |
|---|---|---|
| `<gencalc/scene/types.hpp>` | Vec3, Quat, Transform, AABB, BoundingSphere, Frustum, vertex formats (PNT/PNTBT/Skinned/Subdiv), Topology enum, NodeType enum | — |
| `<gencalc/scene/graph.hpp>` | Node CRUD, hierarchy traversal (DFS/BFS), world transform propagation (parallel), spatial queries (frustum/sphere/AABB/ray), BVH spatial index | 15 |
| `<gencalc/scene/tessellation.hpp>` | Loop/Catmull-Clark/Butterfly/√3/PN-Triangles/Phong subdivision, adaptive tessellation factors, displacement mapping, normal/tangent recomputation, LOD chain generation, tessellation caching | 15 |
| `<gencalc/scene/animation.hpp>` | Keyframe tracks (float/Vec3/Quat), clips, playback state, pose evaluation/application, additive/override/layer blending, blend trees (1D/2D/additive/state machine), IK (CCD/FABRIK/two-bone), procedural modifiers (look-at/foot IK/ragdoll/breathing/walk cycle), retargeting | 25 |
| `<gencalc/scene/skeleton.hpp>` | Bone hierarchy, bind pose, skin matrix computation, culled skin matrices, GPU buffer packing, dual quaternion skinning | 10 |
| `<gencalc/scene/skinning.hpp>` | Linear blend skinning, dual quaternion skinning, normal/tangent skinning, morph targets, combined morph→skin pipeline | 8 |
| `<gencalc/scene/render_pipeline.hpp>` | Draw commands, frustum culling, occlusion culling, LOD selection, sorting (front-to-back/material/distance), full frame preparation | 10 |
| `<gencalc/scene/abi.h>` | Complete C ABI: node/mesh/animation/skeleton/tessellation/culling/IK | 25 |

**Total: 80+ functions across 7 headers + ABI.**

### 13.3 Standard scene tables

| Table | Backend | Columns |
|---|---|---|
| `scene_nodes` | memory | id, parent, name, type, local_transform, flags |
| `transforms` | memory | node_id, world_position, world_rotation, world_scale, world_matrix |
| `meshes` | mapdb/memory | id, vertex_data, index_data, topology, aabb, lod_levels |
| `materials` | mapdb | id, shader_params, texture_refs, blend_mode |
| `animations` | mapdb | clip_id, track_data, duration, loop |
| `skeletons` | memory | skeleton_id, bone_data, bind_pose, inverse_bind |
| `morph_targets` | mapdb | mesh_id, target_name, position_deltas, normal_deltas |
| `lights` | memory | id, type, color, intensity, shadow_params |
| `cameras` | memory | id, projection, view_matrix, frustum_planes |
| `draw_commands` | memory | mesh_id, material_id, world_transform, sort_key, lod_level |

### 13.4 Tessellation schemes

| Scheme | Input Topology | Adaptive | Description |
|---|---|---|---|
| Loop | Triangles | ✅ | Subdivision surface for triangle meshes |
| Catmull-Clark | Quads | ✅ | Industry-standard quad subdivision |
| Butterfly | Triangles | ✅ | Interpolating subdivision (preserves vertices) |
| √3 | Triangles | ✅ | Slow-growing triangle subdivision |
| PN-Triangles | Triangles | ✅ | Point-normal quadratic approximation |
| Phong | Triangles | ✅ | Normal-interpolated tessellation |
| Displacement | Any | ✅ | Height-map displacement on subdivided mesh |

### 13.5 Animation features

- **Keyframe interpolation:** Step, Linear, CubicSpline, Slerp, Hermite
- **Blend trees:** 1D parameter-driven, 2D triangular/grid, additive layers, state machines
- **IK solvers:** CCD (cyclic coordinate descent), FABRIK, two-bone analytical
- **Procedural modifiers:** Look-at, foot IK, ragdoll blending, breathing, walk cycles
- **Retargeting:** Bone mapping with scale/offset compensation

---

## 14. C ABI Reference

### 14.1 Core ABI (`<name>_abi.h`)

```c
typedef void* algo_handle_t;

algo_handle_t algo_create(const char* config_json);
void          algo_destroy(algo_handle_t handle);

int           algo_run(algo_handle_t h, const char* pipeline, const char* params_json);
int           algo_status(algo_handle_t h, char* out_json, size_t max_len);
int           algo_result(algo_handle_t h, const char* pipeline, char* out_json, size_t max_len);
int           algo_cancel(algo_handle_t h, const char* pipeline);

int           algo_list_pipelines(algo_handle_t h, char* out_json, size_t max_len);
int           algo_search_functions(algo_handle_t h, const char* query, char* out_json, size_t max_len);

int           algo_result_bigint(algo_handle_t h, const char* pipeline,
                                 const char* field, char* out_hex, size_t max_len);
int           algo_set_param_bigint(algo_handle_t h, const char* pipeline,
                                    const char* param, const char* hex_value);

const char*   algo_version(void);
const char*   algo_precision(algo_handle_t h, const char* pipeline);
```

### 14.2 Image ABI (`<gencalc/image/abi.h>`)

```c
typedef void* img_handle_t;

img_handle_t img_create(int width, int height);
img_handle_t img_load_container(const char* table, const char* id);
void         img_save_container(img_handle_t h, const char* table, const char* id);
void         img_destroy(img_handle_t h);

/* Pixel access */
void  img_get_pixel(img_handle_t h, int x, int y, float* rgba);
void  img_set_pixel(img_handle_t h, int x, int y, const float* rgba);
void* img_raw_data(img_handle_t h);

/* Filter / Transform / Effects / Composite / Generate / Analysis */
/* 60+ functions — see §12.2 */
```

### 14.3 Scene ABI (`<gencalc/scene/abi.h>`)

```c
typedef void* scene_handle_t;

scene_handle_t scene_create(void);
void           scene_destroy(scene_handle_t h);

/* Nodes */
uint64_t scene_create_node(scene_handle_t h, int type, const char* name, uint64_t parent);
void     scene_set_transform(scene_handle_t h, uint64_t id, float px,py,pz, qx,qy,qz,qw, sx,sy,sz);
void     scene_update_transforms(scene_handle_t h, uint64_t root);

/* Animation */
int  scene_load_clip(scene_handle_t h, const char* table, const char* id);
int  scene_play_clip(scene_handle_t h, const char* clip_id, float speed, int loop);
void scene_advance(scene_handle_t h, float dt);

/* Tessellation */
int scene_subdivide(scene_handle_t h, uint64_t mesh_id, int scheme, int levels, ...);
int scene_subdivide_adaptive(scene_handle_t h, uint64_t mesh_id, int scheme, ...);

/* Skinning */
int scene_compute_skin_matrices(scene_handle_t h, float* out_buffer, size_t max_bones);

/* Culling */
int scene_frustum_cull(scene_handle_t h, const float* view_proj_16, uint64_t* out_ids, ...);

/* IK */
int scene_solve_ik(scene_handle_t h, const char* root, const char* end, ...);
```

### 14.4 Library ABI (`gencalc_*`)

```c
void* gencalc_create(const char* pipeline_name, const char* precision);
int   gencalc_execute(void* handle, const char* input_table, const char* output_table,
                      const char* filter, const char* output_mode);
void  gencalc_destroy(void* handle);
const char* gencalc_version(void);
```

---

## 15. Build System

### 15.1 Auto-detection

`gen_algo.py` auto-detects:
- Compiler: tries `g++`, `clang++`, `cl` in order
- CMake: searches PATH
- Boost: uses `find_package(Boost REQUIRED COMPONENTS multiprecision)`
- Platform flags: AVX2/FMA on Linux/macOS, `/arch:AVX2` on Windows

### 15.2 Generated CMakeLists.txt

Includes:
- Compiler-specific C++20 flags
- Platform-specific SIMD flags
- Boost.Multiprecision discovery
- Thread library linking
- Visibility settings (hidden by default)
- Install targets for libraries, headers, and manifests

### 15.3 Build overrides

Via YAML `build:` section:

```yaml
build:
  compiler: clang
  optimize: O2
  debug: true
  flags: ["-fsanitize=address", "-DDEBUG_LOGGING"]
  boost_path: "/opt/boost_1_84"
  static_link: true
```

### 15.4 Compilation workflow

```bash
# Generate only
python gen_algo.py build --spec algo.yaml --out gen/algo

# Generate + compile
python gen_algo.py build --spec algo.yaml --out gen/algo --compile

# With custom toolchain paths
python gen_algo.py build --spec algo.yaml --out gen/algo --compile \
    --gdc /usr/local/bin/gen_data_component.py --jobs 16
```

---

## 16. CLI Reference

### 16.1 Commands

```
gen_algo.py <command> [options]
```

| Command | Purpose |
|---|---|
| `build --spec FILE` | Validate → generate C++ → optionally compile |
| `validate --spec FILE` | Validate only, no code generation |
| `search QUERY...` | Natural-language function catalog search |
| `functions [--domain X]` | List registered functions |
| `schema [--format yaml\|json]` | Print annotated schema example |

### 16.2 `build` options

| Option | Default | Description |
|---|---|---|
| `--spec FILE` | — | **Required.** Input YAML path |
| `--out DIR` | `gen/algo` | Output directory |
| `--compile` | off | Run cmake configure + build |
| `--gdc PATH` | `$PATH` | Path to gen_data_component.py |
| `--jobs N` | CPU count | Parallel build jobs |
| `--strict` | off | Treat warnings as errors |
| `--report text\|json` | `text` | Diagnostic output format |

### 16.3 `search` options

| Option | Default | Description |
|---|---|---|
| `QUERY` | — | **Required.** Natural language query |
| `--top-k N` | 5 | Number of results |
| `--format text\|json` | `text` | Output format |

### 16.4 `functions` options

| Option | Default | Description |
|---|---|---|
| `--domain DOMAIN` | all | Filter by domain |
| `--format text\|json` | `text` | Output format |

### 16.5 Exit codes

| Code | Meaning |
|---|---|
| 0 | Success |
| 1 | Validation error |
| 4 | Compilation failed |
| 10 | Missing dependency |
| 130 | Interrupted |

---

## 17. Worked Examples

### 17.1 Polysynth Voice (DSP, float32, RT)

See README.md §Examples for full YAML. Key points:
- `precision: float32` for sample-accurate audio
- `realtime: true` for lock-free processing
- `dsp_node` stages for oscillator, filter, envelope
- `audio_buffer` backend for output
- PolyBLEP anti-aliased oscillators
- SVF filter with envelope modulation
- Sample-accurate ADSR

### 17.2 Multi-Dataset Lab Analysis (mixed precision, bigint crypto)

See README.md §Examples for full YAML. Key points:
- Three pipelines at three precisions (`arbitrary`, `bigint`, `float64`)
- Five MapDB/memory datasets including bigint256/512 columns
- Cross-dataset calibration join
- SHA-256/HMAC-SHA-512 integrity chain
- ECDSA signing/verification
- FFT spectral analysis
- AI anomaly detection

### 17.3 Image Post-Process Chain (float32, parallel)

See README.md §Examples for full YAML. Key points:
- All stages operate on RGBA float32 in linear light
- Bloom → curves → vignette → ACES tonemap
- Parallel tiled processing
- Container-native I/O (no file access)

### 17.4 Animated Tessellated Character (float32, RT, scene graph)

See README.md §Examples for full YAML. Key points:
- Animation evaluation with IK
- Skeletal skinning (LBS or DQS)
- Adaptive PN-Triangle tessellation
- Frustum culling + front-to-back sort
- All scene data in GenContainer tables

---

## 18. Diagnostics Reference

### 18.1 C0xx — Spec validation

| Code | Meaning |
|---|---|
| C001 | Invalid or missing apiVersion |
| C002 | Invalid kind |
| C003 | Missing metadata.name |
| C004 | metadata.name format invalid |
| C010 | Pipeline missing name |
| C011 | Duplicate pipeline name |
| C020 | Invalid precision type |
| C021 | Input source not in data sources |
| C022 | Pipeline has no stages |
| C023 | Stage missing name |
| C024 | Duplicate stage name |
| C025 | Invalid stage type |
| C026 | Script stage missing body |
| C027 | Function stage missing function |
| C028 | Visitor stage missing visitor |
| C029 | Invalid output mode |
| C030 | Data source missing name |
| C031 | Invalid backend |
| C032 | Invalid column type |

### 18.2 C1xx — Script compilation

| Code | Meaning |
|---|---|
| C100 | Script line compilation error (includes line number) |
| C101 | Unknown function (not in registry) |
| C102 | Type mismatch |
| C103 | Undefined variable |

### 18.3 C2xx — Data component

| Code | Meaning |
|---|---|
| C200 | Data component spec written (info) |
| C201 | gen_data_component failed (warning) |
| C202 | Data component built (info) |
| C203 | gen_data_component not found (warning) |

### 18.4 C3xx — Build

| Code | Meaning |
|---|---|
| C300 | cmake not found |
| C301 | cmake configure started (info) |
| C302 | cmake configure failed |
| C303 | cmake build started (info) |
| C304 | cmake build failed |
| C305 | Compilation successful (info) |

---

## 19. Output Structure

```
gen/<name>/
├── <name>_abi.h                  ← Stable C ABI header
├── <name>_plugin.hpp             ← Plugin C++ header
├── <name>_plugin.cpp             ← Plugin implementation + ABI
├── <name>_lib.hpp                ← Math library header
├── <name>_lib.cpp                ← Math library implementation
├── CMakeLists.txt                ← Complete build system
├── <name>_bindings.py            ← Python ctypes wrapper
├── function_catalog.json         ← Searchable function registry
├── algo_manifest.json            ← Build metadata + hashes
├── data_component.yaml           ← gen_data_component input
└── build/
    ├── lib<name>_plugin.so       ← Loadable cppux plugin
    ├── libgencalc_<name>.so      ← Shared math library
    └── lib<name>_data.so         ← Data component (if compiled)
```

### Manifest contents

```json
{
  "generator": "gen_algo 1.4.0",
  "schema": "genalgo/v1",
  "name": "...",
  "artifact_type": "cppux_abi_plugin",
  "has_ui": false,
  "compiler": "g++",
  "build_flags": ["-std=c++20", "-O3", "-mavx2", "-mfma"],
  "pipelines": { "...": { "precision": "...", "stages": N, "parallel": bool } },
  "data_sources": ["..."],
  "forms": ["..."],
  "libraries_used": ["math", "dsp", "image", "scene", "bigint", "crypto"],
  "functions_used": ["..."],
  "abi_functions": ["algo_create", "algo_run", "..."],
  "spec_hash": "sha256:..."
}
```

---

## 20. Integration

| With | How |
|---|---|
| **gen_application** | Delegates `calculations:` to gen_algo; loads plugin via ABI |
| **gen_data_component** | Called by gen_algo for MapDB/memory/audio_buffer data layers |
| **gen_container** | All I/O through container ABI; shared instances across libraries |
| **Boost.Multiprecision** | Linked for arbitrary decimal + bigint; AVX2 accelerated |
| **cppux host** | Loads `.so` plugins; calls stable C ABI |
| **`.ps` scripts** | `calc.run()`, `img.*`, `dsp.*`, `scene.*` via Python bindings |
| **gen_kernel** | Appliance packaging via `package: appliance` |

---

## 21. Operations & Troubleshooting

### 21.1 Build workflow

```bash
# 1. Validate
python gen_algo.py validate --spec my_algo.yaml --strict

# 2. Generate
python gen_algo.py build --spec my_algo.yaml --out gen/my_algo

# 3. Compile
python gen_algo.py build --spec my_algo.yaml --out gen/my_algo --compile --jobs 16

# 4. Test
python -c "import my_algo_bindings as calc; print(calc.run('my_pipeline'))"
```

### 21.2 Common issues

| Symptom | Cause | Fix |
|---|---|---|
| C026: script stage missing body | Empty `script:` value | Add script content or change stage type |
| C100: compile error line N | Invalid math syntax | Check §5 dual-syntax table; use alphanumeric form |
| C101: unknown function | Typo or unregistered | `python gen_algo.py search "description"` |
| C203: gen_data_component not found | Missing sibling tool | Pass `--gdc /path/to/gen_data_component.py` |
| C300: cmake not found | Missing build tool | Install cmake 3.20+ |
| C304: build failed | Compiler/linker error | Check build/ logs; verify Boost installation |
| Linker: undefined reference | Missing libgencalc module | Ensure library is built and in linker path |
| AVX illegal instruction | CPU lacks AVX2 | Use float64 or float128 instead of arbitrary/bigint |
| Slow compilation | Many stages / large scripts | Reduce parallel_chunks; profile stage times |
| Audio glitching | Non-RT-safe operation in RT pipeline | Remove allocations, locks, I/O from RT stages |
| Image color banding | Missing tone mapping | Apply tonemap_aces or tonemap_reinhard before display |
| Tessellation cracks | Mismatched edge factors | Use adaptive tessellation with consistent error metric |
| Animation popping | Wrong interpolation mode | Use Slerp for rotations, CubicSpline for positions |

### 21.3 Performance tuning

1. **Use appropriate precision.** float32 is 10–100× faster than arbitrary. Only use higher precision when numerically necessary.
2. **Set parallel_chunks wisely.** Rule: `chunks = min(num_cores, num_rows / 1000)`.
3. **Use MapDB for persistent data, memory for intermediates.** Avoid disk I/O in RT pipelines.
4. **Prefer aggregate stages over manual loops.** Built-in mean/variance/etc. are SIMD-optimized.
5. **Cache tessellation results.** Use `tessellation.cache_tessellation()` for repeated camera angles.
6. **Profile with manifest.** `algo_manifest.json` records stage count, parallelism, and libraries used.

### 21.4 Reproducibility

- `algo_manifest.json` includes spec hash, library versions, precision settings, and build flags.
- Same spec + same library versions → identical C++ output.
- Floating-point results are deterministic for given precision mode and thread count.

---

## 22. Appendices

### Appendix A — Complete function registry

Query via CLI:
```bash
python gen_algo.py functions --format json > full_catalog.json
```

Or programmatically:
```python
from gen_algo import FUNCTION_REGISTRY
for name, info in FUNCTION_REGISTRY.items():
    print(f"{name}: {info['description']}")
```

### Appendix B — Precision benchmarks

| Operation | float32 | float64 | float128 | arbitrary (AVX) | bigint (AVX) |
|---|---|---|---|---|---|
| Inner product (1000-dim) | 0.2 μs | 0.8 μs | 4.2 μs | 28 μs | 45 μs |
| Eigenvalues (100×100) | 0.5 ms | 2.1 ms | 18 ms | 210 ms | N/A |
| FFT (1M points) | 3 ms | 12 ms | 95 ms | 340 ms | N/A |
| Gaussian blur (1080p) | 2 ms | 8 ms | 45 ms | 180 ms | N/A |
| Skin 10K verts | 0.3 ms | 1.2 ms | N/A | N/A | N/A |
| SHA-256 (1KB) | N/A | N/A | N/A | N/A | 15 μs |
| ECDSA sign | N/A | N/A | N/A | N/A | 850 μs |

*Benchmarks on AMD Ryzen 9 7950X, DDR5-6000, AVX2+FMA.*

### Appendix C — Adding custom functions

1. Implement in C++ under appropriate `libgencalc_*` module
2. Add entry to `FUNCTION_REGISTRY` in `gen_algo.py` with dual syntax + description
3. Rebuild library
4. Regenerate pipeline

### Appendix D — Glossary

| Term | Definition |
|---|---|
| **Pipeline** | Named sequence of computation stages with typed I/O |
| **Stage** | Atomic computation unit within a pipeline |
| **Script** | Embedded dual-syntax math/science code compiled to C++ |
| **DSP node** | First-class audio processing stage with RT-safe guarantee |
| **ImageSource** | Abstraction mixing container/buffer/procedural image inputs |
| **Scene graph** | Container-backed node hierarchy with transform propagation |
| **Tessellation** | Adaptive mesh subdivision with distance-based LOD |
| **Skinning** | Vertex deformation driven by skeleton pose |
| **Dual syntax** | Symbolic and alphanumeric representations compiling identically |
| **Function registry** | Central catalog of 480+ functions with metadata |
| **ABI** | Stable C interface crossing language/compiler boundaries |
| **RT-safe** | No allocation, no locks, bounded latency |

---

**Part of the GenContainer family · © 2026 Anthony Matarazzo · MIT**

*YAML declares. Scripts compute. C++ executes. One compiler, five domains, one ABI.*
