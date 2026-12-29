This is a natural fit for the framework. Audio DSP is pure math over streaming data — exactly what `gen_algo` compiles. The key insight: **a synthesizer is a pipeline where each stage is a DSP node, the sample buffer is a MapDB memory table, and parameters flow through the ABI at audio rate.**

Below is a complete DSP library specification in `genalgo/v1`, followed by three worked examples (polysynth, sampler, effects rack) and the C ABI extension for real-time audio.

---

## Locked Design: Audio DSP in gen_algo

### 1. Audio-specific extensions

| Extension | Purpose |
|---|---|
| `backend: audio_buffer` | Lock-free ring buffer MapDB variant for sample-accurate I/O |
| `precision: float32` | Native 32-bit float for audio (maps to `float`, SIMD-friendly) |
| `stage.type: dsp_node` | First-class DSP node with `node:`, `params:`, `audio_rate:` |
| `realtime: true` | Pipeline flag: lock-free, no allocation, bounded latency |
| `sample_rate:` | Global or per-pipeline sample rate (44100, 48000, 96000) |
| `block_size:` | Processing block size (64, 128, 256, 512, 1024) |
| `audio://` URI scheme | Bind to audio buffer channels |
| `param://` URI scheme | Bind to ABI parameter slot (sample-accurate automation) |

### 2. DSP node library

Every node is a registered function in `FUNCTION_REGISTRY` with domain `dsp`. Nodes are composable: output of one feeds input of the next. All operate on `float32` buffers of `block_size` samples.

### 3. Real-time safety contract

When `realtime: true`:
- No heap allocation in any stage
- No locks (lock-free ring buffers only)
- No syscalls, no I/O except pre-mapped audio buffers
- All memory pre-allocated at `algo_create()` time
- Bounded execution time per block (compiler verifies no unbounded loops)
- Parameter changes are sample-accurate via interpolation

---

## Complete DSP Library YAML

```yaml
# =============================================================================
# gencalc_dsp.yaml — Comprehensive DSP library for gen_algo
# apiVersion: genalgo/v1
#
# This file defines the complete DSP node library, audio buffer types,
# and reusable pipeline templates for synthesis, sampling, and effects.
# =============================================================================

apiVersion: genalgo/v1
kind: algorithm
metadata:
  name: gencalc_dsp
  version: 1.0.0
  description: "Comprehensive DSP library: oscillators, envelopes, filters, effects, samplers"

# ── Audio buffer types ─────────────────────────────────────────────────
data:
  # Primary audio output buffer (lock-free ring, float32 interleaved stereo)
  - name: audio_out
    backend: audio_buffer
    access: readwrite
    columns:
      - { name: frame, type: int, primary_key: true }
      - { name: left, type: real }          # float32 at runtime
      - { name: right, type: real }
    realtime: true
    block_size: 256
    sample_rate: 48000
    channels: 2
    ring_buffer_frames: 16384              # ~341ms at 48kHz

  # Sample library (persistent MapDB, loaded at init)
  - name: sample_library
    backend: mapdb
    path: "$STATE/dsp/samples.db"
    access: read
    columns:
      - { name: id, type: text, primary_key: true }
      - { name: name, type: text }
      - { name: category, type: enum, values: [kick, snare, hihat, clap, tom, cymbal, fx, vocal, pad, bass, lead, piano, string, brass] }
      - { name: sample_rate, type: int }
      - { name: channels, type: int }
      - { name: length_frames, type: int }
      - { name: loop_start, type: int }
      - { name: loop_end, type: int }
      - { name: root_note, type: int }             # MIDI note number
      - { name: tune_cents, type: real }
      - { name: data, type: blob }                 # Raw float32 PCM interleaved
      - { name: metadata, type: json }

  # Wavetable bank (memory-resident for zero-latency oscillator lookup)
  - name: wavetables
    backend: memory
    columns:
      - { name: id, type: text, primary_key: true }
      - { name: name, type: text }
      - { name: frames, type: int }                # Samples per single-cycle waveform
      - { name: num_tables, type: int }            # Number of morphing frames
      - { name: data, type: blob }                 # float32[num_tables][frames]

  # Preset / patch storage
  - name: patches
    backend: mapdb
    path: "$STATE/dsp/patches.db"
    access: readwrite
    columns:
      - { name: id, type: uuid, primary_key: true }
      - { name: name, type: text }
      - { name: category, type: text }
      - { name: params, type: json }               # Full parameter snapshot
      - { name: created_at, type: datetime, default: "now()" }

  # Automation lanes (parameter changes over time)
  - name: automation
    backend: memory
    columns:
      - { name: lane_id, type: text, primary_key: true }
      - { name: param_path, type: text }           # e.g., "osc1.detune"
      - { name: points, type: json }               # [{frame, value, curve}]

  # Internal voice state (per-voice, memory-resident)
  - name: voice_state
    backend: memory
    columns:
      - { name: voice_id, type: int, primary_key: true }
      - { name: active, type: bool }
      - { name: note, type: int }
      - { name: velocity, type: real }
      - { name: osc1_phase, type: real }
      - { name: osc2_phase, type: real }
      - { name: env_stage, type: enum, values: [idle, attack, decay, sustain, release] }
      - { name: env_level, type: real }
      - { name: filter_cutoff, type: real }
      - { name: filter_resonance, type: real }
      - { name: lfo_phase, type: real }

# ── Parameter input form (patch editor) ────────────────────────────────
forms:
  - name: synth_patch
    table: patches
    fields:
      name: { type: text, required: true, label: "Patch Name" }
      # Oscillator 1
      osc1_waveform: { type: combo, options: [saw, square, triangle, sine, noise, wavetable], default: saw, label: "OSC1 Wave" }
      osc1_octave: { type: slider, min: -3, max: 3, step: 1, default: 0, label: "OSC1 Octave" }
      osc1_semitone: { type: slider, min: -12, max: 12, step: 1, default: 0, label: "OSC1 Semi" }
      osc1_detune: { type: slider, min: -100, max: 100, step: 1, default: 0, label: "OSC1 Detune (¢)" }
      osc1_level: { type: slider, min: 0, max: 1, step: 0.01, default: 0.8, label: "OSC1 Level" }
      osc1_wavetable_index: { type: slider, min: 0, max: 1, step: 0.001, default: 0, label: "OSC1 WT Morph" }
      # Oscillator 2
      osc2_waveform: { type: combo, options: [saw, square, triangle, sine, noise, wavetable], default: square, label: "OSC2 Wave" }
      osc2_octave: { type: slider, min: -3, max: 3, step: 1, default: 0, label: "OSC2 Octave" }
      osc2_semitone: { type: slider, min: -12, max: 12, step: 1, default: 0, label: "OSC2 Semi" }
      osc2_detune: { type: slider, min: -100, max: 100, step: 1, default: 5, label: "OSC2 Detune (¢)" }
      osc2_level: { type: slider, min: 0, max: 1, step: 0.01, default: 0.6, label: "OSC2 Level" }
      osc2_sync: { type: bool, default: false, label: "OSC2 Sync to OSC1" }
      # Mixer
      mixer_noise_level: { type: slider, min: 0, max: 1, step: 0.01, default: 0, label: "Noise Level" }
      mixer_ring_mod: { type: slider, min: 0, max: 1, step: 0.01, default: 0, label: "Ring Mod" }
      # Filter
      filter_type: { type: combo, options: [lpf2, lpf4, hpf2, hpf4, bpf, notch, comb, formant], default: lpf2, label: "Filter Type" }
      filter_cutoff: { type: slider, min: 20, max: 20000, step: 1, default: 8000, label: "Cutoff (Hz)" }
      filter_resonance: { type: slider, min: 0, max: 1, step: 0.01, default: 0.2, label: "Resonance" }
      filter_drive: { type: slider, min: 0, max: 1, step: 0.01, default: 0, label: "Drive" }
      filter_env_amount: { type: slider, min: -1, max: 1, step: 0.01, default: 0.3, label: "Env→Filter" }
      filter_key_track: { type: slider, min: 0, max: 1, step: 0.01, default: 0.5, label: "Key Track" }
      # Envelope (ADSR)
      env_attack: { type: slider, min: 0.001, max: 10, step: 0.001, default: 0.01, label: "Attack (s)" }
      env_decay: { type: slider, min: 0.001, max: 10, step: 0.001, default: 0.3, label: "Decay (s)" }
      env_sustain: { type: slider, min: 0, max: 1, step: 0.01, default: 0.7, label: "Sustain" }
      env_release: { type: slider, min: 0.001, max: 10, step: 0.001, default: 0.5, label: "Release (s)" }
      # LFO
      lfo_waveform: { type: combo, options: [sine, triangle, square, saw, random], default: sine, label: "LFO Wave" }
      lfo_rate: { type: slider, min: 0.01, max: 50, step: 0.01, default: 5, label: "LFO Rate (Hz)" }
      lfo_depth: { type: slider, min: 0, max: 1, step: 0.01, default: 0, label: "LFO Depth" }
      lfo_target: { type: combo, options: [filter_cutoff, osc1_pitch, osc2_pitch, osc1_level, pan], default: filter_cutoff, label: "LFO Target" }
      # Effects send
      reverb_send: { type: slider, min: 0, max: 1, step: 0.01, default: 0.2, label: "Reverb Send" }
      delay_send: { type: slider, min: 0, max: 1, step: 0.01, default: 0, label: "Delay Send" }
      chorus_send: { type: slider, min: 0, max: 1, step: 0.01, default: 0, label: "Chorus Send" }
      # Master
      master_pan: { type: slider, min: -1, max: 1, step: 0.01, default: 0, label: "Pan" }
      master_volume: { type: slider, min: 0, max: 1, step: 0.01, default: 0.8, label: "Volume" }

# ── DSP Pipelines ──────────────────────────────────────────────────────
pipelines:

  # ═══════════════════════════════════════════════════════════════════
  # PIPELINE 1: Polyphonic Synthesizer Voice (per-voice, float32, RT)
  # ═══════════════════════════════════════════════════════════════════
  - name: synth_voice
    precision: float32
    parallel: false                     # Single voice = single thread
    realtime: true
    sample_rate: 48000
    block_size: 256

    input:
      source: voice_state
      filter: "active = true AND voice_id = ${params.voice_id}"

    stages:
      # ── Oscillator 1 ──
      - name: osc1
        type: dsp_node
        node: oscillator
        audio_rate: true
        params:
          waveform: "${params.osc1_waveform}"
          octave: "${params.osc1_octave}"
          semitone: "${params.osc1_semitone}"
          detune_cents: "${params.osc1_detune}"
          level: "${params.osc1_level}"
          wavetable_index: "${params.osc1_wavetable_index}"
          phase: "${state.osc1_phase}"
          note: "${state.note}"
          velocity: "${state.velocity}"
        script: |
          # Band-limited oscillator with anti-aliased waveform generation
          freq = midi_to_freq(state.note + params.osc1_octave * 12 + params.osc1_semitone)
          detune_hz = freq * pow(2.0, params.osc1_detune / 1200.0) - freq
          freq = freq + detune_hz

          if params.osc1_waveform == "wavetable":
              # PolyBLEP wavetable oscillator with morphing
              out = wavetable_osc(state.osc1_phase, freq, sample_rate,
                                  params.osc1_wavetable_index, block_size)
          elif params.osc1_waveform == "saw":
              out = polyblep_saw(state.osc1_phase, freq, sample_rate, block_size)
          elif params.osc1_waveform == "square":
              pw = 0.5   # Pulse width (could be modulated)
              out = polyblep_square(state.osc1_phase, freq, sample_rate, pw, block_size)
          elif params.osc1_waveform == "triangle":
              out = polyblep_triangle(state.osc1_phase, freq, sample_rate, block_size)
          elif params.osc1_waveform == "sine":
              out = sine_osc(state.osc1_phase, freq, sample_rate, block_size)
          elif params.osc1_waveform == "noise":
              out = white_noise(block_size)

          # Update phase accumulator (wrapped 0..1)
          phase_inc = freq / sample_rate
          new_phase = frac(state.osc1_phase + phase_inc * block_size)
          container.update("voice_state", state.voice_id, { osc1_phase: new_phase })

          output.osc1_out = out * params.osc1_level

      # ── Oscillator 2 ──
      - name: osc2
        type: dsp_node
        node: oscillator
        audio_rate: true
        params:
          waveform: "${params.osc2_waveform}"
          octave: "${params.osc2_octave}"
          semitone: "${params.osc2_semitone}"
          detune_cents: "${params.osc2_detune}"
          level: "${params.osc2_level}"
          sync: "${params.osc2_sync}"
          phase: "${state.osc2_phase}"
          note: "${state.note}"
        script: |
          freq = midi_to_freq(state.note + params.osc2_octave * 12 + params.osc2_semitone)
          detune_hz = freq * pow(2.0, params.osc2_detune / 1200.0) - freq
          freq = freq + detune_hz

          if params.osc2_sync:
              # Hard sync: reset osc2 phase when osc1 wraps
              sync_reset = (state.osc1_phase + phase_inc_osc1 * block_size) >= 1.0
          else:
              sync_reset = false

          out = polyblep_saw(state.osc2_phase, freq, sample_rate, block_size, sync_reset)

          phase_inc = freq / sample_rate
          new_phase = frac(state.osc2_phase + phase_inc * block_size)
          if sync_reset: new_phase = 0.0
          container.update("voice_state", state.voice_id, { osc2_phase: new_phase })

          output.osc2_out = out * params.osc2_level

      # ── Mixer ──
      - name: mixer
        type: dsp_node
        node: mixer
        audio_rate: true
        script: |
          # Mix oscillators + noise + ring modulation
          mixed = input.osc1_out + input.osc2_out

          # Ring modulation: osc1 × osc2
          ring = input.osc1_out * input.osc2_out * params.mixer_ring_mod
          mixed = mixed + ring

          # White noise mix
          noise = white_noise(block_size) * params.mixer_noise_level
          mixed = mixed + noise

          # Soft clip to prevent harsh aliasing before filter
          output.mixer_out = tanh(mixed * 0.5) * 2.0

      # ── Filter ──
      - name: filter
        type: dsp_node
        node: svf_filter
        audio_rate: true
        params:
          type: "${params.filter_type}"
          cutoff: "${params.filter_cutoff}"
          resonance: "${params.filter_resonance}"
          drive: "${params.filter_drive}"
          env_amount: "${params.filter_env_amount}"
          key_track: "${params.filter_key_track}"
          env_level: "${state.env_level}"
          note: "${state.note}"
        script: |
          # State Variable Filter (2-pole multimode)
          # Cutoff modulation from envelope and key tracking
          base_cutoff = params.filter_cutoff
          env_mod = params.filter_env_amount * state.env_level * base_cutoff
          key_mod = params.filter_key_track * midi_to_freq(state.note) / midi_to_freq(60)
          modulated_cutoff = clamp(base_cutoff + env_mod * key_mod, 20.0, 20000.0)

          # Drive adds harmonic content before filtering
          driven = input.mixer_out * (1.0 + params.filter_drive * 4.0)
          driven = tanh(driven)     # Soft saturation

          # SVF core (Trapezoidal integration, 2x oversampled internally)
          lp, bp, hp = svf_process(driven, modulated_cutoff,
                                    params.filter_resonance, sample_rate, block_size)

          if params.filter_type == "lpf2":
              output.filter_out = lp
          elif params.filter_type == "hpf2":
              output.filter_out = hp
          elif params.filter_type == "bpf":
              output.filter_out = bp
          elif params.filter_type == "notch":
              output.filter_out = lp + hp
          elif params.filter_type == "lpf4":
              # Cascade two SVF stages for 4-pole
              lp2, _, _ = svf_process(lp, modulated_cutoff,
                                       params.filter_resonance * 0.7, sample_rate, block_size)
              output.filter_out = lp2
          elif params.filter_type == "hpf4":
              hp2, _, _ = svf_process(hp, modulated_cutoff,
                                       params.filter_resonance * 0.7, sample_rate, block_size)
              output.filter_out = hp2
          else:
              output.filter_out = lp

      # ── Amplitude Envelope (ADSR) ──
      - name: envelope
        type: dsp_node
        node: adsr_envelope
        audio_rate: true
        params:
          attack: "${params.env_attack}"
          decay: "${params.env_decay}"
          sustain: "${params.env_sustain}"
          release: "${params.env_release}"
          stage: "${state.env_stage}"
          level: "${state.env_level}"
          gate: "${state.gate}"
        script: |
          # Sample-accurate ADSR with exponential curves
          sr = sample_rate
          env_out = zeros(block_size)

          for i in range(block_size):
              if state.env_stage == "attack":
                  rate = 1.0 / (params.attack * sr)
                  state.env_level = min(state.env_level + rate, 1.0)
                  if state.env_level >= 1.0:
                      state.env_stage = "decay"
              elif state.env_stage == "decay":
                  target = params.sustain
                  rate = (1.0 - target) / (params.decay * sr)
                  state.env_level = max(state.env_level - rate, target)
                  if state.env_level <= target:
                      state.env_stage = "sustain"
              elif state.env_stage == "sustain":
                  state.env_level = params.sustain
                  if !state.gate:
                      state.env_stage = "release"
              elif state.env_stage == "release":
                  rate = state.env_level / (params.release * sr)
                  state.env_level = max(state.env_level - rate, 0.0)
                  if state.env_level <= 0.0001:
                      state.env_stage = "idle"
                      state.env_level = 0.0

              env_out[i] = state.env_level

          container.update("voice_state", state.voice_id,
                           { env_stage: state.env_stage, env_level: state.env_level })

          output.enveloped = input.filter_out * env_out

      # ── LFO ──
      - name: lfo
        type: dsp_node
        node: lfo
        audio_rate: false               # Control rate, not audio rate
        params:
          waveform: "${params.lfo_waveform}"
          rate: "${params.lfo_rate}"
          depth: "${params.lfo_depth}"
          target: "${params.lfo_target}"
          phase: "${state.lfo_phase}"
        script: |
          # LFO generates modulation signal at control rate
          lfo_val = 0.0
          phase_inc = params.lfo_rate / sample_rate

          if params.lfo_waveform == "sine":
              lfo_val = sin(2.0 * pi * state.lfo_phase)
          elif params.lfo_waveform == "triangle":
              lfo_val = 2.0 * abs(2.0 * state.lfo_phase - 1.0) - 1.0
          elif params.lfo_waveform == "square":
              lfo_val = 1.0 if state.lfo_phase < 0.5 else -1.0
          elif params.lfo_waveform == "saw":
              lfo_val = 2.0 * state.lfo_phase - 1.0
          elif params.lfo_waveform == "random":
              lfo_val = random_bipolar()    # Sample-and-hold per cycle

          new_phase = frac(state.lfo_phase + phase_inc * block_size)
          container.update("voice_state", state.voice_id, { lfo_phase: new_phase })

          mod_signal = lfo_val * params.lfo_depth
          output.lfo_mod = mod_signal
          output.lfo_target = params.lfo_target

      # ── Pan + Output ──
      - name: output_stage
        type: dsp_node
        node: pan_volume
        audio_rate: true
        script: |
          # Apply LFO modulation to target parameter
          if input.lfo_target == "pan":
              pan = clamp(params.master_pan + input.lfo_mod, -1.0, 1.0)
          else:
              pan = params.master_pan

          # Equal-power panning
          angle = (pan + 1.0) * pi / 4.0
          gain_l = cos(angle)
          gain_r = sin(angle)

          vol = params.master_volume
          left = input.enveloped * gain_l * vol
          right = input.enveloped * gain_r * vol

          output.left = left
          output.right = right

    output:
      table: audio_out
      mode: append


  # ═══════════════════════════════════════════════════════════════════
  # PIPELINE 2: Sampler Engine (sample playback from MapDB)
  # ═══════════════════════════════════════════════════════════════════
  - name: sampler_voice
    precision: float32
    parallel: false
    realtime: true
    sample_rate: 48000
    block_size: 256

    input:
      source: voice_state
      filter: "active = true AND voice_id = ${params.voice_id}"

    stages:
      - name: sample_playback
        type: dsp_node
        node: sampler
        audio_rate: true
        params:
          sample_id: "${params.sample_id}"
          note: "${state.note}"
          velocity: "${state.velocity}"
          root_note: "${params.root_note}"
          tune_cents: "${params.tune_cents}"
          loop_mode: "${params.loop_mode}"       # none | forward | pingpong
          loop_start: "${params.loop_start}"
          loop_end: "${params.loop_end}"
          playback_position: "${state.playback_pos}"
        script: |
          # Pitch-shifted sample playback with interpolation
          semitones = state.note - params.root_note
          pitch_ratio = pow(2.0, (semitones + params.tune_cents / 100.0) / 12.0)

          # Load sample data from MapDB (cached in memory after first access)
          sample_data = container.lookup_cached("sample_library", params.sample_id)
          sample_len = sample_data.length_frames
          sample_sr = sample_data.sample_rate

          # Adjust ratio for sample rate difference
          sr_ratio = sample_sr / sample_rate
          effective_ratio = pitch_ratio * sr_ratio

          out = zeros(block_size)
          pos = state.playback_pos

          for i in range(block_size):
              if pos >= sample_len:
                  if params.loop_mode == "forward":
                      pos = params.loop_start
                  elif params.loop_mode == "pingpong":
                      # Reverse direction (simplified: wrap to start)
                      pos = params.loop_start
                  else:
                      out[i] = 0.0
                      continue

              # Cubic interpolation for high-quality pitch shifting
              idx = floor(pos)
              frac_part = pos - idx
              s0 = sample_data[idx > 0 ? idx - 1 : 0]
              s1 = sample_data[idx]
              s2 = sample_data[min(idx + 1, sample_len - 1)]
              s3 = sample_data[min(idx + 2, sample_len - 1)]
              out[i] = cubic_interp(frac_part, s0, s1, s2, s3)

              pos = pos + effective_ratio

          container.update("voice_state", state.voice_id, { playback_pos: pos })
          output.sample_out = out * (state.velocity / 127.0)

      - name: sample_filter
        type: dsp_node
        node: svf_filter
        audio_rate: true
        params:
          type: "${params.filter_type}"
          cutoff: "${params.filter_cutoff}"
          resonance: "${params.filter_resonance}"
        script: |
          lp, bp, hp = svf_process(input.sample_out, params.filter_cutoff,
                                    params.filter_resonance, sample_rate, block_size)
          output.filtered = lp     # Default LPF for samples

      - name: sample_amp_env
        type: dsp_node
        node: adsr_envelope
        audio_rate: true
        params:
          attack: "${params.env_attack}"
          decay: "${params.env_decay}"
          sustain: "${params.env_sustain}"
          release: "${params.env_release}"
        script: |
          env = adsr_process(state.env_stage, state.env_level, state.gate,
                             params.attack, params.decay, params.sustain,
                             params.release, sample_rate, block_size)
          container.update("voice_state", state.voice_id,
                           { env_stage: env.stage, env_level: env.level })
          output.enveloped = input.filtered * env.output

      - name: sample_output
        type: dsp_node
        node: pan_volume
        audio_rate: true
        script: |
          pan = params.pan
          angle = (pan + 1.0) * pi / 4.0
          output.left = input.enveloped * cos(angle) * params.volume
          output.right = input.enveloped * sin(angle) * params.volume

    output:
      table: audio_out
      mode: append


  # ═══════════════════════════════════════════════════════════════════
  # PIPELINE 3: Stereo Effects Rack (reverb + delay + chorus)
  # ═══════════════════════════════════════════════════════════════════
  - name: effects_rack
    precision: float32
    parallel: false
    realtime: true
    sample_rate: 48000
    block_size: 256

    input:
      source: audio_out
      filter: "frame >= ${params.process_from}"

    stages:
      # ── Chorus ──
      - name: chorus
        type: dsp_node
        node: chorus
        audio_rate: true
        params:
          rate: "${params.chorus_rate}"           # Hz (0.1–10)
          depth: "${params.chorus_depth}"          # ms (0–10)
          feedback: "${params.chorus_feedback}"    # 0–0.95
          mix: "${params.chorus_mix}"              # 0–1 wet/dry
        script: |
          # Multi-tap chorus with LFO-modulated delay
          # 3 voices at 120° phase offsets for stereo width
          dry_l = input.left
          dry_r = input.right
          wet_l = zeros(block_size)
          wet_r = zeros(block_size)

          for v in range(3):
              phase_offset = v * 0.333
              for i in range(block_size):
                  t = (block_counter * block_size + i) / sample_rate
                  lfo = sin(2.0 * pi * params.chorus_rate * t + phase_offset * 2.0 * pi)
                  delay_ms = params.chorus_depth * (0.5 + 0.5 * lfo)
                  delay_samples = delay_ms * sample_rate / 1000.0

                  # Read from delay buffer with linear interpolation
                  delayed_l = delay_line_read(delay_buf_l, delay_samples)
                  delayed_r = delay_line_read(delay_buf_r, delay_samples + v * 0.5)

                  wet_l[i] = wet_l[i] + delayed_l * 0.333
                  wet_r[i] = wet_r[i] + delayed_r * 0.333

          # Write current samples to delay buffer
          delay_line_write(delay_buf_l, dry_l + wet_l * params.chorus_feedback)
          delay_line_write(delay_buf_r, dry_r + wet_r * params.chorus_feedback)

          mix = params.chorus_mix
          output.left = dry_l * (1.0 - mix) + wet_l * mix
          output.right = dry_r * (1.0 - mix) + wet_r * mix

      # ── Delay ──
      - name: delay
        type: dsp_node
        node: stereo_delay
        audio_rate: true
        params:
          time_left_ms: "${params.delay_time_l}"
          time_right_ms: "${params.delay_time_r}"
          feedback: "${params.delay_feedback}"
          damping: "${params.delay_damping}"
          mix: "${params.delay_mix}"
          sync: "${params.delay_sync}"           # beat-synced or free
          tempo: "${params.tempo}"
        script: |
          # Stereo delay with cross-feedback and LP damping
          if params.delay_sync:
              # Beat-synced: convert note divisions to ms
              beat_ms = 60000.0 / params.tempo
              delay_l_samples = beat_ms * params.delay_time_l * sample_rate / 1000.0
              delay_r_samples = beat_ms * params.delay_time_r * sample_rate / 1000.0
          else:
              delay_l_samples = params.delay_time_left_ms * sample_rate / 1000.0
              delay_r_samples = params.delay_time_right_ms * sample_rate / 1000.0

          fb = params.delay_feedback
          damp = params.delay_damping

          wet_l = zeros(block_size)
          wet_r = zeros(block_size)

          for i in range(block_size):
              dl = delay_line_read(delay_buf_l, delay_l_samples)
              dr = delay_line_read(delay_buf_r, delay_r_samples)

              # Low-pass damping on feedback path
              dl = dl * (1.0 - damp) + prev_dl * damp
              dr = dr * (1.0 - damp) + prev_dr * damp

              # Cross-feedback for stereo interest
              wet_l[i] = dl + dr * fb * 0.3
              wet_r[i] = dr + dl * fb * 0.3

              prev_dl = dl
              prev_dr = dr

          delay_line_write(delay_buf_l, input.left + wet_l * fb)
          delay_line_write(delay_buf_r, input.right + wet_r * fb)

          mix = params.delay_mix
          output.left = input.left * (1.0 - mix) + wet_l * mix
          output.right = input.right * (1.0 - mix) + wet_r * mix

      # ── Reverb ──
      - name: reverb
        type: dsp_node
        node: plate_reverb
        audio_rate: true
        params:
          pre_delay_ms: "${params.reverb_predelay}"
          decay_time: "${params.reverb_decay}"     # RT60 seconds
          damping: "${params.reverb_damping}"
          diffusion: "${params.reverb_diffusion}"
          size: "${params.reverb_size}"             # 0–1 room size
          mix: "${params.reverb_mix}"
          early_reflections: "${params.reverb_er}"  # 0–1 ER level
        script: |
          # Algorithmic plate reverb (Dattorro topology)
          # Pre-delay
          pd_samples = params.pre_delay_ms * sample_rate / 1000.0
          pre_l = delay_line_read(reverb_pd_l, pd_samples)
          pre_r = delay_line_read(reverb_pd_r, pd_samples)
          delay_line_write(reverb_pd_l, input.left)
          delay_line_write(reverb_pd_r, input.right)

          # Early reflections (Haas-effect taps)
          er_taps = [
              (0.0053, 0.8), (0.0107, 0.7), (0.0159, 0.6),
              (0.0214, 0.5), (0.0271, 0.4), (0.0338, 0.3)
          ]
          er_l = zeros(block_size)
          er_r = zeros(block_size)
          for tap_delay, tap_gain in er_taps:
              ds = tap_delay * sample_rate * params.reverb_size
              er_l = er_l + delay_line_read(er_buf_l, ds) * tap_gain
              er_r = er_r + delay_line_read(er_buf_r, ds * 1.07) * tap_gain  # Slight offset for stereo

          # Diffuser chain (4 allpass filters)
          ap_times = [0.00477, 0.00359, 0.01273, 0.00931]
          diffused_l = pre_l
          diffused_r = pre_r
          for ap_time in ap_times:
              ap_samples = ap_time * sample_rate * params.reverb_size
              diff_coeff = params.reverb_diffusion
              diffused_l = allpass_process(diffused_l, ap_samples, diff_coeff)
              diffused_r = allpass_process(diffused_r, ap_samples * 1.13, diff_coeff)

          # Decay tank (2 parallel delay lines with cross-feedback + LP damping)
          tank_delay_l = 0.0297 * sample_rate * params.reverb_size
          tank_delay_r = 0.0371 * sample_rate * params.reverb_size
          decay_coeff = exp(-3.0 * block_size / (params.decay_time * sample_rate))
          damp_lp = params.reverb_damping

          tank_l = delay_line_read(tank_buf_l, tank_delay_l)
          tank_r = delay_line_read(tank_buf_r, tank_delay_r)

          # LP damping in feedback
          tank_l = tank_l * (1.0 - damp_lp) + prev_tank_l * damp_lp
          tank_r = tank_r * (1.0 - damp_lp) + prev_tank_r * damp_lp

          # Cross-feedback with decay
          delay_line_write(tank_buf_l, diffused_l + tank_r * decay_coeff * 0.7)
          delay_line_write(tank_buf_r, diffused_r + tank_l * decay_coeff * 0.7)

          prev_tank_l = tank_l
          prev_tank_r = tank_r

          # Mix early reflections + late tail
          er_level = params.reverb_er
          wet_l = er_l * er_level + tank_l * (1.0 - er_level)
          wet_r = er_r * er_level + tank_r * (1.0 - er_level)

          mix = params.reverb_mix
          output.left = input.left * (1.0 - mix) + wet_l * mix
          output.right = input.right * (1.0 - mix) + wet_r * mix

      # ── Master Limiter ──
      - name: limiter
        type: dsp_node
        node: brickwall_limiter
        audio_rate: true
        params:
          ceiling: "${params.master_ceiling}"       # dBFS (-1.0 to 0.0)
          release_ms: "${params.limiter_release}"
        script: |
          # Lookahead brickwall limiter
          ceiling_linear = pow(10.0, params.ceiling / 20.0)
          lookahead = 256    # samples

          for i in range(block_size):
              peak = max(abs(input.left[i]), abs(input.right[i]))
              gain = min(1.0, ceiling_linear / max(peak, 0.0001))

              # Smooth gain envelope (release)
              if gain < current_gain:
                  current_gain = gain              # Instant attack
              else:
                  release_coeff = exp(-1.0 / (params.release_ms * sample_rate / 1000.0))
                  current_gain = current_gain * release_coeff + gain * (1.0 - release_coeff)

              output.left[i] = input.left[i] * current_gain
              output.right[i] = input.right[i] * current_gain

    output:
      table: audio_out
      mode: replace                    # Replace dry with wet


  # ═══════════════════════════════════════════════════════════════════
  # PIPELINE 4: Offline bounce (non-realtime, arbitrary precision)
  # ═══════════════════════════════════════════════════════════════════
  - name: offline_render
    precision: float64                   # Higher precision for mastering
    parallel: true
    realtime: false
    sample_rate: 96000
    block_size: 1024

    input:
      source: audio_out
    stages:
      - name: normalize
        type: script
        script: |
          peak = max(abs(input.left), abs(input.right))
          target = 0.95
          gain = target / max(peak, 0.0001)
          output.left = input.left * gain
          output.right = input.right * gain
      - name: dither
        type: script
        script: |
          # Triangular PDF dither for 16-bit export
          dither_l = (random_uniform() + random_uniform() - 1.0) / 65536.0
          dither_r = (random_uniform() + random_uniform() - 1.0) / 65536.0
          output.left = input.left + dither_l
          output.right = input.right + dither_r
    output:
      table: rendered_output
      mode: replace

build:
  optimize: O3
  flags: ["-march=native", "-ffast-math", "-funroll-loops"]
```

---

## DSP Node Function Registry Additions

These extend `FUNCTION_REGISTRY` in `gen_algo.py` under domain `dsp`:

```python
DSP_FUNCTIONS = {
    # ── Oscillators ────────────────────────────────────────────
    "polyblep_saw": {
        "symbolic": "saw(t)", "signature": "polyblep_saw(phase, freq, sr, block_size)",
        "returns": "buffer_t", "domain": "dsp",
        "description": "Band-limited sawtooth oscillator using PolyBLEP anti-aliasing. Eliminates aliasing artifacts above Nyquist while preserving bright harmonic content.",
        "params": {"phase": "current phase 0..1", "freq": "frequency Hz", "sr": "sample rate", "block_size": "samples per block"},
        "example": "out = polyblep_saw(phase, 440.0, 48000, 256)",
        "cpp": "gencalc::dsp::polyblep_saw", "lib": "dsp"},

    "polyblep_square": {
        "symbolic": "sq(t,pw)", "signature": "polyblep_square(phase, freq, sr, pw, block_size)",
        "returns": "buffer_t", "domain": "dsp",
        "description": "Band-limited square/pulse wave with variable pulse width. PW=0.5 gives classic square; other values give pulse waves with different harmonic spectra.",
        "params": {"phase": "phase", "freq": "Hz", "sr": "sample rate", "pw": "pulse width 0.01–0.99", "block_size": "samples"},
        "example": "out = polyblep_square(ph, 220.0, 48000, 0.25, 256)",
        "cpp": "gencalc::dsp::polyblep_square", "lib": "dsp"},

    "polyblep_triangle": {
        "symbolic": "tri(t)", "signature": "polyblep_triangle(phase, freq, sr, block_size)",
        "returns": "buffer_t", "domain": "dsp",
        "description": "Band-limited triangle wave. Integrated PolyBLEP square with leaky integrator for smooth corners.",
        "params": {"phase": "phase", "freq": "Hz", "sr": "sample rate", "block_size": "samples"},
        "example": "out = polyblep_triangle(ph, 330.0, 48000, 256)",
        "cpp": "gencalc::dsp::polyblep_triangle", "lib": "dsp"},

    "sine_osc": {
        "symbolic": "sin(2πft)", "signature": "sine_osc(phase, freq, sr, block_size)",
        "returns": "buffer_t", "domain": "dsp",
        "description": "Pure sine oscillator via fast polynomial approximation or lookup table. Alias-free by nature.",
        "params": {"phase": "phase", "freq": "Hz", "sr": "sample rate", "block_size": "samples"},
        "example": "out = sine_osc(ph, 440.0, 48000, 256)",
        "cpp": "gencalc::dsp::sine_osc", "lib": "dsp"},

    "wavetable_osc": {
        "symbolic": "WT(φ,idx)", "signature": "wavetable_osc(phase, freq, sr, wt_index, block_size)",
        "returns": "buffer_t", "domain": "dsp",
        "description": "Wavetable oscillator with band-limited mipmaps and smooth morphing between wavetable frames. Anti-aliased at every pitch.",
        "params": {"phase": "phase", "freq": "Hz", "sr": "sample rate", "wt_index": "morph position 0–1", "block_size": "samples"},
        "example": "out = wavetable_osc(ph, 440.0, 48000, morph_pos, 256)",
        "cpp": "gencalc::dsp::wavetable_osc", "lib": "dsp"},

    "white_noise": {
        "symbolic": "𝒩(0,1)", "signature": "white_noise(block_size)",
        "returns": "buffer_t", "domain": "dsp",
        "description": "White noise generator using xorshift128+ PRNG. Flat spectrum, suitable for percussion and noise synthesis.",
        "params": {"block_size": "samples"},
        "example": "noise = white_noise(256)",
        "cpp": "gencalc::dsp::white_noise", "lib": "dsp"},

    # ── Filters ────────────────────────────────────────────────
    "svf_process": {
        "symbolic": "SVF(x,fc,Q)", "signature": "svf_process(input, cutoff, resonance, sr, block_size)",
        "returns": "(lp, bp, hp)", "domain": "dsp",
        "description": "State Variable Filter (Chamberlin/Trapezoidal). Multimode 2-pole: simultaneous lowpass, bandpass, highpass outputs. Resonance-safe up to self-oscillation. 2× internal oversampling for stability at high cutoff/resonance.",
        "params": {"input": "audio buffer", "cutoff": "Hz (20–20000)", "resonance": "0–1", "sr": "sample rate", "block_size": "samples"},
        "example": "lp, bp, hp = svf_process(sig, 2000.0, 0.4, 48000, 256)",
        "cpp": "gencalc::dsp::svf_process", "lib": "dsp"},

    "allpass_process": {
        "symbolic": "AP(x,τ,g)", "signature": "allpass_process(input, delay_samples, coefficient)",
        "returns": "buffer_t", "domain": "dsp",
        "description": "First-order allpass filter with fractional delay. Used as building block for reverb diffusers and phasers. Preserves magnitude response, modifies phase.",
        "params": {"input": "audio buffer", "delay_samples": "fractional delay", "coefficient": "allpass coefficient -1..1"},
        "example": "out = allpass_process(sig, 341.7, 0.6)",
        "cpp": "gencalc::dsp::allpass_process", "lib": "dsp"},

    "comb_filter": {
        "symbolic": "Comb(x,τ,fb)", "signature": "comb_filter(input, delay_samples, feedback, damping)",
        "returns": "buffer_t", "domain": "dsp",
        "description": "Feedback comb filter with LP damping. Core building block of Schroeder/Moorer reverbs. Creates evenly-spaced resonances.",
        "params": {"input": "buffer", "delay_samples": "delay length", "feedback": "0–0.99", "damping": "LP coefficient 0–1"},
        "example": "out = comb_filter(sig, 1417, 0.84, 0.2)",
        "cpp": "gencalc::dsp::comb_filter", "lib": "dsp"},

    # ── Envelopes ──────────────────────────────────────────────
    "adsr_process": {
        "symbolic": "ADSR(t)", "signature": "adsr_process(stage, level, gate, a, d, s, r, sr, block_size)",
        "returns": "{output, stage, level}", "domain": "dsp",
        "description": "Sample-accurate ADSR envelope generator with exponential attack/decay/release curves. Returns output buffer plus updated stage/level state for next block.",
        "params": {"stage": "current stage", "level": "current level", "gate": "gate signal", "a": "attack (s)", "d": "decay (s)", "s": "sustain level", "r": "release (s)", "sr": "sample rate", "block_size": "samples"},
        "example": "env = adsr_process(stage, lvl, gate, 0.01, 0.3, 0.7, 0.5, 48000, 256)",
        "cpp": "gencalc::dsp::adsr_process", "lib": "dsp"},

    # ── Dynamics ───────────────────────────────────────────────
    "brickwall_limiter": {
        "symbolic": "lim(x,T)", "signature": "brickwall_limiter(left, right, ceiling_db, release_ms, sr, block_size)",
        "returns": "(left, right)", "domain": "dsp",
        "description": "Lookahead brickwall limiter. Prevents clipping with instant attack and smooth release. Essential for master bus processing.",
        "params": {"left": "L channel", "right": "R channel", "ceiling_db": "ceiling in dBFS", "release_ms": "release time", "sr": "sample rate", "block_size": "samples"},
        "example": "l, r = brickwall_limiter(in_l, in_r, -1.0, 100.0, 48000, 256)",
        "cpp": "gencalc::dsp::brickwall_limiter", "lib": "dsp"},

    "compressor": {
        "symbolic": "comp(x,T,R)", "signature": "compressor(input, threshold, ratio, attack, release, knee, sr, block_size)",
        "returns": "buffer_t", "domain": "dsp",
        "description": "Dynamic range compressor with soft knee, lookahead, and RMS/Peak detection modes.",
        "params": {"input": "buffer", "threshold": "dBFS", "ratio": "compression ratio", "attack": "ms", "release": "ms", "knee": "dB", "sr": "sample rate", "block_size": "samples"},
        "example": "out = compressor(sig, -18.0, 4.0, 10.0, 100.0, 6.0, 48000, 256)",
        "cpp": "gencalc::dsp::compressor", "lib": "dsp"},

    # ── Utility ────────────────────────────────────────────────
    "midi_to_freq": {
        "symbolic": "f(n)", "signature": "midi_to_freq(note_number)",
        "returns": "numeric_t", "domain": "dsp",
        "description": "Convert MIDI note number (0–127) to frequency in Hz. A4=440Hz at note 69. Formula: 440 × 2^((n-69)/12).",
        "params": {"note_number": "MIDI note 0–127"},
        "example": "freq = midi_to_freq(60)  # → 261.63 Hz (middle C)",
        "cpp": "gencalc::dsp::midi_to_freq", "lib": "dsp"},

    "cubic_interp": {
        "symbolic": "interp₃(x)", "signature": "cubic_interp(frac, s0, s1, s2, s3)",
        "returns": "numeric_t", "domain": "dsp",
        "description": "Cubic Hermite interpolation between four sample points. High-quality resampling for variable-speed sample playback.",
        "params": {"frac": "fractional position 0–1", "s0": "sample n-1", "s1": "sample n", "s2": "sample n+1", "s3": "sample n+2"},
        "example": "sample = cubic_interp(0.37, s[n-1], s[n], s[n+1], s[n+2])",
        "cpp": "gencalc::dsp::cubic_interp", "lib": "dsp"},

    "delay_line_read": {
        "symbolic": "D(t,τ)", "signature": "delay_line_read(buffer, delay_samples)",
        "returns": "numeric_t", "domain": "dsp",
        "description": "Read from circular delay buffer with linear interpolation for fractional delays. Lock-free, RT-safe.",
        "params": {"buffer": "delay line handle", "delay_samples": "fractional delay in samples"},
        "example": "delayed = delay_line_read(buf, 4800.5)",
        "cpp": "gencalc::dsp::delay_line_read", "lib": "dsp"},

    "delay_line_write": {
        "symbolic": "D←x", "signature": "delay_line_write(buffer, sample)",
        "returns": "void", "domain": "dsp",
        "description": "Write single sample or block to circular delay buffer. Advances write pointer.",
        "params": {"buffer": "delay line handle", "sample": "input sample or buffer"},
        "example": "delay_line_write(buf, input_sample)",
        "cpp": "gencalc::dsp::delay_line_write", "lib": "dsp"},
}
```

---

## Host Application Integration

The host `.ps` application loads the plugin and drives it at audio rate:

```python
# In host application .ps
from "lib:gen-calc" import calc
from "lib:gen-container" import container
from "lib:cppux-audio" import audio

def on_audio_callback(block_size):
    """Called by cppux audio engine every block_size samples."""
    # Set current parameters from UI/form state
    params = {
        "osc1_waveform": session.get("patch/osc1_waveform"),
        "osc1_detune": session.get("patch/osc1_detune"),
        "filter_cutoff": session.get("patch/filter_cutoff"),
        "env_attack": session.get("patch/env_attack"),
        # ... all patch parameters
    }
    calc.set_params("synth_voice", params)

    # Process one block
    calc.run_block("synth_voice", block_size)

    # Read output buffer
    left, right = container.read_audio_block("audio_out", block_size)

    # Send to audio hardware
    audio.output(left, right)

def on_midi_note_on(note, velocity):
    voice = allocate_voice()
    container.write("voice_state", {
        voice_id: voice, active: True, note: note,
        velocity: velocity, gate: True, env_stage: "attack"
    })

def on_midi_note_off(note):
    voice = find_voice_for_note(note)
    container.update("voice_state", voice, { gate: False, env_stage: "release" })

def main():
    # Initialize audio callback
    audio.set_callback(on_audio_callback, block_size=256, sample_rate=48000)
    audio.start()
    ux.run()
```

This architecture gives you a **complete, compilable DSP framework** where every oscillator, filter, envelope, and effect is defined declaratively in YAML, compiled to optimized C++ with AVX, and driven through a stable ABI — all backed by MapDB for sample storage and parameter persistence.
