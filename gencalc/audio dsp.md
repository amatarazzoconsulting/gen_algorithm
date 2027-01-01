# gencalc DSP — Production Manual

**`gencalc/dsp.hpp`** · MTL C++ engine · header-only C++20 · schema `genalgo/v1` (rev 2)
Part of the GenContainer family · (c) 2026 Anthony Matarazzo · MIT

---

## Contents

1. [Overview & layering](#1-overview--layering)
2. [Build & integration](#2-build--integration)
3. [Quickstart (C++)](#3-quickstart-c)
4. [API reference — every routine](#4-api-reference)
   - 4.1 Types, errors, constants
   - 4.2 Numeric utilities
   - 4.3 Random numbers (`Rng`)
   - 4.4 Pitch
   - 4.5 Filter design & filtering
   - 4.6 Resampling & convolution
   - 4.7 `Instrument` (all fields)
   - 4.8 Core synthesis
   - 4.9 Effects
   - 4.10 Voices
   - 4.11 Audio I/O & engine hooks
   - 4.12 Banks, MTL parser, Synth1
   - 4.13 Rendering
   - 4.14 GenContainer bindings
   - 4.15 Sequencer
5. [C ABI reference (plugin + realtime)](#5-c-abi-reference)
6. [genalgo/v1 integration & RT contract](#6-genalgov1-integration)
7. [Examples — easy → difficult (all YAML inline)](#7-examples)
8. [Embedding in gen_application](#8-embedding-in-gen_application)
9. [Production operations](#9-production-operations)
10. [Troubleshooting](#10-troubleshooting)
11. [Appendices](#11-appendices)

---

## 1. Overview & layering

`dsp.hpp` is the C++20 port of the Python MTL renderer (`music_text/mtl`):
PolyBLEP oscillators, ADSR, RBJ/Butterworth filtering, compressor, tube,
overdrive, chorus, granular, delay/reverb ambience, drum/piano/acoustic voices,
the MTL text parser with 70 embedded presets, GenContainer parameter bindings,
and a built-in sequencer. Internal math is `double` (numpy parity); export is
`float32`.

```
┌────────────────────────────────────────────────────────────────────┐
│ Hosts: gen_application · cppux (.ps) · gen_webserver (offline) · DAW │
├────────────────────────────────────────────────────────────────────┤
│ C ABI: algo_* (control) + algo_process / events (realtime)           │
├────────────────────────────────────────────────────────────────────┤
│ gen_algo compiler (genalgo/v1 YAML → C++ plugin)                     │
│   RT node adapters: gencalc::dsp::nodes  (dsp_nodes.hpp)             │
├────────────────────────────────────────────────────────────────────┤
│ THIS HEADER: gencalc::dsp  (offline engine + containers + sequencer) │
├────────────────────────────────────────────────────────────────────┤
│ GenContainer / MapDB: patches · samples · automation · patterns      │
└────────────────────────────────────────────────────────────────────┘
```

**Division of labor.** `dsp.hpp` is an *offline* engine: it allocates
(`std::vector`) and is meant for control/worker threads. The *realtime* path is
the `gen_algo`-compiled node graph driven through the RT C ABI (§5–6); its node
adapters wrap this engine's algorithms with preallocated state. Three renderers
(Python MTL, this header, the RT graph) share **one preset format and one
parameter namespace**.

**The one rule:** the audio thread never allocates, locks, or touches the
database. Parameters arrive as timestamped events; state lives in preallocated
slots; samples are cached at init.

Namespace: everything is `gencalc::dsp`; the alias `namespace mtl = gencalc::dsp;`
is provided at the bottom of the header.

---

## 2. Build & integration

Requirements: C++20, standard library only. No Boost, no scipy, no external deps.

```bash
# Linux / macOS
g++   -std=c++20 -O3 -fno-math-errno -fno-trapping-math -ffp-contract=fast \
      -Iinclude app.cpp -o app -pthread
clang++ -std=c++20 -O3 -Iinclude app.cpp -o app -pthread

# Windows (MSVC)
cl /std:c++20 /O2 /EHsc /Iinclude app.cpp
```

| Flag | Status | Why |
|---|---|---|
| `-O3`, `-ffp-contract=fast` | recommended | speed, FMA |
| `-fno-math-errno`, `-fno-trapping-math` | recommended | vectorizable math |
| `-march=native` | local builds only | not distributable |
| `-march=x86-64-v3` | distributable profile | AVX2 baseline |
| `-ffast-math` | **forbidden in RT paths** | breaks denormal/NaN semantics |

Integration points:

- **gen_algo**: place at `<gencalc_path>/include/gencalc/dsp.hpp`; the generated
  CMake picks it up via `GENCALC_ROOT`. Node adapters include it directly.
- **cppux / .ps hosts**: load the compiled plugin; call the C ABI (§5).
- **gen_application**: mount via `host.application` manifest (§8).
- **gen_webserver**: offline renders only (WAV/FLAC preview); never run the RT
  graph inside a request handler.

---

## 3. Quickstart (C++)

Render an MTL preset to a 16-bit WAV in ~30 lines. The WAV writer is a useful
production utility; keep it next to the header.

```cpp
#include "gencalc/dsp.hpp"
#include <cstdio>
namespace mtl = gencalc::dsp;

// Minimal stereo 16-bit PCM WAV writer (production helper).
static void write_wav(const char* path, const mtl::Stereo& s, int rate) {
    const uint32_t n = (uint32_t)s[0].size(), bytes = n * 2 * 2;
    FILE* f = fopen(path, "wb");
    auto u32 = [&](uint32_t v){ fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v){ fwrite(&v, 2, 1, f); };
    fwrite("RIFF", 1, 4, f); u32(36 + bytes); fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f); u32(16); u16(1); u16(2); u32(rate);
    u32(rate * 4); u16(4); u16(16);
    fwrite("data", 1, 4, f); u32(bytes);
    for (uint32_t i = 0; i < n; ++i)
        for (int c = 0; c < 2; ++c) {
            double v = std::clamp(s[c][i], -1.0, 1.0);
            int16_t q = (int16_t)std::lrint(v * 32767.0);
            fwrite(&q, 2, 1, f);
        }
    fclose(f);
}

int main() {
    mtl::Bank bank = mtl::builtin_banks();          // 70 embedded presets
    mtl::Rng rng(42);
    mtl::RenderOptions opt; opt.bank = &bank; opt.velocity = 0.9;

    mtl::Buffer v = mtl::render_voice(*bank.find("cutting_lead"),
                                      "c4", 1.0, 48000, 2, rng, opt);
    mtl::Stereo s = { v, v };                        // mono -> dual mono
    write_wav("out/lead_c4.wav", s, 48000);
}
```

---

## 4. API reference

Conventions used below:

- **Thread**: `any` = pure/stateless, safe from any thread; `ctrl` = control or
  worker thread (allocates); `state` = caller must serialize access to the
  object. Nothing in this header is lock-free RT by itself (§6).
- **Throws**: `mtl::MtlError` unless noted.
- `rate` is always samples/second; `count`/`n` are sample counts; buffers are
  `double` unless the type says `FBuffer`.

### 4.1 Types, errors, constants

| Item | Definition | Use |
|---|---|---|
| `PI` | `constexpr double` | 3.14159…; use everywhere instead of M_PI |
| `Buffer` | `std::vector<double>` | internal mono audio / control blocks |
| `Stereo` | `std::vector<Buffer>` | `[channel][sample]`; 1 = mono, 2 = stereo |
| `FBuffer` | `std::vector<float>` | export format (matches Python float32) |
| `MtlError` | `struct : std::runtime_error` | every failure in the engine throws this |

### 4.2 Numeric utilities

**`long long pyround(double x)`** — banker's rounding (`std::nearbyint`), matching
Python `round`. Use for sample counts so C++ and Python renders align. Thread: any.

**`Buffer linspace(double a, double b, long n)`** — inclusive linear ramp
(`n==1` → `{a}`). Used for fades and unison detune spreads. Thread: any (allocates).

**`double bessel_i0(double x)`** — modified Bessel I₀ (series). Kaiser-window
helper for `resample_poly`. Thread: any.

**`std::pair<long,long> limit_denominator(double value, long max_den)`** —
continued-fraction rational approximation (`Fraction.limit_denominator`).
Returns `{numerator, denominator}`. Used to derive integer resample ratios for
sampler pitch-shift and sample-rate conversion. Thread: any.

### 4.3 Random numbers

**`class Rng`** — deterministic, seedable generator (mt19937_64 core) replacing
numpy's Generator. Same seed ⇒ same noise, reverb IR, and piano coupling.
Thread: state (one per render job; never share across threads).

| Method | Signature | Use |
|---|---|---|
| ctor | `explicit Rng(uint64_t seed = 0x4D544C)` | seed per song/voice for reproducibility |
| `uniform` | `double uniform(double lo, double hi)` | one uniform draw |
| `normal` | `double normal()` | Box–Muller gaussian (cached spare) |
| `uniform_block` | `Buffer uniform_block(double lo, double hi, long n)` | white-noise blocks |
| `normal_block` | `Buffer normal_block(long n)` | reverb IR / hammer noise |

```cpp
mtl::Rng rng(1234);
mtl::Buffer noise = rng.uniform_block(-1, 1, 256);
```

### 4.4 Pitch

**`const std::vector<std::string>& drums()`** — canonical drum names:
`kick snare clap hihat hat closed_hat open_hat tom cymbal ride perc`. Thread: any.

**`bool is_drum(std::string_view p)`** — true if `p` is a drum name. Voice
routing uses this to select the drum engine and skip pitch math. Thread: any.

**`double midi_to_freq(int note)`** — `440·2^((n−69)/12)`. A4=440 at 69.
Thread: any. RT-safe (no alloc).

**`double frequency(std::string_view pitch)`** — parse `"c4"`, `"f#3"`, `"bb2"`
to Hz. Throws on bad letter/number. Thread: any.

```cpp
double f = mtl::frequency("eb3");        // 155.56 Hz
```

### 4.5 Filter design & filtering

**`struct Biquad { double b0,b1,b2,a1,a2; }`** — normalized (a0=1) second-order
section. All designers return these; `sosfilt` consumes them.

| Routine | Signature | Use |
|---|---|---|
| `rbj` | `Biquad rbj(double cutoff, double rate, double q, bool highpass)` | RBJ LP/HP; the MTL voice filter. `q` = resonance (0.1–10) |
| `butter1` | `Biquad butter1(double fc, double rate, bool hp)` | 1st-order Butterworth (breath/bow noise HP) |
| `butter2` | `Biquad butter2(double fc, double rate, bool hp)` | 2nd-order (EQ bands, overdrive tone, reverb IR LP) |
| `butter_bp1` | `Biquad butter_bp1(double lo, double hi, double rate)` | 1st-order bandpass (piano hammer noise) |
| `butter` | `std::vector<Biquad> butter(int order, double fc, double rate, bool hp)` | SOS cascade, order 1–3 (throws otherwise). 3 = 1+2 |
| `sosfilt` | `Buffer sosfilt(const std::vector<Biquad>& sos, const Buffer& x)` | zero-state transposed-DF-II cascade (scipy `sosfilt` equivalent) |
| `biquad_filt` | `Buffer biquad_filt(const Biquad& f, const Buffer& x)` | single-section convenience |

All designers: thread any, RT-safe math. `sosfilt`/`biquad_filt` allocate the
output (ctrl). Keep `fc < rate/2`; callers clamp (the engine clamps to `0.45·rate`).

```cpp
auto y = mtl::biquad_filt(mtl::rbj(2000, 48000, 0.707, false), x);
```

### 4.6 Resampling & convolution

**`Buffer resample_poly(const Buffer& x, int up, int down)`** — integer-ratio
polyphase resampler with scipy's design (Kaiser β=5, `half_len=10·max(up,down)`,
zero padding, delay-compensated). Throws on non-positive ratios; `up==down`
returns input. Used for quality oversampling and sampler pitch-shift.
Thread: ctrl. *Fidelity note:* filter design matches scipy; sample-exact parity
across scipy versions is not guaranteed.

**`void fft(std::vector<std::complex<double>>& a, bool inverse)`** — in-place
radix-2 FFT. **`a.size()` must be a power of two.** `inverse=true` scales by 1/N.
Thread: any (caller owns buffer).

**`Buffer fftconvolve_full(const Buffer& a, const Buffer& b)`** — full linear
convolution (`signal.fftconvolve(..., 'full')`), auto zero-pads to next pow2.
Output length `a.size()+b.size()−1`. Used by reverb. Thread: ctrl.

```cpp
mtl::Buffer up = mtl::resample_poly(x, 2, 1);      // 2x oversample
mtl::Buffer y  = mtl::fftconvolve_full(dry, ir);   // reverb tail
```

### 4.7 `Instrument` — all fields

Plain struct mirroring `model.Instrument` field-for-field; defaults preserved.
Column names in GenContainer rows are identical (§4.14). Ranges are the MTL
parser's validation bounds.

| Field | Type | Default | Range / values | Use |
|---|---|---|---|---|
| `name` | string | — | identifier | preset key; drum engines key off it |
| `engine` | string | `synth` | synth, piano, pluck, bell, fm, drum, trumpet, violin, vibes, organ, sampler, multisampler, soundfont, layered | voice selector |
| `waveform` | string | `sine` | sine, saw, square, triangle, noise | OSC1 wave |
| `attack` | double | 0.005 | s, ≥0.001 enforced | ADSR A |
| `decay` | double | 0.12 | s | ADSR D |
| `sustain` | double | 0.65 | 0–1 | ADSR S |
| `release` | double | 0.15 | s, ≥0.005 enforced | ADSR R |
| `cutoff` | double | 12000 | 20–96000 Hz | filter cutoff |
| `resonance` | double | 0.707 | 0.1–10 | filter Q |
| `filter_type` | string | `lowpass` | lowpass, highpass | RBJ mode |
| `unison` | int | 1 | 1–8 | voice count |
| `detune` | double | 0.01 | 0–0.1 | unison spread (fraction) |
| `drive` | double | 0 | 0–8 | post-chain tanh saturation |
| `reverb` | double | 0 | 0–1 | reverb mix |
| `reverb_seconds` | double | 1.5 | s | IR length |
| `delay` | double | 0 | 0–1 | delay mix |
| `delay_time` | double | 0.25 | 0–3 s | echo spacing |
| `feedback` | double | 0.3 | 0–0.9 | echo feedback |
| `lfo_rate` | double | 0 | Hz | cutoff LFO rate |
| `lfo_depth` | double | 0 | Hz | cutoff LFO depth |
| `program` | optional\<int\> | — | 0–127 | GM program tag |
| `drawbars` | array\<double,9\> | 8,8,8,0… | 0–8 each | organ drawbars |
| `rotary` | double | 0.8 | 0–10 | organ rotary rate |
| `percussion` | double | 0.15 | 0–1 | organ key percussion |
| `vibrato_rate` | double | 5.5 | 0.1–12 Hz | acoustic vibrato |
| `vibrato_depth` | double | 0.003 | 0–0.02 | vibrato depth |
| `sample_path` | string | "" | path | sampler WAV |
| `root_pitch` | string | `c4` | pitch | sampler root |
| `hammer` | double | 0.5 | 0–1 | piano hardness |
| `soundboard` | double | 0.35 | 0–1 | piano body resonance |
| `string_detune` | double | 0.7 | 0–10 cents | piano unison strings |
| `pedal` | double | 0 | 0–1 | sustain pedal (extends release ×2) |
| `stereo_width` | double | 0.65 | 0–1 | piano width (host use) |
| `sample_map` | string | "" | path | multisampler map (hook) |
| `reverb_type` | string | `hall` | room, hall, cathedral, plate, spring, chamber, ambient, shimmer | IR character (App. B) |
| `tube_drive` | double | 0 | 0–20 | tube saturation |
| `tube_bias` | double | 0.5 | 0–1 | tube asymmetry |
| `tube_mix` | double | 1 | 0–1 | tube wet/dry |
| `overdrive_drive` | double | 0 | 0–20 | overdrive gain |
| `overdrive_tone` | double | 5000 | 200–96000 Hz | post-LP |
| `overdrive_mix` | double | 1 | 0–1 | wet/dry |
| `compressor_threshold` | double | 1 | linear | threshold (dB→lin in parser) |
| `compressor_ratio` | double | 1 | 1–100 | ≤1 bypasses |
| `compressor_attack` | double | 0.01 | s | gain attack |
| `compressor_release` | double | 0.1 | s | gain release |
| `compressor_makeup` | double | 1 | linear | output gain |
| `chorus_rate` | double | 0 | Hz | ≤0 bypasses |
| `chorus_depth` | double | 0.002 | s | delay swing |
| `chorus_mix` | double | 0 | 0–1 | ≤0 bypasses |
| `eq_low/mid/high` | double | 1 | 0–4 | 3-band split EQ (250/4000 Hz) |
| `sf2_path` / `sf2_preset` | string | "" | — | soundfont hook inputs |
| `layers` | vector\<string\> | — | preset names | layered children |
| `layer_balance` | vector\<double\> | — | 0–1 | per-child gain |
| `oscillator2_waveform` | string | "" | wave or "" | OSC2 (empty = off) |
| `oscillator2_level` | double | 0 | 0–1 | OSC2 mix |
| `oscillator2_semitones` | int | 0 | −48–48 | OSC2 transpose |
| `oscillator2_detune` | double | 0 | 0–0.1 | OSC2 fine detune |
| `grain_size` | double | 0.08 | 0.005–0.5 s | grain length |
| `grain_density` | double | 12 | 1–200 Hz | grains/sec |
| `grain_spray` | double | 0 | 0–2 s | position jitter |
| `grain_pitch` | double | 0 | −24–24 st | grain pitch |
| `grain_mix` | double | 0 | 0–1 | ≤0 bypasses |

### 4.8 Core synthesis

**`Buffer blep(const Buffer& phase, double step)`** — PolyBLEP correction for a
discontinuity over two samples. Input phases in [0,1); `step = freq/rate`.
Building block for saw/square. Thread: ctrl.

**`Buffer oscillator(const std::string& wave, double freq, long count, double rate, double phase_offset = 0.0)`**
— band-limited oscillator. `sine` exact; `saw`/`square` PolyBLEP; `triangle`
additive odd harmonics (≤64, below Nyquist). **`freq ≥ rate/2` returns silence.**
Unknown wave falls through to triangle. Thread: ctrl.

**`Buffer envelope(long count, long gate_samples, const Instrument& inst, double rate)`**
— ADSR block. Attack linear (min 1 ms); decay exponential toward sustain;
**release starts at the current level** (short notes included) with a squared
ramp to zero. `gate_samples` clamped to `count−1`. Thread: ctrl.

```cpp
auto osc = mtl::oscillator("saw", 440, 48000, 48000);       // 1 s saw
auto env = mtl::envelope(48000, 24000, inst, 48000);        // 0.5 s gate
```

### 4.9 Effects

All effects: thread ctrl; bypass conditions return the input unchanged.

**`Buffer modulated_filter(const Buffer& x, double rate, const Instrument& inst, long start_sample, const std::function<double(double)>& curve)`**
— RBJ LP/HP with optional cutoff automation. Static path when no curve and no
LFO. Otherwise updates coefficients at **1 kHz** and reconstructs transposed
state from I/O history so sweeps never reset the filter. `curve(time_seconds)`
overrides base cutoff; LFO adds `lfo_depth·sin(2π·lfo_rate·t)`. Cutoff clamped
20 Hz…0.45·rate. `start_sample` keeps phase continuous across blocks.

**`Buffer compressor(const Buffer& x, double rate, const Instrument& inst)`**
— peak detector, soft gain computer `T·(d/T)^(1/R)`, one-pole attack/release
smoothing (first sample seeded), makeup gain. Bypass when `ratio ≤ 1`.

**`Buffer tube(const Buffer& x, const Instrument& inst)`** — asymmetric tanh
saturation: `tanh(x·(1+drive)+bias·0.12) − tanh(bias·0.12)`, wet/dry by
`tube_mix`. Bypass when `tube_drive ≤ 0`.

**`Buffer overdrive(const Buffer& x, double rate, const Instrument& inst)`** —
`tanh(x·(1+3·drive))` then 2nd-order Butterworth LP at `min(tone, 0.45·rate)`,
wet/dry by `overdrive_mix`. Bypass when drive ≤ 0.

**`Buffer chorus(const Buffer& x, double rate, const Instrument& inst)`** —
single-voice LFO-modulated delay, `depth·(1+sin)` seconds, integer-sample reads
(zero before start), wet/dry by `chorus_mix`. Bypass when mix or rate ≤ 0.

**`Stereo granular(const Stereo& src, double rate, const Instrument& inst, Rng& rng)`**
— overlap-add grain reconstruction: Hann window, hop = `rate/density`, jitter
±`spray`, pitch ratio `2^(pitch/12)`, linear-interp reads, **shared stereo
positions**, weight-normalized. Bypass when `grain_mix ≤ 0`.

**`Buffer granular_mono(const Buffer& x, double rate, const Instrument& inst, Rng& rng)`**
— mono convenience wrapper (early-out when mix ≤ 0).

**`Buffer ambience(Buffer audio, const Instrument& inst, double rate, Rng& rng)`**
— delay + reverb tail. Delay: finite echo train, ≤64 repeats / 3 s, stops below
−60 dB. Reverb: deterministic gaussian FIR per `reverb_type` (App. B), predelay
zeroed, Butterworth LP, spring adds a 23 ms rolled copy, shimmer blends an
up/down-resampled copy; IR energy-normalized; full FFT convolution; wet scaled
0.4. Output is longer than input (tails).

**`Buffer apply_insert_chain(Buffer audio, const Instrument& inst, double rate, long start_sample, const std::function<double(double)>& curve)`**
— the canonical insert order: filter → 3-band EQ (only if any band ≠ 1) →
compressor → tube → overdrive → chorus → drive. Used by both voice rendering
and `process_audio`.

### 4.10 Voices

**`Buffer drum_voice(const Instrument& inst, double rate, Rng& rng)`** —
analytic drums keyed by `inst.name` (`hat`/`closed_hat` alias to `hihat`).
Kick/tom: analytic pitch-sweep integral + click; snare/clap: HP noise (+185 Hz
body for snare, triple-burst envelope for clap); hats/cymbals: 3rd-order HP
noise. Duration table in App. C, scaled by `max(0.5, decay/0.12)`, capped 3 s;
0.8 ms fade-in. Thread: ctrl.

**`Buffer piano_voice(const Instrument& inst, double freq, const Buffer& t, double rate, Rng& rng, double velocity, double gate_seconds)`**
— stiff-string dispersion (first partial normalized in tune), ≤96 partials,
hammer-position notches, velocity brightness, 1/2/3 unison strings by register
with random coupling, felt noise (bandpass), soundboard modes (98/185/310/520 Hz),
damper noise at release. **`gate_seconds < 0` disables the release-noise term.**
`t` is the time axis (seconds). Output ×0.95. Thread: ctrl.

**`Buffer acoustic_voice(const Instrument& inst, double freq, const Buffer& t, double rate, Rng& rng, double velocity)`**
— engine-dispatched: `organ` (9 drawbars, dB-weighted, percussion, key click,
rotary AM, ×0.7), `vibes` (3 inharmonic partials + tremolo, ×0.75), `trumpet`
(dynamic spectral tilt by velocity, 1500 Hz formant, breath noise, ×0.38),
else violin-family (1/n^1.25, dual formants 500/2600 Hz, bow noise, ×0.5).
Vibrato integrated analytically with delayed onset. Thread: ctrl.

### 4.11 Audio I/O & engine hooks

**`struct WavData { Stereo channels; uint32_t rate; }`** — decoded WAV.

**`WavData read_wav(const std::string& path)`** — built-in reader: PCM 16/24/32
and IEEE float32 (fmt 3), any channel count, chunk-skipping. Throws on missing
file/bad RIFF/zero format. *Limitation:* WAVE_FORMAT_EXTENSIBLE is read as PCM —
convert extensible-float files or supply `sample_loader`. Thread: ctrl (file I/O).

**`struct EngineHooks`** — plug asset engines without touching the core:

| Member | Signature | Use |
|---|---|---|
| `multisampler` | `Stereo(const Instrument&, const string& pitch, int count, int rate, Rng&, double velocity)` | zone-mapped multisample voice |
| `soundfont` | `Buffer(const Instrument&, const string& pitch, double gate, int rate, double velocity)` | SF2 playback |
| `sample_loader` | `WavData(const string& path)` | override WAV reader (e.g., GenContainer blob cache) |

**`EngineHooks& hooks()`** — process-wide singleton. Install at init (ctrl);
read on render threads. Missing hook + engine selected ⇒ `MtlError`.

**`Buffer load_sample_mono(const std::string& path, int target_rate)`** — load
via hook or `read_wav`, average to mono, resample to `target_rate` with a
rational ratio (`limit_denominator(…, 4096)`). Thread: ctrl.

```cpp
mtl::hooks().sample_loader = [](const std::string& id) {
    return my_container_cache.read_wav(id);      // GenContainer-backed
};
```

### 4.12 Banks, MTL parser, Synth1

**`class Bank`** — preset registry. Thread: state (build at init; read-only
afterwards is safe from any thread).

| Member | Use |
|---|---|
| `std::unordered_map<std::string, Instrument> instruments` | direct access if needed |
| `const Instrument* find(const std::string&) const` | lookup; `nullptr` if absent |
| `void add(Instrument)` | insert/replace by `inst.name` |
| `void load_text(const std::string& mtl, double bpm = 120)` | parse MTL text into the bank |
| `void load_file(const std::string& path, double bpm = 120)` | parse an `.mtl` file (throws if unreadable) |

**`void parse_mtl(const std::string& text, Bank& bank, double bpm, int depth = 0)`**
— the MTL grammar (App. D): `instrument`, `from` inheritance, `import bank`,
all effect lines, units (`ms/s/hz/db`, rhythmic fractions at `bpm`), free-form
descriptors. Throws on unknown parent or >8 import depth. `bpm` only affects
rhythmic LFO rates.

**`const char* bank_acoustic() / bank_electronic() / bank_organs() / bank_hybrid()`**
— the four authored banks, embedded verbatim (70 presets, App. A).

**`const char* builtin_bank_text(const std::string& name)`** — name → embedded
text, or `nullptr`. Used by `import bank`.

**`Bank builtin_banks(double bpm = 120.0)`** — all four banks parsed in
dependency order. The standard starting point.

**`Instrument synth1_instrument(const std::string& name, const std::map<int,int>& p)`**
— Synth1 `.sy1` parameter map → Instrument (App. E). Feed it parsed
`index,value` pairs; bank curation/ZIP walking stays in Python (`synth1.py`) or
your importer.

```cpp
mtl::Bank bank = mtl::builtin_banks();
bank.load_file("mtl/presets/general_midi.mtl");   // 128 GM patches, unchanged
bank.load_file("mtl/presets/synth1_bank.mtl");    // ~2000 curated patches
```

### 4.13 Rendering

**`struct RenderOptions`**

| Field | Default | Use |
|---|---|---|
| `start_sample` | 0 | absolute offset for LFO/curve phase continuity |
| `cutoff_curve` | null | `double(double t_seconds)` cutoff automation |
| `velocity` | 0.8 | 0–1, drives brightness/noise |
| `bank` | nullptr | **required for `layered`** |

**`Buffer render_voice(const Instrument& inst, std::string_view pitch, double gate_seconds, int rate, int quality, Rng& rng, const RenderOptions& opt = {})`**
— the full offline voice: engine dispatch (drum / layered / multisampler /
soundfont / piano / acoustic / sampler / pluck / bell / fm / noise / unison
osc), OSC2 mix, ADSR, insert chain, 5 ms end fade, quality oversampling,
granular, ambience, **×0.35 voice scaling**. `quality`: 1–2 → 1×, 3–4 → 2×,
5+ → 4× internal rate. Drum pitches (`is_drum`) bypass pitch math. Throws:
layered without bank, unknown layer, missing hooks, bad pitch. Thread: ctrl.

**`FBuffer synthesize(...)`** — same arguments; float32 export of `render_voice`.
This is the Python-API-parity entry point.

**`Stereo process_audio(const Stereo& audio, const Instrument& inst, int rate, int quality, Rng& rng, long start_sample = 0, const std::function<double(double)>& curve = {})`**
— track insert chain on existing audio, channels preserved: per-channel
oversample → insert chain → downsample; then shared-position granular; then
per-channel ambience. **No 0.35 scaling** (it's a track effect, not a voice).

**`Buffer process_audio_mono(Buffer audio, const Instrument& inst, int rate, int quality, Rng& rng, long start_sample, const std::function<double(double)>& curve)`**
— mono variant used internally by multisampler/soundfont paths; also useful
for stem processing.

```cpp
mtl::RenderOptions opt; opt.bank = &bank; opt.velocity = 0.9;
opt.cutoff_curve = [](double t){ return 800 + 4000 * std::min(t / 2.0, 1.0); };
auto v = mtl::render_voice(*bank.find("vapor_sweep"), "c3", 2.0, 48000, 4, rng, opt);
```

### 4.14 GenContainer bindings (`gencalc::dsp::container`)

**`using Value = std::variant<double, int64_t, bool, std::string, std::vector<double>, std::vector<std::string>>;`**
**`using Row = std::map<std::string, Value>;`** — one object = one row; column
names equal the Python `Instrument` field names, so existing rows round-trip.

**`struct ObjectStore`** — the facade to implement over your GenContainer /
mapdb / UniversalDB component:

| Method | Contract |
|---|---|
| `bool read(string_view object, Row& out)` | false if absent |
| `void write(string_view object, const Row&)` | upsert; must bump revision |
| `uint64_t revision(string_view object)` | monotonic change counter (0 if absent) |
| `vector<string> list(string_view prefix)` | object ids under prefix |

**`class MemoryStore : public ObjectStore`** — in-memory implementation
(sorted `list`, per-object revision). Tests, presets, standalone apps.
Thread: state — guard with a mutex if shared; all access stays on ctrl.

**`double as_double(const Value&, double d = 0)`** / **`std::string as_string(const Value&, const std::string& d = "")`**
— tolerant coercions (int/bool → double; missing → default).

**`Row instrument_to_row(const Instrument&)`** — serialize every field
(program omitted when unset; drawbars/layers/balances as vectors).

**`void instrument_from_row(Instrument&, const Row&)`** — merge present columns
onto the struct; absent columns keep current values (patch-over-preset semantics).

**`class ParamBinding`** — live control link.

| Method | Use |
|---|---|
| `ParamBinding(ObjectStore&, std::string object, Instrument& target)` | bind; captures current revision |
| `bool refresh()` | if revision changed, pull row into target; returns true on change. Call once per block **on ctrl**, then hand the snapshot to the audio side |
| `void push()` | write current instrument back; resync revision |

**`void store_bank(ObjectStore&, const std::string& prefix, const Bank&)`** —
persist every preset as `"<prefix>/<name>"`.

**`void load_bank(ObjectStore&, const std::string& prefix, Bank&)`** — read them
back; empty `name` column falls back to the object suffix.

```cpp
// Adapter skeleton over your GenContainer facade:
class GcStore : public mtl::container::ObjectStore {
    gc::Facade& gc_;
public:
    explicit GcStore(gc::Facade& g) : gc_(g) {}
    bool read(std::string_view o, mtl::container::Row& r) override { return gc_.get(o, r); }
    void write(std::string_view o, const mtl::container::Row& r) override { gc_.put(o, r); }
    uint64_t revision(std::string_view o) override { return gc_.rev(o); }
    std::vector<std::string> list(std::string_view p) override { return gc_.keys(p); }
};

GcStore store(gc);
mtl::container::store_bank(store, "synth", bank);
mtl::Instrument lead = *bank.find("cutting_lead");
mtl::container::ParamBinding bind(store, "synth/cutting_lead", lead);
// per control tick: if (bind.refresh()) publish_snapshot_to_audio(lead);
```

### 4.15 Sequencer

**`struct Note`** — `start` (beats, 0), `length` (beats, 0.25), `pitch`
(`"c4"` or drum name), `velocity` (0–1, 0.8), `channel` (0).

**`struct Track`** — `instrument` (bank key), `gain` (1), `pan` (−1…+1, 0;
equal-power), `notes`.

**`struct TempoChange`** — `beat`, `bpm`. Empty `tempo_map` ⇒ constant `bpm`.

**`class Sequencer`** — public fields: `sample_rate` (48000), `quality` (2),
`bpm` (120), `tempo_map`, `tracks`, `bank` (required), `loop_start/loop_end`
(−1 = off), `seed`. Thread: state.

| Method | Signature | Use |
|---|---|---|
| `beat_to_seconds` | `double beat_to_seconds(double beat) const` | tempo-map-aware beat→time |
| `total_beats` | `double total_beats() const` | end of last note |
| `render` | `Stereo render(double tail_seconds = 2.0) const` | **offline** full mix; per-note `render_voice` at exact start offsets; equal-power pan; throws without bank/unknown instrument |
| `play` / `stop` | `void play(); void stop();` | transport; `stop` clears active voices + schedule |
| `seek` | `void seek(double beats)` | reposition; clears voices/schedule |
| `position` / `playing` | `double position() const; bool playing() const;` | transport query |
| `process` | `void process(float* out, std::size_t frames)` | **reference** streaming: interleaved stereo out; renders each voice at note-on then streams it. *Allocates at note-on and uses constant `bpm`* — use for previews/tests or pre-render on a worker; production RT uses the compiled graph (§5–6). Loop points clear the schedule |
| `save_pattern` | `void save_pattern(container::ObjectStore&, const std::string& seq) const` | persist: `seq` head {bpm,quality,sample_rate}; `seq/track/i` {instrument,gain,pan}; `seq/track/i/note/j` {start,length,pitch,velocity,channel} |
| `load_pattern` | `void load_pattern(container::ObjectStore&, const std::string& seq)` | restore; stops at first missing index |

```cpp
mtl::Sequencer seq;
seq.bank = &bank; seq.bpm = 110; seq.sample_rate = 48000; seq.quality = 4;
mtl::Track t; t.instrument = "cutting_lead"; t.pan = 0.2;
t.notes = {{0,1,"c4",0.9},{1,1,"eb4",0.8},{2,2,"g4",0.85}};
seq.tracks.push_back(t);
mtl::Stereo mix = seq.render(2.5);
write_wav("out/song.wav", mix, 48000);
seq.save_pattern(store, "song/intro");           // GenContainer persistence
```

*Internal helpers (`detail::tokenize`, `apply_property`, …) are not public API.*

---

## 5. C ABI reference

Exported by the `gen_algo`-compiled plugin. Control functions may allocate;
RT functions are wait-free and allocation-free.

### 5.1 Control plane (v1.4 ABI)

| Routine | Thread | Use |
|---|---|---|
| `algo_handle_t algo_create(const char* config_json)` | ctrl | instance; `nullptr` on OOM |
| `void algo_destroy(algo_handle_t)` | ctrl | free instance |
| `int algo_run(h, const char* pipeline, const char* params_json)` | ctrl | run a **non-realtime** pipeline; 0 ok / −1 fail / −2 cancelled |
| `int algo_status(h, char* out, size_t max)` | ctrl | JSON status map; 1 = truncated |
| `int algo_result(h, const char* pipeline, char* out, size_t max)` | ctrl | last result JSON; −1 if none |
| `int algo_cancel(h, const char* pipeline)` | ctrl | set cancel flag (honored at dispatch) |
| `int algo_list_pipelines(h, char* out, size_t max)` | ctrl | JSON array of names |
| `int algo_search_functions(h, const char* query, char* out, size_t max)` | ctrl | catalog search (AND of words) |
| `int algo_result_bigint(h, pipeline, field, char* out_hex, size_t max)` | ctrl | hex of bigint scalar/first-row field |
| `int algo_set_param_bigint(h, pipeline, param, const char* hex)` | ctrl | queue hex param for bigint pipelines |
| `const char* algo_version()` | any | generator version string |
| `const char* algo_precision(h, const char* pipeline)` | any | precision name or `nullptr` |

String-out convention: `0` ok, `1` truncated, `−1` error (`max==0` ⇒ −1).

### 5.2 Realtime extension

| Routine | Thread | Use |
|---|---|---|
| `int algo_audio_configure(h, const char* json)` | ctrl | `{"sample_rate":48000,"block_size":256,"max_voices":16,"flush_denormals":true}` — allocates **all** state, scratch, delay lines, sample cache. 0 / −1 |
| `uint32_t algo_param_slot(h, const char* path)` | ctrl | resolve `"filter_cutoff"` → slot once at load |
| `int algo_push_events(h, const algo_event_t* ev, uint32_t n)` | ctrl | wait-free SPSC enqueue; returns accepted count (retry remainder next block) |
| `int algo_process(h, const char* graph, uint32_t frames, float* out_interleaved)` | **audio** | run full RT graph → ring; 0 ok / −1 error / −3 xrun (zero-filled) |
| `int algo_process_into(h, graph, frames, const float* in, float* out)` | **audio** | live-input variant (effects on external audio) |
| `uint32_t algo_active_voices(h)` | ctrl | polyphony count |
| `int algo_voice_idle(h, uint32_t voice)` | ctrl | 1 when ADSR reached idle → free the row |

```c
typedef struct {
    uint32_t frame_offset;  /* 0..block_size-1: sample-accurate within block */
    uint32_t type;          /* NOTE_ON=1 NOTE_OFF=2 PARAM=3 GATE=4 TRANSPORT=5 */
    uint32_t slot;          /* param slot, or voice id for note events */
    float    value;         /* param value, or velocity 0..1 */
    int32_t  note;          /* MIDI note for note events */
} algo_event_t;
```

```c
algo_handle_t h = algo_create("{}");
algo_audio_configure(h, "{\"sample_rate\":48000,\"block_size\":256,\"max_voices\":16}");
uint32_t cutoff = algo_param_slot(h, "filter_cutoff");
algo_event_t ev[] = {
    {0, 1, 0, 0.9f, 60},                 /* NOTE_ON voice 0, C4 */
    {128, 3, cutoff, 5200.0f, 0},        /* PARAM mid-block, sample-accurate */
};
algo_push_events(h, ev, 2);
/* audio callback: */ algo_process(h, "rt_graph", 256, out);
algo_destroy(h);
```

### 5.3 Threading model

| Thread | Allowed | Never |
|---|---|---|
| Control (UI/host) | DB reads/writes, patch load, `push_events`, `audio_configure`, `dsp.hpp` renders | touch audio buffers directly |
| Audio (callback) | `algo_process`, event pop, state slots, scratch buses, ring publish | allocate, lock, log, DB, `dsp.hpp` calls |

---

## 6. genalgo/v1 integration

Schema extensions (rev 2): `backend: audio_buffer` (`kind: ring|scratch`),
`precision: float32`, `stage.type: dsp_node` (`node/params/state/output/audio_rate`),
`realtime: true`, `sample_rate`/`block_size` constants, `audio://`/`param://`,
`state.<slot>` (preallocated POD), `${params.x}` (one flat namespace shared with
forms/patches/ABI slots).

**RT contract (compiler-enforced):** no alloc/locks/syscalls/DB in stages; all
memory at configure; samples cached at init; loops bounded by `block_size` or
constants; events interpolated per-sample (smoothed) or switched at
`frame_offset`; FTZ/DAZ on; `-ffast-math` rejected; `float64` rejected in RT;
`container.*` rejected in stages; unresolved `${params.*}`/`${state.*}` rejected;
same-ring read+write rejected; `ring_buffer_frames ≥ 4×block_size`.

**Node → engine mapping** (RT adapters in `dsp_nodes.hpp` wrap this header):

| YAML node | Engine backing |
|---|---|
| `oscillator` | `oscillator()` + `blep()`; per-sample phase slot |
| `white_noise` | `Rng::uniform_block` (per-instance seed) |
| `adsr` | `envelope()` semantics, per-sample state; gate-off from any stage |
| `svf` | trapezoidal SVF adapter (offline equivalent: `rbj`+`sosfilt`) |
| `lfo` | control-rate phase slot; consumers interpolate |
| `sampler` | `load_sample_mono` cache + cubic interp; pos/dir slots |
| `chorus` | `chorus()` algorithm, persistent lines |
| `stereo_delay` / `plate_reverb` | RT adapters (offline equivalent: `ambience`) |
| `compressor` / `brickwall_limiter` | `compressor()` / lookahead adapter |
| `voice_mixdown` / `ring_write` | scratch reduction / SPSC publish |
| `midi_to_freq`, `cubic_interp`, `tpdf_dither`, `peak_max` | direct / adapter utilities |

Spec conveniences used by the examples: `imports` (merge library, local wins),
pipeline `params` (default slot values), inline `state`, and the `host:` block
(`render/presets/samples/sequencer/audio/automation/record/bounce/application`)
which the compiler ignores and hosts consume.

---

## 7. Examples

Ladder: each rung adds one idea. Build any with
`python gen_algo.py build --spec <file> --out gen/NN --compile`.
Levels 1–3 are offline; 4–8 are realtime.

| # | Name | RT | You learn |
|---|---|---|---|
| 1 | hello_sine | no | one node → WAV |
| 2 | envelope_beep | no | ADSR, params, inline state, gate |
| 3 | preset_song | no | imports, MTL presets, sequencer |
| 4 | mono_synth | yes | configure, slots, events, native callback |
| 5 | poly_synth | yes | 16 voices, stealing, mixdown, reaping |
| 6 | drum_sampler | yes | sample seeding, note map, loops |
| 7 | effects_rack | yes | live input, beat sync, automation |
| 8 | gen_application_session | yes | sequence + automate + record + bounce |

### Level 1 — `01_hello_sine.yaml`

```yaml
# Level 1: a 440 Hz sine for two seconds, exported to WAV. No realtime, no voices.
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: hello_sine, version: 1.0.0 }

data:
  - name: rendered_output
    backend: mapdb
    path: "$STATE/dsp/hello.db"
    access: readwrite
    columns:
      - { name: frame, type: int, primary_key: true }
      - { name: left, type: real }
      - { name: right, type: real }

pipelines:
  - name: tone
    precision: float32
    realtime: false
    sample_rate: 48000
    block_size: 256
    params:                      # default slot values (host/events may override)
      freq: 440.0
      level: 0.5
    stages:
      - name: osc
        type: dsp_node
        node: oscillator
        params: { waveform: sine, freq: "${params.freq}" }
        state: { phase: 0.0 }    # inline state: compiler allocates the POD slot
        output: { audio: tone }
      - name: out
        type: script
        script: |
          output.left  = input.tone * params.level
          output.right = input.tone * params.level
    output: { table: rendered_output, mode: append }

host:
  render: { duration_seconds: 2.0, export_wav: "out/hello_sine.wav" }

build: { optimize: O2 }
```

**Run:** `calc.render_offline("tone", seconds=2.0)` then
`calc.export_wav("rendered_output", "out/hello_sine.wav")`.
**Try:** `freq: 220.0`, or `waveform: saw`.

### Level 2 — `02_envelope_beep.yaml`

```yaml
# Level 2: shape the sine with an ADSR. Gate lifts at 1.0 s; release rings out.
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: envelope_beep, version: 1.0.0 }

data:
  - name: rendered_output
    backend: mapdb
    path: "$STATE/dsp/beep.db"
    access: readwrite
    columns:
      - { name: frame, type: int, primary_key: true }
      - { name: left, type: real }
      - { name: right, type: real }

pipelines:
  - name: beep
    precision: float32
    realtime: false
    sample_rate: 48000
    block_size: 256
    params:
      freq: 440.0
      level: 0.8
      gate: true
      env_attack: 0.01
      env_decay: 0.20
      env_sustain: 0.60
      env_release: 0.40
    stages:
      - name: osc
        type: dsp_node
        node: oscillator
        params: { waveform: sine, freq: "${params.freq}" }
        state: { phase: 0.0 }
        output: { audio: tone }
      - name: env
        type: dsp_node
        node: adsr
        params:
          gate: "${params.gate}"
          attack: "${params.env_attack}"
          decay: "${params.env_decay}"
          sustain: "${params.env_sustain}"
          release: "${params.env_release}"
        state: { stage: idle, level: 0.0 }
        output: { audio: env }
      - name: out
        type: script
        script: |
          shaped = input.tone * input.env * params.level
          output.left  = shaped
          output.right = shaped
    output: { table: rendered_output, mode: append }

host:
  render:
    duration_seconds: 1.6
    gate_seconds: 1.0            # host pushes GATE off at this time
    export_wav: "out/beep.wav"

build: { optimize: O2 }
```

**Try:** `env_release: 1.2`, `env_sustain: 0.0` for a pluck.

### Level 3 — `03_preset_song.yaml`

```yaml
# Level 3: play authored MTL presets with the built-in sequencer. Offline bounce.
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: preset_song, version: 1.0.0 }

imports: [ "lib:gencalc_dsp" ]   # merge the library's tables/forms/pipelines

host:
  presets:
    load_banks: [electronic, organs, acoustic, hybrid]   # seeded into `patches`
  sequencer:
    bpm: 110
    sample_rate: 48000
    quality: 4
    tracks:
      - instrument: velvet_pad
        gain: 0.7
        pan: -0.2
        notes:
          - { start: 0, length: 4, pitch: c3,  velocity: 0.7 }
          - { start: 0, length: 4, pitch: eb3, velocity: 0.6 }
          - { start: 0, length: 4, pitch: g3,  velocity: 0.6 }
          - { start: 4, length: 4, pitch: ab2, velocity: 0.7 }
          - { start: 4, length: 4, pitch: c3,  velocity: 0.6 }
          - { start: 4, length: 4, pitch: eb3, velocity: 0.6 }
      - instrument: cutting_lead
        gain: 0.8
        pan: 0.2
        notes:
          - { start: 0.0, length: 0.5, pitch: c5,  velocity: 0.9 }
          - { start: 0.5, length: 0.5, pitch: eb5, velocity: 0.8 }
          - { start: 1.0, length: 1.0, pitch: g5,  velocity: 0.85 }
          - { start: 2.0, length: 0.5, pitch: f5,  velocity: 0.8 }
          - { start: 2.5, length: 0.5, pitch: eb5, velocity: 0.75 }
          - { start: 3.0, length: 1.0, pitch: c5,  velocity: 0.8 }
      - instrument: focused_sub
        gain: 0.9
        notes:
          - { start: 0, length: 2, pitch: c2,  velocity: 0.9 }
          - { start: 2, length: 2, pitch: c2,  velocity: 0.8 }
          - { start: 4, length: 2, pitch: ab1, velocity: 0.9 }
          - { start: 6, length: 2, pitch: ab1, velocity: 0.8 }
  render: { tail_seconds: 2.5, export_wav: "out/preset_song.wav" }

build: { optimize: O3 }
```

**C++ equivalent:** the `Sequencer` snippet in §4.15. Patterns persist via
`save_pattern`/`load_pattern`. **Try:** swap `cutting_lead` → `graphite_keys`.

### Level 4 — `04_mono_synth.yaml`

```yaml
# Level 4: a mono lead under the realtime contract. One voice, native callback.
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: mono_synth, version: 1.0.0 }

imports: [ "lib:gencalc_dsp" ]

pipelines:
  - name: synth_voice            # local override of the library template
    params:
      osc1_waveform: saw
      osc1_level: 0.8
      osc2_waveform: square
      osc2_level: 0.35
      osc2_detune: 7
      filter_mode: lp2
      filter_cutoff: 3200
      filter_resonance: 0.35
      filter_env_amount: 0.45
      env_attack: 0.005
      env_decay: 0.25
      env_sustain: 0.6
      env_release: 0.18
      master_volume: 0.8

host:
  audio:
    sample_rate: 48000
    block_size: 256
    max_voices: 1                # mono: voice 0 only
    rt_graph: [synth_voice, voice_mixdown, master_out]
  midi: { channel: 0 }

build:
  optimize: O3
  flags: ["-fno-math-errno", "-fno-trapping-math", "-ffp-contract=fast"]
```

**Host (control thread only):**

```python
calc.audio_configure({"sample_rate":48000,"block_size":256,"max_voices":1,
                      "flush_denormals":True})
cutoff = calc.param_slot("filter_cutoff")          # resolve ONCE
audio.set_native_callback(calc.process("rt_graph"), block_size=256, sample_rate=48000)
audio.start()
calc.push_event({"type":"NOTE_ON","slot":0,"note":60,"value":0.9,"frame_offset":0})
calc.push_event({"type":"PARAM","slot":cutoff,"value":5200,"frame_offset":128})
calc.push_event({"type":"NOTE_OFF","slot":0,"note":60,"frame_offset":0})
```

### Level 5 — `05_poly_synth.yaml`

```yaml
# Level 5: full polyphonic pad with voice stealing, mixdown, and the FX rack.
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: poly_synth, version: 1.0.0 }

imports: [ "lib:gencalc_dsp" ]

pipelines:
  - name: synth_voice
    params:
      osc1_waveform: saw
      osc1_level: 0.7
      osc1_detune: -6
      osc2_waveform: saw
      osc2_level: 0.7
      osc2_detune: 6
      filter_mode: lp2
      filter_cutoff: 2400
      filter_resonance: 0.3
      filter_env_amount: 0.25
      env_attack: 0.30
      env_decay: 0.70
      env_sustain: 0.65
      env_release: 1.10
      master_volume: 0.7
  - name: effects_rack
    params:
      chorus_mix: 0.25
      chorus_rate: 0.4
      chorus_depth: 3.0
      reverb_mix: 0.22
      reverb_decay: 2.4
      reverb_size: 1.1
      limiter_ceiling: -1.0

host:
  audio:
    sample_rate: 48000
    block_size: 256
    max_voices: 16
    rt_graph: [synth_voice, voice_mixdown, effects_rack, master_out]
  voice_policy: steal_oldest     # steal_oldest | steal_quietest | none
  midi: { channel: 0 }

build:
  optimize: O3
  flags: ["-fno-math-errno", "-fno-trapping-math", "-ffp-contract=fast"]
```

**Reap between blocks:**

```python
def on_idle_tick():
    for v in calc.idle_voices():                 # ADSR reached idle
        container.update("voice_state", v, {"active": False})
        session.free_voice(v)
```

### Level 6 — `06_drum_sampler.yaml`

```yaml
# Level 6: a drum kit synthesized from the MTL drum engine at init, plus a
# looping WAV bass. Pads are triggered by MIDI note map; no DB on the audio path.
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: drum_sampler, version: 1.0.0 }

imports: [ "lib:gencalc_dsp" ]

host:
  samples:                       # loaded into sample_library at init (control thread)
    - { id: kick,      source: mtl_drum, name: kick }
    - { id: snare,     source: mtl_drum, name: snare }
    - { id: closed_hat,source: mtl_drum, name: hihat }
    - { id: open_hat,  source: mtl_drum, name: open_hat }
    - { id: clap,      source: mtl_drum, name: clap }
    - id: bass_loop
      source: wav
      path: "assets/bass_loop.wav"
      root_note: 36
      loop_mode: forward
      loop_start: 0
      loop_end: 96000
  note_map:                      # MIDI note -> sample_id (host resolves on NOTE_ON)
    36: kick
    38: snare
    42: closed_hat
    46: open_hat
    39: clap
    48: bass_loop
  audio:
    sample_rate: 48000
    block_size: 256
    max_voices: 8
    rt_graph: [sampler_voice, voice_mixdown, master_out]
  render:                        # offline test groove without MIDI hardware
    duration_seconds: 4.0
    events:
      - { at_seconds: 0.0, type: NOTE_ON, note: 36, velocity: 0.95 }
      - { at_seconds: 0.5, type: NOTE_ON, note: 38, velocity: 0.9 }
      - { at_seconds: 1.0, type: NOTE_ON, note: 36, velocity: 0.9 }
      - { at_seconds: 1.5, type: NOTE_ON, note: 38, velocity: 0.9 }
      - { at_seconds: 0.0, type: NOTE_ON, note: 42, velocity: 0.6 }
      - { at_seconds: 0.25, type: NOTE_ON, note: 42, velocity: 0.5 }
      - { at_seconds: 0.5, type: NOTE_ON, note: 42, velocity: 0.6 }
      - { at_seconds: 0.75, type: NOTE_ON, note: 46, velocity: 0.55 }
    export_wav: "out/drum_groove.wav"

build: { optimize: O3 }
```

**Try:** bass loop `loop_mode: pingpong`.

### Level 7 — `07_effects_rack.yaml`

```yaml
# Level 7: process live audio input through the rack; automate the delay mix.
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: live_fx, version: 1.0.0 }

imports: [ "lib:gencalc_dsp" ]

pipelines:
  - name: effects_rack
    params:
      delay_sync: true
      tempo: 120
      delay_div_l: 0.75          # dotted eighth
      delay_div_r: 1.0           # quarter
      delay_feedback: 0.38
      delay_damping: 0.35
      delay_mix: 0.0             # automated below
      reverb_mix: 0.18
      reverb_decay: 2.0
      reverb_predelay: 12
      limiter_ceiling: -1.0
      limiter_release: 120
      limiter_lookahead: 2.0

host:
  audio:
    sample_rate: 48000
    block_size: 256
    input: external              # algo_process_into copies input into mix_bus
    rt_graph: [effects_rack, master_out]
  automation:
    lanes:
      - param_path: delay_mix
        points:
          - { frame: 0,      value: 0.0, curve: linear }
          - { frame: 96000,  value: 0.45, curve: linear }   # 2 s fade-in
          - { frame: 192000, value: 0.45, curve: step }
          - { frame: 288000, value: 0.0, curve: linear }

build:
  optimize: O3
  flags: ["-fno-math-errno", "-fno-trapping-math", "-ffp-contract=fast"]
```

**Host:** `audio.set_native_callback(calc.process_into("rt_graph"), …)`;
control tick pushes `automation.events_for_block(block_index)`.

### Level 8 — `08_gen_application_session.yaml`

```yaml
# Level 8: pads + bass + lead + drums, sequenced, automated, recorded, bounced.
# `host.application` is the manifest gen_application mounts.
apiVersion: genalgo/v1
kind: algorithm
metadata: { name: demo_session, version: 1.0.0 }

imports: [ "lib:gencalc_dsp" ]

host:
  presets:
    load_banks: [electronic, organs, acoustic, hybrid]
    include_drums: true          # adds kick/snare/hihat/... as MTL drum instruments
  samples:
    - { id: kick, source: mtl_drum, name: kick }
    - { id: snare, source: mtl_drum, name: snare }
    - { id: closed_hat, source: mtl_drum, name: hihat }
  note_map: { 36: kick, 38: snare, 42: closed_hat }

  audio:
    sample_rate: 48000
    block_size: 256
    max_voices: 16
    rt_graph: [synth_voice, sampler_voice, voice_mixdown, effects_rack, master_out]

  sequencer:
    bpm: 118
    loop: { start: 0, end: 32 }  # 8 bars
    tracks:
      - instrument: velvet_pad
        gain: 0.65
        notes:
          - { start: 0,  length: 8, pitch: c3,  velocity: 0.7 }
          - { start: 0,  length: 8, pitch: eb3, velocity: 0.6 }
          - { start: 0,  length: 8, pitch: g3,  velocity: 0.6 }
          - { start: 8,  length: 8, pitch: ab2, velocity: 0.7 }
          - { start: 8,  length: 8, pitch: c3,  velocity: 0.6 }
          - { start: 16, length: 8, pitch: f2,  velocity: 0.7 }
          - { start: 16, length: 8, pitch: ab2, velocity: 0.6 }
          - { start: 24, length: 8, pitch: g2,  velocity: 0.7 }
          - { start: 24, length: 8, pitch: b2,  velocity: 0.6 }
      - instrument: focused_sub
        gain: 0.9
        notes:
          - { start: 0,  length: 4, pitch: c2,  velocity: 0.9 }
          - { start: 8,  length: 4, pitch: ab1, velocity: 0.9 }
          - { start: 16, length: 4, pitch: f1,  velocity: 0.9 }
          - { start: 24, length: 4, pitch: g1,  velocity: 0.9 }
      - instrument: cutting_lead
        gain: 0.75
        pan: 0.25
        notes:
          - { start: 4,  length: 1, pitch: g5,  velocity: 0.85 }
          - { start: 5,  length: 1, pitch: eb5, velocity: 0.8 }
          - { start: 6,  length: 2, pitch: c5,  velocity: 0.8 }
          - { start: 20, length: 1, pitch: ab5, velocity: 0.85 }
          - { start: 21, length: 1, pitch: g5,  velocity: 0.8 }
          - { start: 22, length: 2, pitch: f5,  velocity: 0.8 }
      - instrument: kick
        gain: 0.95
        notes: [ { start: 0, length: 0.25, pitch: kick, velocity: 0.95 },
                 { start: 4, length: 0.25, pitch: kick, velocity: 0.9 },
                 { start: 8, length: 0.25, pitch: kick, velocity: 0.95 },
                 { start: 12, length: 0.25, pitch: kick, velocity: 0.9 },
                 { start: 16, length: 0.25, pitch: kick, velocity: 0.95 },
                 { start: 20, length: 0.25, pitch: kick, velocity: 0.9 },
                 { start: 24, length: 0.25, pitch: kick, velocity: 0.95 },
                 { start: 28, length: 0.25, pitch: kick, velocity: 0.9 } ]
      - instrument: snare
        gain: 0.85
        notes: [ { start: 2, length: 0.25, pitch: snare, velocity: 0.9 },
                 { start: 6, length: 0.25, pitch: snare, velocity: 0.9 },
                 { start: 10, length: 0.25, pitch: snare, velocity: 0.9 },
                 { start: 14, length: 0.25, pitch: snare, velocity: 0.9 },
                 { start: 18, length: 0.25, pitch: snare, velocity: 0.9 },
                 { start: 22, length: 0.25, pitch: snare, velocity: 0.9 },
                 { start: 26, length: 0.25, pitch: snare, velocity: 0.9 },
                 { start: 30, length: 0.25, pitch: snare, velocity: 0.9 } ]

  automation:
    lanes:
      - param_path: filter_cutoff
        points:
          - { frame: 0,       value: 1200, curve: linear }
          - { frame: 384000,  value: 6800, curve: linear }   # 8 s open
          - { frame: 768000,  value: 1200, curve: linear }

  record: { enabled: true, capture: render_capture, bars: 8 }
  bounce:
    source: render_capture
    pipeline: offline_render
    params: { render_target_peak: 0.95 }
    export_wav: "out/demo_session.wav"
    bits: 16

  application:                   # gen_application mounts this manifest
    id: com.amatarazzo.genapp.demo_session
    framework: gen_application/v1
    plugin: gencalc_dsp
    mounts:
      ui:
        - { form: synth_patch,   view: panel.synth }
        - { form: sampler_patch, view: panel.pads }
        - { form: effects_patch, view: panel.fx }
      container: { root: "$STATE/apps/demo_session" }
      audio: { device: default }
    capabilities: [midi.in, audio.in, audio.out, automation, record]

build:
  optimize: O3
  flags: ["-fno-math-errno", "-fno-trapping-math", "-ffp-contract=fast"]
```

---

## 8. Embedding in gen_application

```yaml
# app.yaml (gen_application/v1)
apiVersion: gen_application/v1
kind: application
metadata: { name: demo_session }
plugins:
  - id: gencalc_dsp
    spec: gencalc/dsp/examples/08_gen_application_session.yaml
    build: { out: gen/dsp, compile: true }
mounts:
  ui:        # forms become cppux panels automatically
    - { form: synth_patch,   view: panel.synth }
    - { form: effects_patch, view: panel.fx }
  container: { root: "$STATE/apps/demo_session" }
  audio:     { device: default, sample_rate: 48000, block_size: 256 }
```

Runtime responsibilities: (1) `calc.load` + `algo_audio_configure` at startup;
(2) bind each form field to `algo_param_slot`, forward UI edits as `PARAM`
events **and** persist to `patches` (ctrl); (3) register the native callback;
(4) idle-tick voice reaping and sequencer→event pumping. All GenContainer
access stays on the control thread. Any `.ps`/cppux host follows the same
pattern; any C host uses §5 directly; gen_webserver uses offline renders only.

---

## 9. Production operations

**Memory & latency budgets.** Block 256 @ 48 kHz = 5.33 ms; ring 16384 frames ≈
341 ms headroom. Preallocate at configure: per-voice POD state (~200 B),
scratch buses (`max_voices × block × fields × 4 B`), delay lines (max time ×
rate × 4 B per line), sample cache (sum of library PCM). Offline reverb cost is
dominated by the FIR (`reverb_seconds × rate` taps, FFT convolution); cathedral
3 s @ 96 kHz ≈ 288 k taps — bounce on a worker thread.

**Quality policy.** Preview `quality: 2` (1×); performance `quality: 4` (2×);
mastering bounce `quality: 5+` (4×) at 96 kHz, then normalize + TPDF dither.

**Denormals.** Keep `flush_denormals: true` (FTZ/DAZ at configure). Never
`-ffast-math` in RT paths. Feedback DSP (reverb tanks, SVF) relies on IEEE
semantics.

**Determinism & testing.** One `Rng` seed per job ⇒ identical noise, IRs, piano
coupling. A/B against the Python renderer: sine/osc paths should match within
float rounding; filter/resample paths match by design but not bit-exact across
scipy versions — assert RMS difference rather than sample equality (e.g.
< −60 dB for deterministic paths; looser for noise-driven voices). Regression
suite: render levels 1–3 and compare; round-trip `store_bank`/`load_bank` and
`save_pattern`/`load_pattern`; validate every example with
`gen_algo.py validate --strict`.

**Preset lifecycle.** Seed from MTL banks → `store_bank` → edit via forms →
`ParamBinding.push` → snapshot to audio via events. Row schema is the Python
field names; never rename columns without a migration.

**Error policy.** All engine failures throw `MtlError` with a message; catch at
the control-thread boundary, log, and surface to the UI. RT functions return
codes (never throw across `extern "C"`); on `-3` xrun, output is zero-filled —
count xruns and raise ring size or lower block size if persistent.

**Versioning.** Header guard `GENCALC_DSP_HPP`; generator `gen_algo 1.4.1`;
schema `genalgo/v1`. The C ABI is additive-stable; preset row schema is stable;
bump `metadata.version` in specs on parameter changes.

---

## 10. Troubleshooting

| Symptom | Cause / fix |
|---|---|
| `-3` xrun from `algo_process` | ring underrun; raise `ring_buffer_frames` or lower `block_size` |
| faint crackle at silence | denormals; keep `flush_denormals: true`, never `-ffast-math` |
| no sound | gate never on / `voice_state.active` false / `master_volume` 0; check NOTE_ON path |
| notes cut off | polyphony exhausted; set `voice_policy` or raise `max_voices` |
| validator rejects spec | unresolved `${params.*}`, DB call in a stage, same-ring read/write, `float64` in RT |
| build fails on ARM | drop `-march=native`; use `distributable` profile |
| `MtlError: layered engine requires a bank` | set `RenderOptions.bank` / `Sequencer.bank` |
| `MtlError: multisampler/soundfont … hook` | install `hooks().multisampler` / `.soundfont` at init |
| sampler WAV sounds wrong | extensible-float WAV read as PCM; convert or supply `sample_loader` |
| `fft` garbage | input size not a power of two (use `fftconvolve_full`, which pads) |
| `butter` throws | order > 3; cascade sections manually |
| sweep clicks | pass `start_sample` so LFO/curve phase stays continuous across blocks |
| reverb tail truncated | `ambience` output is longer than input; size downstream buffers accordingly |

---

## 11. Appendices

### A. Preset inventory (70 embedded)

- **acoustic (16):** concert_trumpet, solo_violin, studio_vibes, acoustic_piano,
  felt_keys, silver_grand, honey_upright, dusky_trumpet, bright_fanfare,
  willow_violin, amber_cello, reed_viola, cloud_vibes, bell_vibes, nylon_pluck,
  cedar_pluck
- **electronic (16):** velvet_pad, focused_sub, cutting_lead, moving_bass,
  glass_sub, ember_bass, amber_pulse, prism_stab, linen_chord, ion_drive,
  cobalt_fm, orbit_bell, vapor_sweep, graphite_keys, radio_static,
  velvet_sequence
- **organs (16):** jazz_drawbar, rock_drawbar, cathedral_organ, soft_reed_organ,
  smoke_wheel, bright_leslie, soft_drawbar, stone_pipe, peal_organ, reed_chapel,
  pulse_organ, dusty_combo, choir_wheel, glass_stops, low_fundamental,
  rotating_brass
- **hybrid (22):** glass_string, layered_sky, vector_lead, contour_bass,
  grain_halo, metallic_keys, coral_mallet, felt_circuit, brass_mist,
  organ_aurora, hollow_choir, copper_tine, moon_cello, wire_pluck, opal_drawbar,
  reed_shimmer, low_tide, cloud_brass, violet_halo, tungsten_voice, prism_organ,
  granular_lute

`general_midi.mtl` (128) and `synth1_bank.mtl` (~2000) load unchanged via
`Bank::load_file`.

### B. Reverb types

| type | decay const | predelay (s) | IR LP (Hz) | default seconds |
|---|---|---|---|---|
| room | 10 | .005 | 7000 | 0.6 |
| hall | 8 | .015 | 6000 | 1.5 |
| cathedral | 5.5 | .035 | 5000 | 3.0 |
| plate | 7 | .008 | 8000 | 1.8 |
| spring | 9 | .020 | 3500 | 1.2 |
| chamber | 9 | .012 | 6500 | 1.0 |
| ambient | 6.5 | .050 | 4500 | 2.5 |
| shimmer | 5.2 | .060 | 9000 | 3.5 |

### C. Drum durations (base seconds, scaled by `max(0.5, decay/0.12)`, cap 3 s)

kick .75 · snare .4 · clap .3 · hihat .12 · open_hat .6 · tom .55 · cymbal 1.5 ·
ride 1.2 · perc .25 · default .5

### D. MTL grammar quick reference

`instrument NAME [from PARENT]` · `import bank "name"` ·
`type <engine>` · `oscillator <wave> [unison N] [detune D]` ·
`oscillator2 <wave> [level L] [transpose S] [detune D]` ·
`envelope attack T decay T sustain S release T` ·
`filter lowpass|highpass cutoff Fhz [resonance Q]` ·
`lfo rate R target filter.cutoff depth Dhz` (R may be `1/8` etc. at bpm) ·
`distortion none|light|medium|heavy|N` · `delay time T feedback F mix M` ·
`reverb <type> mix M` · `chorus rate R [depth D] [mix M]` ·
`compressor threshold Tdb ratio R [attack T] [release T] [makeup Gdb]` ·
`tube drive D [bias B] [mix M]` · `overdrive drive D [tone Fhz] [mix M]` ·
`equalizer low L mid M high H` ·
`granular size T [density Dhz] [spray T] [pitch S] [mix M]` ·
`layers a b …` / `layer_balance x y …` ·
`hammer|soundboard|pedal|stereo_width V` · `string_detune V` · `program N` ·
`drawbars d1…d9` · `rotary V` · `percussion V` · `vibrato rate Rhz depth D` ·
`root <pitch>` · `sample <path>` · free descriptors (warm, dark, bright, soft,
short, long, punchy, distorted…). Units: `ms`, `s`, `hz`, `db`, fractions.

### E. Synth1 parameter map (`synth1_instrument`)

| idx | meaning | idx | meaning |
|---|---|---|---|
| 0 | OSC1 wave (0–3) | 26 | delay on |
| 3 | OSC2 level /127 | 27 | delay time |
| 13 | filter type (≥64 = HP) | 29 | delay feedback |
| 16 | cutoff (exp 20→20k) | 30 | delay mix |
| 17 | resonance | 31 | chorus on |
| 18 | drive ×8/127 | 33 | chorus depth |
| 44 | unison 1–8 | 34 | chorus rate |
| 45 | detune /1270 | 35 | chorus mix |
| 76 | OSC2 wave (×4/128) | | |

### F. Quality / oversampling

| quality | internal factor | typical use |
|---|---|---|
| 1–2 | 1× | preview, RT graph |
| 3–4 | 2× | performance render |
| 5+ | 4× | mastering bounce |

---

*End of manual. Commit as `gencalc/dsp/MANUAL.md`; the eight YAML blocks in §7
are the canonical examples — extract them verbatim into `examples/` if you want
them as separate files too.*
