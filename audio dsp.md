# gencalc DSP

Declarative, realtime audio for the Gen* framework. You describe oscillators,
filters, envelopes, samplers, and effects in `genalgo/v1` YAML; `gen_algo`
compiles them to bounded, allocation-free C++ with a stable C ABI; GenContainer
/ MapDB hold samples, presets, automation, and sequences. The node library is a
thin adapter over the MTL C++ engine (`gencalc/dsp.hpp`), so MTL presets and the
built-in sequencer work unchanged.

**The one rule:** the audio thread never allocates, locks, or touches the
database. Parameters arrive as timestamped events; state lives in preallocated
slots; samples are cached at init. The compiler enforces this for any pipeline
marked `realtime: true`.

---

## Quickstart

```bash
# 1. Validate + compile an example
python gen_algo.py build --spec examples/01_hello_sine.yaml --out gen/01_hello --compile

# 2. Render it (control thread) and export WAV
python - <<'PY'
from gen_calc import calc
calc.load("gen/01_hello")
calc.render_offline("tone", seconds=2.0)
calc.export_wav("rendered_output", "out/hello_sine.wav")
PY

# 3. Browse the node library
python gen_algo.py functions --domain dsp
```

---

## The ladder: easy → difficult

Each rung adds exactly one idea. Run any example with
`python gen_algo.py build --spec examples/NN_*.yaml --out gen/NN --compile`.

| # | File | Realtime | You learn |
|---|------|----------|-----------|
| 1 | `01_hello_sine` | no | one `dsp_node` → WAV; `host.render` |
| 2 | `02_envelope_beep` | no | ADSR, `params` defaults, inline `state`, gate |
| 3 | `03_preset_song` | no | `imports`, MTL presets, built-in sequencer |
| 4 | `04_mono_synth` | **yes** | `audio_configure`, param slots, events, native callback |
| 5 | `05_poly_synth` | **yes** | 16 voices, stealing, mixdown, idle reaping |
| 6 | `06_drum_sampler` | **yes** | sample seeding, note map, loops, offline event test |
| 7 | `07_effects_rack` | **yes** | live input (`process_into`), beat sync, automation |
| 8 | `08_gen_application_session` | **yes** | full app: sequence + automate + record + bounce |

### Level 1 — hello sine
A single `oscillator` node writes a stereo table; the host exports WAV.
**Try:** change `params.freq` to `220.0`, or `waveform` to `saw`.

### Level 2 — envelope
Adds an `adsr` node. `host.render.gate_seconds` lifts the gate so you hear the
release. **Try:** `env_release: 1.2` and `env_sustain: 0.0` for a pluck.

### Level 3 — presets & sequencer
No DSP written by hand. `imports` merges the library; `host.presets.load_banks`
seeds MTL patches; `host.sequencer` is the built-in sequencer pattern.
```python
calc.load("gen/03_song")
calc.host_presets()                      # seed patches + samples
seq = calc.sequencer()                   # mtl::Sequencer
seq.load_pattern(container, "song/demo") # pattern persisted to GenContainer
mix = seq.render(tail_seconds=2.5)
calc.export_wav_mix(mix, "out/preset_song.wav")
```
**Try:** swap `cutting_lead` for `graphite_keys`, or add `include_drums: true`.

### Level 4 — mono synth (first realtime)
The RT contract begins here. Configure once, resolve slots once, then the audio
engine calls the compiled graph directly — no script on the audio thread.
```python
calc.load("gen/04_mono"); calc.host_presets()
calc.audio_configure({"sample_rate":48000,"block_size":256,"max_voices":1,
                      "flush_denormals":True})
cutoff = calc.param_slot("filter_cutoff")          # resolve ONCE
audio.set_native_callback(calc.process("rt_graph"), block_size=256, sample_rate=48000)
audio.start()

# control thread only:
calc.push_event({"type":"NOTE_ON","slot":0,"note":60,"value":0.9,"frame_offset":0})
calc.push_event({"type":"PARAM","slot":cutoff,"value":5200,"frame_offset":0})
calc.push_event({"type":"NOTE_OFF","slot":0,"note":60,"frame_offset":0})
```
**Try:** push a `PARAM` event with `frame_offset: 128` — sample-accurate mid-block.

### Level 5 — polysynth
Same graph, `max_voices: 16`. The runtime instantiates `synth_voice` per active
voice, sums via `voice_mixdown`, then runs the FX rack. Reap finished voices
between blocks:
```python
def on_idle_tick():
    for v in calc.idle_voices():                 # ADSR reached idle
        container.update("voice_state", v, {"active": False})
        session.free_voice(v)
```
**Try:** play a 6-note chord; watch `algo_active_voices`. Set
`voice_policy: steal_quietest` and hold 17 notes.

### Level 6 — sampler kit
`host.samples` synthesizes drums from the MTL drum engine (or loads WAVs) into
`sample_library` **at init**; the audio thread reads the resident cache.
`host.note_map` resolves pads. Test without hardware via `host.render.events`:
```python
calc.load("gen/06_kit"); calc.host_samples()
calc.render_events()                             # scheduled NOTE_ONs -> WAV
```
Live pads:
```python
def on_pad(note, vel):
    v = session.allocate_voice()
    calc.push_events([
        {"type":"PARAM","slot":calc.param_slot("sample_id"),
         "value":session.sample_for(note),"frame_offset":0},
        {"type":"NOTE_ON","slot":v,"note":note,"value":vel/127,"frame_offset":0}])
```
**Try:** set the bass loop `loop_mode: pingpong`.

### Level 7 — effects + automation
`input: external` means the host feeds live audio via `algo_process_into`; the
rack reads `mix_bus`, never the output ring. Automation lanes compile to
timestamped `PARAM` events on the control thread:
```python
audio.set_native_callback(calc.process_into("rt_graph"), block_size=256)
# control thread, per tick:
calc.push_events(automation.events_for_block(block_index))
```
**Try:** `delay_div_l: 0.5` (eighth) vs `0.75` (dotted) at `tempo: 128`.

### Level 8 — full session in gen_application
Everything at once: sequenced pads/bass/lead/drums, an 8-second filter sweep,
8-bar capture, and a float64 normalize + TPDF-dither bounce.
```python
calc.load("gen/08_session"); calc.host_presets(); calc.host_samples()
calc.sequencer().load_pattern(container, "song/demo")
calc.start_transport()                           # sequencer -> event queue
# ... later, control thread:
calc.bounce()                                    # offline_render -> out/demo_session.wav
```

---

## Spec conveniences used by the examples

| Key | Kind | Meaning |
|-----|------|---------|
| `imports` | compiler | merge library specs depth-first; local spec wins |
| pipeline `params` | compiler | default slot values; events/patches override |
| inline `state` | compiler | POD slot with initial value (non-voice pipelines) |
| `host.render` | host | offline duration / gate / scheduled events / WAV export |
| `host.presets` | host | seed `patches` from MTL banks (`include_drums`) |
| `host.samples` | host | seed `sample_library` at init (`mtl_drum` or `wav`) |
| `host.sequencer` | host | pattern persisted via `Sequencer::save_pattern` |
| `host.audio` | host | configure + `rt_graph` pipeline order |
| `host.automation` | host | lanes compiled to timestamped events |
| `host.record` / `host.bounce` | host | capture + offline mastering |
| `host.application` | host | gen_application mount manifest (ignored by compiler) |

`rt_graph` lists pipeline templates in signal order; voice pipelines are
instantiated per active voice by the runtime.

---

## Real-time contract (`realtime: true`)

1. No heap allocation, locks, syscalls, or file/DB I/O in any stage.
2. All memory preallocated at `algo_audio_configure()`.
3. Samples/wavetables cached at init; audio stages read pointers only.
4. Every loop bounded by `block_size` or a compile-time constant.
5. Parameters arrive via wait-free SPSC events; smoothed slots interpolate
   per sample, switches apply at `frame_offset`.
6. FTZ/DAZ on. **`-ffast-math` is rejected** for realtime pipelines;
   `-march=native` only under the `local` build profile.

The validator also rejects: `float64` in realtime stages, `container.*` calls in
stages, unresolved `${params.*}`/`${state.*}`, and any pipeline that reads and
writes the same ring.

---

## Embedding in host applications

### gen_application (primary)
`gen_application` mounts the compiled plugin using `host.application`:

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

The app runtime does three things: (1) `calc.load` + `audio_configure` at
startup, (2) binds each form field to `algo_param_slot` and forwards UI edits as
`PARAM` events while persisting them to `patches`, (3) registers the native
callback. All GenContainer access stays on the control thread.

### Any `.ps` / cppux host
| Thread | Allowed | Never |
|--------|---------|-------|
| Control (UI) | DB reads/writes, patch load, `push_events`, `audio_configure` | touch audio buffers |
| Audio | `algo_process`, event pop, state slots, buses, ring publish | allocate, lock, log, DB |

### Any C ABI host
```c
algo_handle_t h = algo_create("{}");
algo_audio_configure(h, "{\"sample_rate\":48000,\"block_size\":256,\"max_voices\":16}");
uint32_t cutoff = algo_param_slot(h, "filter_cutoff");
algo_event_t ev = {0, 3 /*PARAM*/, cutoff, 5200.0f, 0};
algo_push_events(h, &ev, 1);
/* audio callback: */ algo_process(h, "rt_graph", 256, out);
algo_destroy(h);
```

### Server-side (gen_webserver preview)
Use **offline only** (`realtime: false`): render sequencer patterns or scheduled
events to WAV/FLAC for browser preview. Never run the RT graph in a request
handler.

---

## C ABI quick reference

| Function | Thread | Purpose |
|----------|--------|---------|
| `algo_audio_configure` | control | allocate all RT memory |
| `algo_param_slot` | control | resolve path → slot once |
| `algo_push_events` | control | wait-free event queue (returns accepted count) |
| `algo_process` | audio | run `rt_graph`, publish ring |
| `algo_process_into` | audio | same, with live input |
| `algo_active_voices` / `algo_voice_idle` | control | voice reaping |
| `algo_run` / `algo_result` | control | non-realtime pipelines (v1.4 ABI) |

Events: `NOTE_ON=1, NOTE_OFF=2, PARAM=3, GATE=4, TRANSPORT=5`; `frame_offset`
is sample-accurate within the block.

---

## Presets & MTL continuity

`host.presets.load_banks` seeds the four authored MTL banks (70 presets) plus
`general_midi.mtl` / `synth1_bank.mtl` via `load_file`. Column names match the
Python `Instrument` fields, so `mtl::container::store_bank` / `load_bank` and
`Sequencer::save_pattern` / `load_pattern` round-trip unchanged. One preset
format, one parameter namespace, three renderers (Python, C++ offline, RT graph).

---

## Troubleshooting

| Symptom | Cause / fix |
|---------|-------------|
| `-3` xrun from `algo_process` | ring underrun; raise `ring_buffer_frames` or lower `block_size` |
| faint crackle at silence | denormals; keep `flush_denormals: true`, never `-ffast-math` |
| no sound | gate never on, or `voice_state.active` false; check NOTE_ON + `master_volume` |
| notes cut off | polyphony exhausted; set `voice_policy` or raise `max_voices` |
| validator rejects spec | unresolved `${params.*}`, DB call in a stage, or same-ring read/write |
| build fails on ARM | drop `-march=native`; use the `distributable` profile |
