```markdown
<div align="center">

# gen_algo

**YAML pipelines + dual-syntax math scripts → headless cppux ABI plugins with Boost big integers and AVX.**

![version](https://img.shields.io/badge/gen__algo-1.3.0-blue)
![schema](https://img.shields.io/badge/schema-genalgo%2Fv1-informational)
![python](https://img.shields.io/badge/python-3.9%2B-3776ab)
![cpp](https://img.shields.io/badge/C%2B%2B-20-00599c)
![boost](https://img.shields.io/badge/Boost-Multiprecision%20%2B%20AVX-8e44ad)
![bigint](https://img.shields.io/badge/bigint-128%20%7C%20256%20%7C%20512%20%7C%201024%20%7C%20arbitrary-orange)
![platforms](https://img.shields.io/badge/platforms-linux%20%7C%20windows%20%7C%20macos-lightgrey)
![artifacts](https://img.shields.io/badge/artifacts-cppux%20ABI%20plugin-success)
![mapdb](https://img.shields.io/badge/storage-MapDB%20%7C%20memory%20%7C%20SQLite-2c3e50)
![license](https://img.shields.io/badge/license-MIT-green)

[What it does](#what-it-does) ·
[Quick start](#-quick-start) ·
[Examples](#-examples) ·
[CLI](#-cli) ·
[Format](#-yaml-format) ·
[Dual syntax](#-dual-syntax-math-language) ·
[Production Manual](MANUAL.md)

</div>

---

## What it does

`gen_algo.py` is an **algorithm compiler**. It reads a YAML pipeline definition containing embedded math/science scripts in a dual-syntax domain language, and produces a **headless cppux ABI plugin** — no UI, just computation.

The generated plugin:

- Exposes a **stable C ABI** (`algo_create`, `algo_run`, `algo_result`, `algo_cancel`, …) callable from any cppux host or `.ps` script
- Links against **Boost.Multiprecision** with AVX2/FMA acceleration for arbitrary-precision decimal and big integer arithmetic
- Reads and writes **GenContainer MapDB/memory datasets** directly — input tables, output tables, and transient intermediates
- Executes **multi-stage parallel pipelines** compiled from YAML declarations and embedded math scripts
- Ships a **searchable function catalog** (50+ functions across 12 domains) with natural-language search for scientists and AI agents

```
algo.yaml ──► gen_algo.py ──► C++ plugin + math library + CMake
                                   │
                              cmake --build
                                   │
                                   ▼
                          lib<name>_plugin.so    ← stable C ABI
                          libgencalc_<name>.so   ← multi-precision math
                          data_component.so      ← MapDB/memory I/O
```

### Two languages, two jobs

| Language | Builds | Role |
|---|---|---|
| **`.ps`** | Applications (UI, forms, flows, projections) | Calls the plugin via ABI |
| **cxx / math script** | Algorithms (pipelines, stages, formulas) | Compiled into the plugin |

### The invariant

> **YAML declares *what* to compute. Math scripts declare *how*. The compiler proves type safety, precision correctness, and parallel safety at build time.**

---

## 🚀 Quick start

```bash
git clone https://github.com/amatarazzoconsulting/gen_algo.git
cd gen_algo && pip install pyyaml

# Validate
python gen_algo.py validate --spec examples/lab_multi_dataset.yaml --strict

# Generate C++ only
python gen_algo.py build --spec examples/lab_multi_dataset.yaml --out gen/lab

# Generate AND compile (auto-detects compiler, Boost, cmake)
python gen_algo.py build --spec examples/lab_multi_dataset.yaml --out gen/lab --compile

# Search the function catalog
python gen_algo.py search "modular exponentiation RSA"
python gen_algo.py search "hash chain integrity verification" --format json

# List functions by domain
python gen_algo.py functions --domain bigint
python gen_algo.py functions --domain quantum --format json
```

**Requirements:** Python 3.9+, PyYAML, C++20 compiler, CMake 3.20+, Boost 1.75+ (Multiprecision).
**For `--compile`:** AVX2-capable CPU recommended for `arbitrary` and `bigint` precision modes.

---

## 📚 Examples

### Simple — sensor calibration

Single pipeline, one MapDB dataset, decimal precision, cross-dataset join.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: calibrate, version: 1.0.0 }

data:
  - name: raw_readings
    backend: mapdb
    path: "$STATE/cal/raw.db"
    access: read
    columns:
      - { name: id, type: uuid, primary_key: true }
      - { name: sensor_id, type: text }
      - { name: raw_value, type: decimal, precision: 50 }
      - { name: temperature, type: real }
  - name: calibration
    backend: mapdb
    path: "$STATE/cal/cal.db"
    access: read
    columns:
      - { name: sensor_id, type: text, primary_key: true }
      - { name: offset, type: decimal, precision: 50 }
      - { name: gain, type: decimal, precision: 50 }
      - { name: temp_coeff, type: decimal, precision: 50 }
      - { name: ref_temp, type: real }
  - name: calibrated
    backend: mapdb
    path: "$STATE/cal/out.db"
    access: readwrite
    columns:
      - { name: id, type: uuid, primary_key: true }
      - { name: sensor_id, type: text }
      - { name: value, type: decimal, precision: 50 }
      - { name: timestamp, type: datetime, default: "now()" }

pipelines:
  - name: apply_calibration
    precision: decimal128
    parallel: true
    input: { source: raw_readings }
    stages:
      - name: calibrate
        type: script
        parallel_chunks: 8
        script: |
          # Cross-dataset join: raw_readings ← calibration
          cal = container.lookup("calibration", input.sensor_id)
          correction = 1.0 + cal.temp_coeff * (input.temperature - cal.ref_temp)
          output.value = (input.raw_value - cal.offset) * cal.gain * correction
    output: { table: calibrated, mode: append }

build:
  optimize: O3
```

### Medium — multi-dataset lab analysis with big integers

Five MapDB/memory datasets, three pipelines, mixed precision (`arbitrary` + `bigint` + `float64`), cryptographic integrity chain, FFT spectral analysis, AI anomaly detection, parallel stages.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: lab_multi_dataset, version: 1.1.0,
            description: "Multi-dataset MapDB: sensor fusion, crypto integrity, spectral analysis" }

data:
  - name: raw_sensors
    backend: mapdb
    path: "$STATE/lab/raw.db"
    access: read
    columns:
      - { name: id, type: uuid, primary_key: true }
      - { name: timestamp, type: datetime }
      - { name: sensor_id, type: text }
      - { name: channel, type: enum, values: [temperature, pressure, vibration, acoustic] }
      - { name: raw_value, type: decimal, precision: 50 }
      - { name: sample_rate_hz, type: real }
      - { name: quality_flag, type: enum, values: [good, suspect, bad] }
      - { name: sequence_number, type: bigint256 }
      - { name: hash_chain, type: bigint512 }
    indexes:
      - { name: ix_sensor_time, columns: [sensor_id, timestamp] }
      - { name: ix_seq, columns: [sensor_id, sequence_number] }

  - name: calibration
    backend: mapdb
    path: "$STATE/lab/cal.db"
    access: read
    columns:
      - { name: sensor_id, type: text, primary_key: true }
      - { name: channel, type: text }
      - { name: offset, type: decimal, precision: 50 }
      - { name: gain, type: decimal, precision: 50 }
      - { name: temp_coeff, type: decimal, precision: 50 }
      - { name: ref_temp, type: decimal, precision: 50 }
      - { name: noise_floor, type: decimal, precision: 50 }

  - name: integrity_ledger
    backend: mapdb
    path: "$STATE/lab/integrity.db"
    access: readwrite
    columns:
      - { name: id, type: uuid, primary_key: true }
      - { name: run_id, type: text }
      - { name: sensor_id, type: text }
      - { name: window_start, type: datetime }
      - { name: sample_count, type: bigint256 }
      - { name: data_hash, type: bigint256 }
      - { name: chain_hash, type: bigint512 }
      - { name: merkle_root, type: bigint256 }
      - { name: signature_r, type: bigint256 }
      - { name: signature_s, type: bigint256 }
      - { name: verified, type: bool, default: false }

  - name: analysis_results
    backend: mapdb
    path: "$STATE/lab/results.db"
    access: readwrite
    columns:
      - { name: id, type: uuid, primary_key: true }
      - { name: run_id, type: text }
      - { name: sensor_id, type: text }
      - { name: channel, type: text }
      - { name: calibrated_mean, type: decimal, precision: 50 }
      - { name: snr_db, type: decimal, precision: 50 }
      - { name: dominant_freq_hz, type: decimal, precision: 50 }
      - { name: anomaly_score, type: decimal, precision: 50 }
      - { name: quality_grade, type: enum, values: [A, B, C, F] }
      - { name: total_samples, type: bigint256 }
      - { name: checksum, type: bigint256 }
    indexes:
      - { name: ix_run, columns: [run_id] }
      - { name: ix_sensor_window, columns: [sensor_id, window_start] }

  - name: fft_buffers
    backend: memory
    columns:
      - { name: id, type: uuid, primary_key: true }
      - { name: sensor_id, type: text }
      - { name: bin_index, type: int }
      - { name: frequency_hz, type: decimal, precision: 50 }
      - { name: magnitude, type: decimal, precision: 50 }

forms:
  - name: analysis_params
    table: run_parameters
    fields:
      run_id: { type: text, required: true, label: "Run ID" }
      sensor_ids: { type: text, required: true, label: "Sensor IDs" }
      window_seconds: { type: int, default: 60, label: "Window (s)" }
      fft_size: { type: combo, options: [512, 1024, 2048, 4096], default: 1024 }
      sign_results: { type: bool, default: true, label: "Sign Results" }

pipelines:
  # Pipeline 1: Full analysis (arbitrary precision + bigint integrity)
  - name: sensor_analysis
    precision: arbitrary
    parallel: true
    input:
      source: raw_sensors
      filter: "quality_flag = 'good' AND sensor_id IN (${params.sensor_ids})"
    stages:
      - name: apply_calibration
        type: script
        parallel_chunks: 16
        script: |
          cal = container.lookup("calibration", input.sensor_id)
          tc = 1.0 + cal.temp_coeff * (input.ambient_temp - cal.ref_temp)
          output.calibrated_value = (input.raw_value - cal.offset) * cal.gain * tc
          output.noise_floor = cal.noise_floor

      - name: validate_integrity
        type: script
        parallel_chunks: 16
        script: |
          prev = container.lookup_prev("raw_sensors", input.sensor_id, input.sequence_number)
          expected = prev + bigint(1)
          output.seq_valid = (input.sequence_number == expected)
          prev_hash = container.lookup_prev("integrity_ledger", input.sensor_id, input.hash_chain)
          computed = sha256_bigint(prev_hash || input.raw_value)
          output.chain_valid = (input.hash_chain == computed)

      - name: windowed_stats
        type: visitor
        visitor: WindowedStatsVisitor
        parallel_chunks: 8

      - name: spectral_analysis
        type: script
        parallel_chunks: 8
        script: |
          N = params.fft_size
          spectrum = fft(input.window_samples)
          mags = |spectrum|²
          peak = argmax(mags[1:N/2])
          output.dominant_freq_hz = peak * input.sample_rate_hz / N
          output.spectral_power = sum(mags) / N
          for k in range(N/2):
              container.write("fft_buffers", {
                  sensor_id: input.sensor_id, bin_index: k,
                  frequency_hz: k * input.sample_rate_hz / N,
                  magnitude: sqrt(mags[k]) })

      - name: snr
        type: script
        script: |
          output.snr_db = 10.0 * log(input.spectral_power / pow(input.noise_floor, 2))

      - name: integrity_hash
        type: script
        script: |
          output.data_hash = sha256_bigint(input.calibrated_values)
          prev_chain = container.lookup_latest("integrity_ledger", input.sensor_id).chain_hash
          output.chain_hash = hmac_sha512_bigint(prev_chain, output.data_hash)
          output.merkle_root = merkle_root_bigint(input.calibrated_values)
          output.total_samples = bigint(input.sample_count)

      - name: anomaly
        type: ai_inference
        channel: sensor_anomaly_v3
        input_mapping: { features: [calibrated_mean, snr_db, dominant_freq_hz] }
        output_mapping: { score: anomaly_score }

      - name: grade
        type: script
        script: |
          if !input.seq_valid || !input.chain_valid:
              output.quality_grade = "F"
          elif input.anomaly_score > params.anomaly_threshold:
              output.quality_grade = "F"
          elif input.snr_db >= 40.0:
              output.quality_grade = "A"
          elif input.snr_db >= 20.0:
              output.quality_grade = "B"
          else:
              output.quality_grade = "C"

      - name: sign
        type: script
        script: |
          if params.sign_results:
              msg = input.data_hash || input.chain_hash || input.merkle_root
              sig = ecdsa_sign_bigint(msg, private_key)
              output.signature_r = sig.r
              output.signature_s = sig.s
          output.checksum = input.data_hash

    output: { table: analysis_results, mode: append }

  # Pipeline 2: Ledger verification (bigint precision)
  - name: verify_ledger
    precision: bigint
    parallel: true
    input:
      source: integrity_ledger
      filter: "verified = false"
    stages:
      - name: verify_chain
        type: script
        parallel_chunks: 16
        script: |
          prev = container.lookup_prev("integrity_ledger", input.sensor_id, input.chain_hash)
          expected = hmac_sha512_bigint(prev.chain_hash, input.data_hash)
          output.chain_valid = (input.chain_hash == expected)
      - name: verify_sig
        type: script
        parallel_chunks: 16
        script: |
          msg = input.data_hash || input.chain_hash || input.merkle_root
          output.verified = ecdsa_verify_bigint(msg, input.signature_r, input.signature_s, public_key)
    output: { table: integrity_ledger, mode: upsert }

  # Pipeline 3: Report (float64, fast)
  - name: report
    precision: float64
    input:
      source: analysis_results
      filter: "run_id = ${params.run_id}"
    stages:
      - name: summarize
        type: aggregate
        function: group_by_stats
        params: { group_column: channel, value_columns: [calibrated_mean, snr_db, anomaly_score] }
    output: { table: analysis_results, mode: upsert }

build:
  optimize: O3
  flags: ["-march=native"]
```

---

## ⌨️ CLI

```
gen_algo.py <command> [options]
```

| Command | Purpose |
|---|---|
| `build --spec FILE` | Validate → generate C++ → optionally compile |
| `validate --spec FILE` | Validate only, no code generation |
| `search QUERY...` | Natural-language function catalog search |
| `functions` | List all registered functions |
| `schema` | Print annotated schema example |

### `build` flags

| Flag | Default | Description |
|---|---|---|
| `--spec FILE` | — | **Required.** Input YAML |
| `--out DIR` | `gen/algo` | Output directory |
| `--compile` | off | Run cmake configure + build after generation |
| `--gdc PATH` | `$PATH` | Path to `gen_data_component.py` |
| `--jobs N` | CPU count | Parallel build jobs |
| `--strict` | off | Warnings → errors |
| `--report text\|json` | `text` | Diagnostic format |

### Exit codes

| Code | Meaning |
|---|---|
| 0 | Success |
| 1 | Validation error |
| 4 | Compilation failed |
| 10 | Missing dependency |

---

## 📄 YAML format

```yaml
apiVersion: genalgo/v1
kind: algorithm

metadata: { name: <id>, version: <semver> }

data:                                      # List of GenContainer sources
  - name: <table>
    backend: mapdb | memory | sqlite
    path: <path>                           # $STATE/ supported
    access: read | readwrite
    columns:
      - { name: <col>, type: <type>, ... }  # Includes bigint128/256/512/1024/arbitrary
    indexes: [...]
    seed: [...]

forms: [{ name, table, fields: {...} }]    # Scientist input parameters

pipelines:
  - name: <pipeline>
    precision: float64 | float128 | decimal128 | arbitrary | bigint
    parallel: true | false
    input: { source: <table>, filter: <sql> }
    stages:
      - name: <stage>
        type: script | function | visitor | aggregate | ai_inference | geometry | probability
        script: |                           # Dual-syntax math/science code
          <symbolic or alphanumeric math>
        parallel_chunks: <N>
        library: <lib>                      # For function stages
        function: <name>                    # For function/aggregate stages
        channel: <name>                     # For ai_inference stages
    output: { table: <table>, mode: append | replace | upsert }
    schedule: on_demand | on_commit | <cron>

build:                                     # Optional compiler overrides
  compiler: gcc | clang | msvc
  optimize: O0 | O1 | O2 | O3 | Os
  debug: true | false
  flags: [<extra CXXFLAGS>]
  boost_path: <path>
  gencalc_path: <path>
  static_link: true | false
```

Full schema reference in the [Production Manual](MANUAL.md).

---

## 🔣 Dual-syntax math language

Every operation has **two equivalent forms**. Both compile to identical C++. Use whichever reads naturally.

| Symbolic | Alphanumeric | Domain |
|---|---|---|
| `⟨a\|O\|b⟩` | `inner_product(a, O, b)` | quantum |
| `\|ψ\|²` | `norm_squared(psi)` | math |
| `∫ f dx` | `integrate(f, domain)` | calculus |
| `∂f/∂x` | `partial(f, x)` | calculus |
| `∇²ψ` | `laplacian(psi)` | pde |
| `√x` | `sqrt(x)` | math |
| `x²` | `pow(x, 2)` | math |
| `Σ(i,0,N) expr` | `sum(i, 0, N, expr)` | discrete |
| `a mod n` | `bigint_mod(a, n)` | bigint |
| `aᵉ mod n` | `bigint_powm(a, e, n)` | bigint |
| `SHA256ₙ(data)` | `sha256_bigint(data)` | crypto |
| `Sign(m,k)` | `ecdsa_sign_bigint(m, k)` | crypto |
| `𝓕{f}` | `fft(signal)` | signal |
| `ρ(X,Y)` | `correlation(X, Y)` | stats |

**50+ functions** across 12 domains: `math`, `calculus`, `pde`, `vector_calculus`, `linear_algebra`, `quantum`, `signal`, `geometry`, `probability`, `stats`, `bigint`, `crypto`, `ai`, `parallel`.

Search them in natural language:

```bash
python gen_algo.py search "how do I verify a digital signature over big integers"
# → ecdsa_verify_bigint [relevance: 0.95]
```

---

## 🗂️ Generated output

```
gen/<name>/
├── <name>_abi.h              ← Stable C ABI header
├── <name>_plugin.hpp/.cpp    ← cppux plugin (pipeline orchestration)
├── <name>_lib.hpp/.cpp       ← Multi-precision math library
├── CMakeLists.txt            ← Full build system (flags, deps, install)
├── <name>_bindings.py        ← Python ctypes wrapper
├── function_catalog.json     ← Searchable function registry
├── algo_manifest.json        ← Build metadata + hashes
├── data_component.yaml       ← gen_data_component input
└── build/
    ├── lib<name>_plugin.so   ← Loadable cppux plugin
    └── libgencalc_<name>.so  ← Shared math library
```

### ABI at a glance

```c
algo_handle_t algo_create(const char* config_json);
void          algo_destroy(algo_handle_t h);
int           algo_run(algo_handle_t h, const char* pipeline, const char* params_json);
int           algo_result(algo_handle_t h, const char* pipeline, char* out, size_t max);
int           algo_status(algo_handle_t h, char* out, size_t max);
int           algo_cancel(algo_handle_t h, const char* pipeline);
int           algo_result_bigint(algo_handle_t h, const char* pipeline,
                                 const char* field, char* hex_out, size_t max);
int           algo_set_param_bigint(algo_handle_t h, const char* pipeline,
                                    const char* param, const char* hex_value);
const char*   algo_version(void);
```

Big integers cross the ABI as hex strings. All other results are JSON.

---

## 🛡️ Precision modes

| Mode | C++ Type | Bits | AVX | Use Case |
|---|---|---|---|---|
| `float64` | `double` | 64 | HW FPU | General purpose, reporting |
| `float128` | `boost::float128` | 128 | Partial | High-precision physics |
| `decimal128` | `cpp_dec_float_50` | ~166 | No | Exact decimal, finance |
| `arbitrary` | `cpp_dec_float_100` | ~333 | ✅ AVX2 | Quantum chemistry, metrology |
| `bigint` | `cpp_int` | Unlimited | ✅ AVX2 | Cryptography, number theory |

Each pipeline selects its own precision. Multiple precisions coexist in the same plugin.

---

## 🔗 Integration

| With | How |
|---|---|
| **gen_application.py** | Delegates `calculations:` sections to gen_algo; loads plugin via ABI |
| **gen_data_component.py** | Called by gen_algo to build MapDB/memory data layer |
| **gen_container** | Plugin reads/writes tables via container ABI; shared instance |
| **Boost.Multiprecision** | Linked statically or dynamically; all precision backends compiled in |
| **libgencalc** | Math/numerics/crypto library; shared across plugins via C ABI |
| **cppux host** | Loads `lib<name>_plugin.so`; calls `algo_run()` / `algo_result()` |
| **`.ps` scripts** | `calc.run("pipeline", params)` via Python bindings |

## 🤝 Contributing

New functions go in `FUNCTION_REGISTRY` with dual syntax + description. New stage types extend `STAGE_TYPES` + `ScriptCompiler`. New precision backends extend `PRECISION_CPP` + `PRECISION_INCLUDES`. Validate before submitting:

```bash
python gen_algo.py validate --spec examples/*.yaml --strict
python gen_algo.py build --spec examples/lab_multi_dataset.yaml --out gen/test --compile
```

## 📜 License

MIT — see [LICENSE](LICENSE).

## 🔭 Related

| Project | Description |
|---|---|
| [gen_application](https://github.com/amatarazzoconsulting/gen_application) | Application factory (UI + grants + .ps programs) |
| [gen_data_component](https://github.com/amatarazzoconsulting/gen_data_component) | GenContainer C++ data layer generator |
| [genetic_cipher](https://github.com/amatarazzoconsulting/genetic_cipher) | CNSA 2.0 sealed cipher components |
| [gen_kernel](https://github.com/amatarazzoconsulting/gen_kernel) | YAML-driven OS build factory |

---

<div align="center">

**Part of the GenContainer family · © 2026 Anthony Matarazzo**

*YAML declares. Math scripts compute. C++ executes. One pipeline, every precision.*

</div>
```
