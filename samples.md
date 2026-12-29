# gen_algo — 16 Worked Examples (Easy → Complex)

Each example includes the complete YAML, an explanation of the **generated C++ ABI component**, and how the **gen_container data source** is wired. Difficulty progresses from a single scalar formula to a multi-precision, multi-pipeline laboratory system.

---

## Difficulty Legend

| Level | Meaning |
|---|---|
| 🟢 Easy | Single pipeline, one stage, one table |
| 🟡 Medium | Multi-stage, joins, or math-domain functions |
| 🔴 Hard | Real-time, bigint/crypto, or visitor patterns |
| ⚫ Expert | Scene graph, animation, multi-pipeline mixed precision |

---

## 1. 🟢 Scalar Formula — `circle_math`

The simplest possible pipeline: read a radius, compute area and circumference.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: circle_math, version: 1.0.0 }

data:
  - name: circles
    backend: mapdb
    path: "$STATE/circles.db"
    access: readwrite
    columns:
      - { name: id, type: uuid, primary_key: true }
      - { name: radius, type: real }
      - { name: area, type: real }
      - { name: circumference, type: real }

pipelines:
  - name: compute
    precision: float64
    input: { source: circles }
    stages:
      - name: geometry
        type: script
        script: |
          r = input.radius
          output.area = pi * pow(r, 2)
          output.circumference = 2.0 * pi * r
    output: { table: circles, mode: upsert }

build: { optimize: O2 }
```

**Generated ABI.** The compiler emits `libcircle_math_plugin.so` exposing the standard C ABI. A host calls:

```c
algo_handle_t h = algo_create("{}");
algo_run(h, "compute", "{}");                    // no parameters needed
char buf[4096];
algo_result(h, "compute", buf, sizeof(buf));      // JSON: {"rows_processed": N}
algo_destroy(h);
```

Since there are no parameters, `algo_run` processes every row. Results are written back to the same table (`mode: upsert`), so a subsequent `algo_result` reads the populated `area`/`circumference` columns.

**GenContainer flow.** One table, `circles`, is both input and output. The pipeline reads every row via `gen_container::query_rows_compute("circles")`, computes per-row, then writes back with `gen_container::write_rows("circles", rows, "upsert")`. The MapDB backend gives O(1) hash lookup by `id` and persists results to `$STATE/circles.db`. Because input and output are the same table, this is an **in-place enrichment** pattern.

---

## 2. 🟢 Running Statistics — `sensor_stats`

Aggregate a column into mean, variance, and standard deviation.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: sensor_stats, version: 1.0.0 }

data:
  - name: readings
    backend: mapdb
    path: "$STATE/readings.db"
    access: read
    columns:
      - { name: id, type: uuid, primary_key: true }
      - { name: value, type: decimal, precision: 50 }
  - name: summary
    backend: mapdb
    path: "$STATE/summary.db"
    access: readwrite
    columns:
      - { name: metric, type: text, primary_key: true }
      - { name: value, type: decimal, precision: 50 }

pipelines:
  - name: summarize
    precision: float64
    input: { source: readings }
    stages:
      - name: stats
        type: aggregate
        function: multi_column_stats
        params:
          columns: [value]
          stats: [mean, variance, stddev, min, max]
    output: { table: summary, mode: replace }

build: { optimize: O2 }
```

**Generated ABI.** This uses an `aggregate` stage, so the result is a set of scalars rather than rows:

```c
algo_handle_t h = algo_create("{}");
algo_run(h, "summarize", "{}");
char buf[2048];
algo_result(h, "summarize", buf, sizeof(buf));
// buf = {"scalars":{"mean":12.4,"variance":3.1,"stddev":1.76,"min":8.0,"max":17.2}}
algo_destroy(h);
```

The `algo_result` call returns the `scalars` map produced by the aggregate stage.

**GenContainer flow.** Two tables with a **read → write** relationship. `readings` is `access: read` (the pipeline cannot corrupt source data); `summary` is `access: readwrite`. The aggregate stage reduces N rows into 5 scalar rows and writes them to `summary` with `mode: replace`, clearing previous results first. This is the canonical **fan-in** pattern: many rows in, few summary rows out.

---

## 3. 🟡 Parameterized Polynomial — `polynomial_eval`

Introduce parameter overrides via the ABI, letting a host evaluate the polynomial at arbitrary `x` without recompiling.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: polynomial_eval, version: 1.0.0 }

data:
  - name: coefficients
    backend: mapdb
    path: "$STATE/coeff.db"
    access: read
    columns:
      - { name: degree, type: int, primary_key: true }
      - { name: coef, type: decimal, precision: 50 }
    seed:
      - { degree: 0, coef: 2.0 }
      - { degree: 1, coef: -3.0 }
      - { degree: 2, coef: 1.0 }
  - name: results
    backend: memory
    columns:
      - { name: x, type: real }
      - { name: y, type: real }

pipelines:
  - name: evaluate
    precision: decimal128
    input: { source: coefficients }
    stages:
      - name: horner
        type: script
        script: |
          # Evaluate polynomial at params.x using Horner's method
          x = params.x
          acc = 0.0
          # Coefficients arrive highest-degree first after sort
          for c in input.coef:
              acc = acc * x + c
          output.x = x
          output.y = acc
    output: { table: results, mode: append }

build: { optimize: O2 }
```

**Generated ABI.** The key feature is the **parameter JSON** passed to `algo_run`:

```c
algo_handle_t h = algo_create("{}");
algo_run(h, "evaluate", R"({"x": 2.5})");        // evaluate at x=2.5
char buf[1024];
algo_result(h, "evaluate", buf, sizeof(buf));
// buf = {"scalars":{"x":2.5,"y":4.5}}           // 2.5² - 3(2.5) + 2 = 4.5
algo_destroy(h);
```

A host can sweep `x` by calling `algo_run` repeatedly with different parameter JSON, accumulating points in the `results` table.

**GenContainer flow.** `coefficients` is seeded with polynomial terms and read-only. `results` uses the **memory backend** — transient, fast, no disk I/O, ideal for accumulating evaluation points during a session. Parameters flow in through the ABI (`params.x`), not through a table, demonstrating the **parameter vs. data** distinction.

---

## 4. 🟡 Sensor Calibration — Two-Table Join

The first cross-dataset example: raw readings joined against a calibration table.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: calibrate, version: 1.0.0 }

data:
  - name: raw_readings
    backend: mapdb
    path: "$STATE/raw.db"
    access: read
    columns:
      - { name: id, type: uuid, primary_key: true }
      - { name: sensor_id, type: text }
      - { name: raw_value, type: decimal, precision: 50 }
      - { name: temperature, type: real }
  - name: calibration
    backend: mapdb
    path: "$STATE/cal.db"
    access: read
    columns:
      - { name: sensor_id, type: text, primary_key: true }
      - { name: offset, type: decimal, precision: 50 }
      - { name: gain, type: decimal, precision: 50 }
      - { name: temp_coeff, type: decimal, precision: 50 }
      - { name: ref_temp, type: real }
  - name: calibrated
    backend: mapdb
    path: "$STATE/calibrated.db"
    access: readwrite
    columns:
      - { name: id, type: uuid, primary_key: true }
      - { name: sensor_id, type: text }
      - { name: value, type: decimal, precision: 50 }

pipelines:
  - name: apply_calibration
    precision: decimal128
    parallel: true
    input: { source: raw_readings }
    stages:
      - name: join_and_correct
        type: script
        parallel_chunks: 8
        script: |
          # Cross-dataset join: raw_readings ← calibration
          cal = container.lookup("calibration", input.sensor_id)
          correction = 1.0 + cal.temp_coeff * (input.temperature - cal.ref_temp)
          output.sensor_id = input.sensor_id
          output.value = (input.raw_value - cal.offset) * cal.gain * correction
    output: { table: calibrated, mode: append }

build: { optimize: O3 }
```

**Generated ABI.** Parallel chunks mean the host can process large reading batches across cores:

```c
algo_handle_t h = algo_create("{}");
algo_run(h, "apply_calibration", "{}");   // processes all raw_readings
algo_destroy(h);
```

The `parallel: true` + `parallel_chunks: 8` directives make the compiler emit a `std::thread`-based stage. No extra ABI surface is needed — parallelism is internal.

**GenContainer flow.** This is the canonical **join** pattern. The main input is `raw_readings`, but the stage calls `container.lookup("calibration", input.sensor_id)` to fetch the matching calibration row per reading. The compiler validates that `calibration` is declared in `data:` and that `sensor_id`, `offset`, `gain`, etc. exist. Output goes to a third table, `calibrated`. Three tables: two read inputs, one write output.

---

## 5. 🟡 Linear System Solver — `linear_solve`

Use the linalg domain to solve `Ax = b` stored as container data.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: linear_solve, version: 1.0.0 }

data:
  - name: matrix_a
    backend: mapdb
    path: "$STATE/matrix.db"
    access: read
    columns:
      - { name: row, type: int }
      - { name: col, type: int }
      - { name: value, type: real }
  - name: vector_b
    backend: mapdb
    path: "$STATE/matrix.db"
    access: read
    columns:
      - { name: row, type: int }
      - { name: value, type: real }
  - name: solution_x
    backend: memory
    columns:
      - { name: row, type: int }
      - { name: value, type: real }

pipelines:
  - name: solve_system
    precision: float64
    input: { source: matrix_a }
    stages:
      - name: build_and_solve
        type: script
        script: |
          # Assemble sparse (row,col,value) triples into dense matrix
          A = assemble_matrix(input.row, input.col, input.value)
          b = container.load_column("vector_b", "value")
          x = solve(A, b)
          for i in range(len(x)):
              container.write("solution_x", { row: i, value: x[i] })
    output: { table: solution_x, mode: replace }

build: { optimize: O3 }
```

**Generated ABI.**

```c
algo_handle_t h = algo_create("{}");
algo_run(h, "solve_system", "{}");
char buf[4096];
algo_result(h, "solve_system", buf, sizeof(buf));   // JSON array of {row, value}
algo_destroy(h);
```

**GenContainer flow.** Matrix data is stored as **coordinate-list triples** (`row, col, value`) in `matrix_a`, which is the natural way to persist sparse/dense matrices in a row-oriented store. The stage reassembles them into an in-memory matrix, solves via LU decomposition (`solve`), and writes the solution vector to the memory-backed `solution_x`. This demonstrates **schema-shaping**: the container stores flat rows; the math reconstructs structure.

---

## 6. 🟡 FFT Spectrum Analyzer — `fft_analyzer`

Signal processing: FFT a time-domain signal, find dominant frequencies.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: fft_analyzer, version: 1.0.0 }

data:
  - name: time_signal
    backend: mapdb
    path: "$STATE/signal.db"
    access: read
    columns:
      - { name: sample_index, type: int, primary_key: true }
      - { name: amplitude, type: real }
      - { name: sample_rate, type: real }
  - name: spectrum
    backend: memory
    columns:
      - { name: bin, type: int, primary_key: true }
      - { name: frequency_hz, type: real }
      - { name: magnitude, type: real }

pipelines:
  - name: analyze
    precision: float64
    input: { source: time_signal }
    stages:
      - name: fft_stage
        type: script
        script: |
          signal = container.load_column("time_signal", "amplitude")
          sr = container.read_single("time_signal", "sample_rate")
          spectrum = fft(signal)
          n = len(spectrum) / 2
          for k in range(n):
              mag = abs(spectrum[k])
              container.write("spectrum", {
                  bin: k,
                  frequency_hz: k * sr / len(signal),
                  magnitude: mag })
      - name: find_peaks
        type: aggregate
        function: top_k
        params: { k: 5, value_column: magnitude }
    output: { table: spectrum, mode: replace }

build: { optimize: O3, flags: ["-ffast-math"] }
```

**Generated ABI.**

```c
algo_handle_t h = algo_create("{}");
algo_run(h, "analyze", "{}");
char buf[8192];
algo_result(h, "analyze", buf, sizeof(buf));   // top-5 peaks as JSON
algo_destroy(h);
```

**GenContainer flow.** The time-domain signal is a column of samples in `time_signal`. The FFT stage reads the whole column via `container.load_column`, transforms it, and writes the frequency-domain result to the memory-backed `spectrum` table. The `aggregate: top_k` stage then reduces the spectrum to the 5 strongest peaks. This is a **transform → reduce** pattern: raw samples → frequency bins → peak summary.

---

## 7. 🟡 Quantum Expectation Values — `quantum_ho`

Compute the ground-state energy of a quantum harmonic oscillator using inner products.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: quantum_ho, version: 1.0.0 }

data:
  - name: hamiltonian
    backend: mapdb
    path: "$STATE/hamiltonian.db"
    access: read
    columns:
      - { name: row, type: int }
      - { name: col, type: int }
      - { name: real_part, type: decimal, precision: 50 }
      - { name: imag_part, type: decimal, precision: 50 }
  - name: eigenstates
    backend: memory
    columns:
      - { name: state_index, type: int, primary_key: true }
      - { name: energy, type: decimal, precision: 50 }

pipelines:
  - name: diagonalize
    precision: arbitrary
    input: { source: hamiltonian }
    stages:
      - name: eigensolve
        type: script
        script: |
          H = assemble_complex_matrix(input.row, input.col, input.real_part, input.imag_part)
          result = eigensystem(H)
          for n in range(len(result.values)):
              container.write("eigenstates", { state_index: n, energy: result.values[n] })
      - name: verify_ground
        type: script
        script: |
          psi0 = container.load_state("eigenstates", 0)
          E0 = expectation_value(psi0, H)
          # For harmonic oscillator, E0 should equal ℏω/2
          output.ground_energy = E0
          output.theoretical = hbar * params.omega / 2.0
    output: { table: eigenstates, mode: replace }

build: { optimize: O3 }
```

**Generated ABI.** Uses arbitrary precision for numerical stability in eigendecomposition:

```c
algo_handle_t h = algo_create("{}");
algo_run(h, "diagonalize", R"({"omega": 1.5})");
char buf[2048];
algo_result(h, "diagonalize", buf, sizeof(buf));
// buf = {"scalars":{"ground_energy":"0.5","theoretical":"0.5"}}
algo_destroy(h);
```

Note the big-decimal result may be returned via `algo_result_bigint` if the precision mode demands exact representation.

**GenContainer flow.** The Hamiltonian is stored as sparse complex entries (`real_part`, `imag_part`) in a MapDB table. The pipeline assembles a dense complex matrix, diagonalizes it, and writes eigenvalues to the memory-backed `eigenstates` table. The second stage verifies the ground state energy against the analytical `ℏω/2` using the `expectation_value` function. Parameters like `omega` flow through the ABI.

---

## 8. 🟡 Monte Carlo Integration — `monte_carlo_pi`

Estimate π and an integral via random sampling with error bars.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: monte_carlo_pi, version: 1.0.0 }

data:
  - name: mc_results
    backend: memory
    columns:
      - { name: metric, type: text, primary_key: true }
      - { name: value, type: real }
      - { name: std_error, type: real }

pipelines:
  - name: estimate
    precision: float64
    parallel: true
    stages:
      - name: sample_stage
        type: script
        parallel_chunks: 16
        script: |
          n = params.num_samples
          inside = 0
          for i in range(n):
              x = random_uniform()
              y = random_uniform()
              if x*x + y*y <= 1.0:
                  inside = inside + 1
          output.hits = inside
          output.total = n
      - name: compute_pi
        type: aggregate
        function: ratio_estimate
        params: { numerator: hits, denominator: total, scale: 4.0 }
      - name: error_bars
        type: script
        script: |
          p = input.pi_estimate / 4.0
          n = input.total
          stderr = sqrt(p * (1.0 - p) / n) * 4.0
          container.write("mc_results", { metric: "pi", value: input.pi_estimate, std_error: stderr })
    output: { table: mc_results, mode: replace }

build: { optimize: O3 }
```

**Generated ABI.**

```c
algo_handle_t h = algo_create("{}");
algo_run(h, "estimate", R"({"num_samples": 1000000})");
char buf[1024];
algo_result(h, "estimate", buf, sizeof(buf));
// buf = {"scalars":{"pi":3.14159,"std_error":0.00166}}
algo_destroy(h);
```

Increasing `num_samples` tightens the error bar. The `parallel_chunks: 16` splits the sampling across threads for speed.

**GenContainer flow.** This pipeline has **no input table** — it generates data purely from parameters and random sampling. The output goes to a memory-backed results table. This demonstrates that pipelines can be **parameter-driven generators**, not just table transformers. The container is used here purely as a result store.

---

## 9. 🔴 Big Integer Hash Chain — `hash_chain`

Cryptographic integrity chain using SHA-256 over bigint values.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: hash_chain, version: 1.0.0 }

data:
  - name: data_blocks
    backend: mapdb
    path: "$STATE/blocks.db"
    access: read
    columns:
      - { name: block_id, type: int, primary_key: true }
      - { name: payload, type: blob }
  - name: ledger
    backend: mapdb
    path: "$STATE/ledger.db"
    access: readwrite
    columns:
      - { name: block_id, type: int, primary_key: true }
      - { name: data_hash, type: bigint256 }
      - { name: chain_hash, type: bigint512 }
      - { name: verified, type: bool, default: false }

pipelines:
  - name: build_chain
    precision: bigint
    parallel: false          # Hash chains are inherently sequential
    input: { source: data_blocks }
    stages:
      - name: hash_stage
        type: script
        script: |
          # SHA-256 of payload, returned as 256-bit bigint
          data_hash = sha256_bigint(input.payload)
          # Chain to previous block's hash
          prev = container.lookup_prev("ledger", input.block_id)
          if prev == null:
              chain_hash = hmac_sha512_bigint(bigint(0), data_hash)
          else:
              chain_hash = hmac_sha512_bigint(prev.chain_hash, data_hash)
          output.block_id = input.block_id
          output.data_hash = data_hash
          output.chain_hash = chain_hash
          output.verified = true
    output: { table: ledger, mode: append }

build: { optimize: O2 }
```

**Generated ABI.** Big integer results cross the ABI as hex strings:

```c
algo_handle_t h = algo_create("{}");
algo_run(h, "build_chain", "{}");
char hex[256];
algo_result_bigint(h, "build_chain", "chain_hash", hex, sizeof(hex));
// hex = "a3f5c8...e92b" (512-bit hash as hex string)
algo_destroy(h);
```

Because `precision: bigint`, the plugin uses `algo_result_bigint` instead of the JSON `algo_result` for large integer fields. This avoids precision loss.

**GenContainer flow.** `data_blocks` is the input (read-only payload). `ledger` is the output, storing `bigint256` and `bigint512` columns — these map to Boost.Multiprecision fixed-width integers in MapDB, serialized as hex. The `container.lookup_prev` call reads the previous ledger entry to chain hashes, creating a tamper-evident sequence. `parallel: false` is critical here: hash chains must be computed in order.

---

## 10. 🔴 Synthesizer Voice — `synth_voice`

Real-time DSP: oscillator → filter → envelope, float32, lock-free.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: synth_voice, version: 1.0.0 }

data:
  - name: voice_state
    backend: memory
    columns:
      - { name: voice_id, type: int, primary_key: true }
      - { name: active, type: bool }
      - { name: note, type: int }
      - { name: velocity, type: real }
      - { name: osc_phase, type: real }
      - { name: env_stage, type: int }
      - { name: env_level, type: real }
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

pipelines:
  - name: voice
    precision: float32
    realtime: true
    sample_rate: 48000
    block_size: 256
    input: { source: voice_state, filter: "active = true" }
    stages:
      - name: oscillator
        type: dsp_node
        node: oscillator
        audio_rate: true
        script: |
          freq = midi_to_freq(input.note + params.octave * 12)
          out = polyblep_saw(input.osc_phase, freq, sample_rate, block_size)
          new_phase = frac(input.osc_phase + freq / sample_rate * block_size)
          container.update("voice_state", input.voice_id, { osc_phase: new_phase })
          output.osc = out * (input.velocity / 127.0)
      - name: filter
        type: dsp_node
        node: svf_filter
        audio_rate: true
        script: |
          lp, bp, hp = svf_process(input.osc, params.cutoff, params.resonance, sample_rate, block_size)
          output.filtered = lp
      - name: envelope
        type: dsp_node
        node: adsr_envelope
        audio_rate: true
        script: |
          env = adsr_process(input.env_stage, input.env_level, input.gate,
                             params.attack, params.decay, params.sustain, params.release,
                             sample_rate, block_size)
          output.final = input.filtered * env.output
    output: { table: audio_out, mode: append }

build: { optimize: O3, flags: ["-march=native", "-ffast-math"] }
```

**Generated ABI.** Real-time pipelines are driven by an audio callback, not polled:

```c
algo_handle_t h = algo_create(R"({"realtime": true})");
// Called by audio engine every 256 samples:
algo_run(h, "voice", R"({"octave":0,"cutoff":2000,"resonance":0.4,
                          "attack":0.01,"decay":0.3,"sustain":0.7,"release":0.5})");
algo_destroy(h);
```

With `realtime: true`, the compiler guarantees no heap allocation, no locks, and bounded execution per block. Parameters like `cutoff` can be updated per-block for sample-accurate automation.

**GenContainer flow.** Two very different backends. `voice_state` is a **memory** table holding per-voice mutable state (phase, envelope) that the DSP stages read and update each block. `audio_out` is an **audio_buffer** backend — a lock-free ring buffer where the pipeline appends stereo samples. The host audio engine consumes the ring buffer with zero-copy reads. This is the **state + stream** pattern unique to real-time audio.

---

## 11. 🔴 Image Post-Processing — `image_postfx`

Bloom → color grade → tonemap on RGBA float32 images stored in MapDB.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: image_postfx, version: 1.0.0 }

data:
  - name: rendered_frame
    backend: memory
    columns:
      - { name: id, type: text, primary_key: true }
      - { name: width, type: int }
      - { name: height, type: int }
      - { name: data, type: blob }
  - name: display_frame
    backend: memory
    columns:
      - { name: id, type: text, primary_key: true }
      - { name: width, type: int }
      - { name: height, type: int }
      - { name: data, type: blob }

pipelines:
  - name: post_process
    precision: float32
    parallel: true
    input: { source: rendered_frame, filter: "id = 'current'" }
    stages:
      - name: bloom_pass
        type: script
        parallel_chunks: 4
        script: |
          img = container.load_image("rendered_frame", "current")
          output.bloomed = img.bloom(img, threshold=0.8, intensity=0.4, radius=12)
      - name: color_grade
        type: script
        script: |
          graded = img.curves(input.bloomed,
              [(0,0),(0.25,0.22),(0.5,0.52),(0.75,0.80),(1,1)])
          graded = img.vignette(graded, strength=0.3, midpoint=0.7)
          output.graded = graded
      - name: tonemap
        type: script
        script: |
          output.final = img.tonemap_aces(input.graded)
    output: { table: display_frame, mode: upsert }

build: { optimize: O3, flags: ["-march=native"] }
```

**Generated ABI.** Image data crosses the ABI as raw RGBA buffers:

```c
algo_handle_t h = algo_create("{}");
// Load current frame into rendered_frame via img_load_container, then:
algo_run(h, "post_process", "{}");
// Read result:
img_handle_t out = img_load_container("display_frame", "current");
void* pixels = img_raw_data(out);   // float* RGBA
img_destroy(out);
algo_destroy(h);
```

The `libgencalc_image` ABI (`img_load_container`, `img_raw_data`) is used alongside the pipeline ABI for direct pixel access.

**GenContainer flow.** Images are stored as **flat RGBA float32 blobs** in memory tables with `width`/`height` metadata. The pipeline reads `rendered_frame`, applies three chained effects (bloom, curves+vignette, ACES tonemap), and writes to `display_frame`. Both tables use the **memory backend** because frames are transient — no persistence needed between frames. The `container.load_image` / `img.*` functions bridge the container and image libraries.

---

## 12. 🔴 Windowed Time-Series Visitor — `visitor_timeseries`

Use a `visitor` stage to compute rolling statistics over a time series.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: visitor_timeseries, version: 1.0.0 }

data:
  - name: telemetry
    backend: mapdb
    path: "$STATE/telemetry.db"
    access: read
    columns:
      - { name: timestamp, type: datetime, primary_key: true }
      - { name: metric, type: text }
      - { name: value, type: real }
  - name: rolling_stats
    backend: mapdb
    path: "$STATE/rolling.db"
    access: readwrite
    columns:
      - { name: window_start, type: datetime, primary_key: true }
      - { name: metric, type: text }
      - { name: mean, type: real }
      - { name: stddev, type: real }
      - { name: trend, type: real }

pipelines:
  - name: rolling_analysis
    precision: float64
    parallel: true
    input: { source: telemetry, filter: "metric = ${params.metric}" }
    stages:
      - name: window_visitor
        type: visitor
        visitor: RollingWindowVisitor
        parallel_chunks: 4
        params:
          window_seconds: "${params.window_seconds}"
          step_seconds: "${params.step_seconds}"
      - name: trend_detect
        type: script
        script: |
          # Linear regression slope as trend indicator
          slope = linear_fit(input.window_times, input.window_values).slope
          output.trend = slope
    output: { table: rolling_stats, mode: append }

build: { optimize: O3 }
```

**Generated ABI.**

```c
algo_handle_t h = algo_create("{}");
algo_run(h, "rolling_analysis", R"({"metric":"cpu_temp","window_seconds":60,"step_seconds":10})");
algo_destroy(h);
```

The `visitor` stage type invokes a named C++ visitor class (`RollingWindowVisitor`) compiled into the plugin. Visitors implement map-reduce semantics: each thread processes a chunk of windows, then partial results merge.

**GenContainer flow.** `telemetry` is a time-ordered MapDB table filtered by metric via the pipeline `input.filter` (which uses `${params.metric}` interpolation). The visitor slides a window across the data, computing mean/stddev per window. Results append to `rolling_stats`. This is the **sliding-window aggregation** pattern, common in monitoring and IoT.

---

## 13. 🔴 ECDSA Integrity Ledger — `ecdsa_ledger`

Sign and verify data hashes using ECDSA over bigint fields.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: ecdsa_ledger, version: 1.0.0 }

data:
  - name: documents
    backend: mapdb
    path: "$STATE/docs.db"
    access: read
    columns:
      - { name: doc_id, type: uuid, primary_key: true }
      - { name: content, type: blob }
  - name: signatures
    backend: mapdb
    path: "$STATE/sigs.db"
    access: readwrite
    columns:
      - { name: doc_id, type: uuid, primary_key: true }
      - { name: hash, type: bigint256 }
      - { name: sig_r, type: bigint256 }
      - { name: sig_s, type: bigint256 }
      - { name: public_key_x, type: bigint256 }
      - { name: public_key_y, type: bigint256 }
      - { name: verified, type: bool, default: false }

pipelines:
  - name: sign_documents
    precision: bigint
    parallel: true
    input: { source: documents }
    stages:
      - name: hash_and_sign
        type: script
        parallel_chunks: 8
        script: |
          h = sha256_bigint(input.content)
          keypair = container.read_keypair("signing_key")
          sig = ecdsa_sign_bigint(h, keypair.private_key)
          output.doc_id = input.doc_id
          output.hash = h
          output.sig_r = sig.r
          output.sig_s = sig.s
          output.public_key_x = keypair.pub_x
          output.public_key_y = keypair.pub_y
          output.verified = true
    output: { table: signatures, mode: upsert }

  - name: verify_signatures
    precision: bigint
    parallel: true
    input: { source: signatures, filter: "verified = false" }
    stages:
      - name: verify
        type: script
        parallel_chunks: 8
        script: |
          # Re-hash original document
          doc = container.lookup("documents", input.doc_id)
          h = sha256_bigint(doc.content)
          pub = { input.public_key_x, input.public_key_y }
          valid = ecdsa_verify_bigint(h, input.sig_r, input.sig_s, pub)
          output.verified = valid
    output: { table: signatures, mode: upsert }

build: { optimize: O2 }
```

**Generated ABI.** Two pipelines in one plugin:

```c
algo_handle_t h = algo_create("{}");
algo_run(h, "sign_documents", "{}");              // sign all docs
algo_run(h, "verify_signatures", "{}");           // verify any unverified
algo_destroy(h);
```

The host can run signing and verification as separate operations on the same plugin instance.

**GenContainer flow.** Two pipelines share the same tables. `sign_documents` reads `documents`, signs each, and writes to `signatures`. `verify_signatures` reads `signatures` (filtered to unverified rows), re-hashes the original document, and updates the `verified` flag. All bigint fields (`bigint256`) serialize as hex in MapDB. This is a **two-phase commit** pattern: sign, then independently verify.

---

## 14. ⚫ Skeletal Animation Evaluator — `anim_blend`

Evaluate and blend two animation clips on a skeleton.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: anim_blend, version: 1.0.0 }

data:
  - name: clips
    backend: mapdb
    path: "$STATE/clips.db"
    access: read
    columns:
      - { name: clip_id, type: text, primary_key: true }
      - { name: track_data, type: blob }
      - { name: duration, type: real }
  - name: skeleton
    backend: memory
    columns:
      - { name: bone_name, type: text, primary_key: true }
      - { name: parent, type: text }
      - { name: bind_pose, type: blob }
  - name: current_pose
    backend: memory
    columns:
      - { name: bone_name, type: text, primary_key: true }
      - { name: position, type: blob }
      - { name: rotation, type: blob }

pipelines:
  - name: blend_clips
    precision: float32
    realtime: true
    input: { source: clips }
    stages:
      - name: evaluate
        type: script
        script: |
          clip_a = container.load_clip("clips", params.clip_a)
          clip_b = container.load_clip("clips", params.clip_b)
          pose_a = animation.evaluate(clip_a, params.time)
          pose_b = animation.evaluate(clip_b, params.time)
          blended = animation.blend_override(pose_a, pose_b, params.weight)
          output.pose = blended
      - name: apply_to_skeleton
        type: script
        script: |
          skeleton.apply_pose(input.pose, "skeleton", "current_pose")
    output: { table: current_pose, mode: replace }

build: { optimize: O3, flags: ["-march=native"] }
```

**Generated ABI.** Driven per-frame by the render loop:

```c
scene_handle_t sh = scene_create();
scene_load_clip(sh, "clips", "walk");
scene_load_clip(sh, "clips", "run");
scene_blend_clips(sh, "walk", "run", 0.5f);    // 50/50 blend
scene_advance(sh, dt);                           // advance time
float skin_matrices[256 * 16];
scene_compute_skin_matrices(sh, skin_matrices, 256);   // upload to GPU
scene_destroy(sh);
```

This uses the **scene ABI** (`scene_*`) rather than the generic `algo_*` ABI, because animation is a scene-graph domain. The same plugin can expose both.

**GenContainer flow.** `clips` stores keyframe track data as blobs in MapDB (persistent animation assets). `skeleton` and `current_pose` are **memory** tables updated every frame. The pipeline evaluates two clips, blends them by weight, and writes the resulting bone transforms to `current_pose`. The host reads `current_pose` to compute skinning matrices. This is the **asset (persistent) + state (transient)** split.

---

## 15. ⚫ Adaptive Tessellation — `adaptive_tess`

Camera-distance-based tessellation with PN-Triangles and LOD.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: adaptive_tess, version: 1.0.0 }

data:
  - name: base_mesh
    backend: mapdb
    path: "$STATE/mesh.db"
    access: read
    columns:
      - { name: mesh_id, type: text, primary_key: true }
      - { name: vertex_data, type: blob }
      - { name: index_data, type: blob }
      - { name: bounds_min, type: blob }
      - { name: bounds_max, type: blob }
  - name: tessellated_mesh
    backend: memory
    columns:
      - { name: mesh_id, type: text, primary_key: true }
      - { name: subdiv_level, type: int }
      - { name: vertex_data, type: blob }
      - { name: index_data, type: blob }
      - { name: camera_distance, type: real }

pipelines:
  - name: tessellate
    precision: float32
    parallel: true
    realtime: true
    input: { source: base_mesh, filter: "mesh_id = ${params.mesh_id}" }
    stages:
      - name: adaptive_subdiv
        type: script
        parallel_chunks: 4
        script: |
          verts = container.load_vertices("base_mesh", params.mesh_id)
          indices = container.load_indices("base_mesh", params.mesh_id)
          bounds = container.load_bounds("base_mesh", params.mesh_id)
          cam_pos = { params.cam_x, params.cam_y, params.cam_z }
          result = tessellation.subdivide_adaptive(
              verts, indices, Patches_3, PN_Triangles,
              cam_pos, params.fov, params.viewport_height, target_error=1.0)
          output.vertices = result.vertices
          output.indices = result.indices
          output.subdiv_level = result.subdivision_level
          output.camera_distance = distance(cam_pos, bounds.center())
      - name: cache_result
        type: script
        script: |
          tessellation.cache_tessellation("tessellated_mesh", params.mesh_id,
                                          output.subdiv_level, output)
    output: { table: tessellated_mesh, mode: upsert }

build: { optimize: O3, flags: ["-march=native", "-ffast-math"] }
```

**Generated ABI.**

```c
scene_handle_t sh = scene_create();
scene_load_mesh(sh, "base_mesh", "character_01");
scene_subdivide_adaptive(sh, mesh_id, PN_TRIANGLES,
                         cam_x, cam_y, cam_z, fov, viewport_h, 1.0f,
                         out_verts, &vert_count, out_indices, &index_count);
scene_destroy(sh);
```

The scene ABI's `scene_subdivide_adaptive` wraps the pipeline, returning vertex/index buffers directly for GPU upload.

**GenContainer flow.** `base_mesh` stores mesh geometry as blobs in MapDB (persistent assets). `tessellated_mesh` is a **memory cache** keyed by `(mesh_id, subdiv_level)` so the same mesh at the same camera distance doesn't re-tessellate every frame. The `tessellation.cache_tessellation` call writes to this cache. The pipeline reads camera position from parameters (`params.cam_x/y/z`), demonstrating **parameter-driven geometry**. This is the **asset → adaptive cache** pattern for real-time rendering.

---

## 16. ⚫ Full Multi-Dataset Laboratory — `lab_platform`

The capstone: five datasets, three pipelines at three precisions, crypto integrity, FFT, AI anomaly detection.

```yaml
apiVersion: genalgo/v1
kind: algorithm
metadata:
  name: lab_platform
  version: 1.0.0
  description: "Multi-precision laboratory: sensor fusion, crypto integrity, spectral analysis"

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
  - name: calibration
    backend: mapdb
    path: "$STATE/lab/cal.db"
    access: read
    columns:
      - { name: sensor_id, type: text, primary_key: true }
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
      - { name: calibrated_mean, type: decimal, precision: 50 }
      - { name: snr_db, type: decimal, precision: 50 }
      - { name: dominant_freq_hz, type: decimal, precision: 50 }
      - { name: anomaly_score, type: decimal, precision: 50 }
      - { name: quality_grade, type: enum, values: [A, B, C, F] }
      - { name: total_samples, type: bigint256 }
      - { name: checksum, type: bigint256 }
    indexes:
      - { name: ix_run, columns: [run_id] }
  - name: fft_buffers
    backend: memory
    columns:
      - { name: sensor_id, type: text }
      - { name: bin_index, type: int }
      - { name: frequency_hz, type: decimal, precision: 50 }
      - { name: magnitude, type: decimal, precision: 50 }

forms:
  - name: analysis_params
    table: run_parameters
    fields:
      run_id: { type: text, required: true }
      sensor_ids: { type: text, required: true }
      window_seconds: { type: int, default: 60 }
      fft_size: { type: combo, options: [512, 1024, 2048, 4096], default: 1024 }
      sign_results: { type: bool, default: true }

pipelines:
  - name: sensor_analysis
    precision: arbitrary
    parallel: true
    input:
      source: raw_sensors
      filter: "quality_flag = 'good' AND sensor_id IN (${params.sensor_ids})"
    stages:
      - name: calibrate
        type: script
        parallel_chunks: 16
        script: |
          cal = container.lookup("calibration", input.sensor_id)
          tc = 1.0 + cal.temp_coeff * (input.ambient_temp - cal.ref_temp)
          output.calibrated = (input.raw_value - cal.offset) * cal.gain * tc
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
      - name: spectral
        type: script
        parallel_chunks: 8
        script: |
          spectrum = fft(input.window_samples)
          mags = |spectrum|²
          peak = argmax(mags[1:params.fft_size/2])
          output.dominant_freq_hz = peak * input.sample_rate_hz / params.fft_size
          output.spectral_power = sum(mags) / params.fft_size
          for k in range(params.fft_size/2):
              container.write("fft_buffers", {
                  sensor_id: input.sensor_id, bin_index: k,
                  frequency_hz: k * input.sample_rate_hz / params.fft_size,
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
              sig = ecdsa_sign_bigint(msg, container.read_key("signing_key").private)
              output.signature_r = sig.r
              output.signature_s = sig.s
          output.checksum = input.data_hash
    output: { table: analysis_results, mode: append }
    schedule: on_demand

  - name: verify_ledger
    precision: bigint
    parallel: true
    input: { source: integrity_ledger, filter: "verified = false" }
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
          pub = { input.public_key_x, input.public_key_y }
          output.verified = ecdsa_verify_bigint(msg, input.signature_r, input.signature_s, pub)
    output: { table: integrity_ledger, mode: upsert }

  - name: report
    precision: float64
    input: { source: analysis_results, filter: "run_id = ${params.run_id}" }
    stages:
      - name: summarize
        type: aggregate
        function: group_by_stats
        params: { group_column: channel, value_columns: [calibrated_mean, snr_db, anomaly_score] }
    output: { table: analysis_results, mode: upsert }

build:
  optimize: O3
  flags: ["-march=native", "-ffast-math"]
```

**Generated ABI.** Three pipelines in one plugin, three precisions:

```c
algo_handle_t h = algo_create("{}");

// Pipeline 1: full analysis (arbitrary precision)
algo_run(h, "sensor_analysis",
         R"({"run_id":"run_001","sensor_ids":["T-001","P-001"],"fft_size":1024,
             "sign_results":true,"anomaly_threshold":3.0})");

// Pipeline 2: verify ledger (bigint precision)
algo_run(h, "verify_ledger", "{}");

// Pipeline 3: report (float64, fast)
algo_run(h, "report", R"({"run_id":"run_001"})");

// Read big integer results
char checksum_hex[128];
algo_result_bigint(h, "sensor_analysis", "checksum", checksum_hex, sizeof(checksum_hex));

algo_destroy(h);
```

**GenContainer flow.** This is the full data-flow map:

| Table | Backend | Access | Role |
|---|---|---|---|
| `raw_sensors` | mapdb | read | Primary input; bigint sequence + hash chain columns |
| `calibration` | mapdb | read | Joined via `container.lookup` per sensor |
| `integrity_ledger` | mapdb | readwrite | Written by pipeline 1, verified by pipeline 2 |
| `analysis_results` | mapdb | readwrite | Final output; read by pipeline 3 for reporting |
| `fft_buffers` | memory | write | Transient spectral data for interactive drill-down |

Three pipelines share these tables with **different precisions**: `arbitrary` for calibration math, `bigint` for crypto verification, `float64` for fast reporting. The `fft_buffers` memory table holds full spectra only during the session. This demonstrates every gen_algo capability in one spec: multi-precision, parallel stages, visitors, AI inference, cross-dataset joins, hash chains, ECDSA signing, FFT, and mixed persistent/transient storage.

---

## Summary Table

| # | Name | Difficulty | Precision | Pipelines | Tables | Key Feature |
|---|---|---|---|---|---|---|
| 1 | circle_math | 🟢 | float64 | 1 | 1 (in-place) | Simplest formula |
| 2 | sensor_stats | 🟢 | float64 | 1 | 2 | Aggregate fan-in |
| 3 | polynomial_eval | 🟡 | decimal128 | 1 | 2 | Parameter override via ABI |
| 4 | calibrate | 🟡 | decimal128 | 1 | 3 | Cross-dataset join |
| 5 | linear_solve | 🟡 | float64 | 1 | 3 | Coordinate-list → matrix |
| 6 | fft_analyzer | 🟡 | float64 | 1 | 2 | Transform → reduce |
| 7 | quantum_ho | 🟡 | arbitrary | 1 | 2 | Complex matrix eigensolve |
| 8 | monte_carlo_pi | 🟡 | float64 | 1 | 1 | Parameter-driven generator |
| 9 | hash_chain | 🔴 | bigint | 1 | 2 | Sequential SHA-256 chain |
| 10 | synth_voice | 🔴 | float32 | 1 | 2 | Real-time DSP, audio_buffer |
| 11 | image_postfx | 🔴 | float32 | 1 | 2 | RGBA blob image pipeline |
| 12 | visitor_timeseries | 🔴 | float64 | 1 | 2 | Visitor + sliding window |
| 13 | ecdsa_ledger | 🔴 | bigint | 2 | 2 | Sign + verify two-phase |
| 14 | anim_blend | ⚫ | float32 | 1 | 3 | Scene ABI, clip blending |
| 15 | adaptive_tess | ⚫ | float32 | 1 | 2 | Camera-driven tessellation |
| 16 | lab_platform | ⚫ | mixed | 3 | 5 | Full multi-precision lab |

Every example compiles with `python gen_algo.py build --spec <file>.yaml --compile` and produces a loadable `.so` plugin callable through the stable C ABI, with all data flowing through gen_container MapDB/memory tables.
