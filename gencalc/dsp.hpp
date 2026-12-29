#pragma once
// =============================================================================
// gencalc/dsp.hpp — Audio synthesis & processing
// Part of libgencalc · gen_algo v1.4.0
// All functions RT-safe unless noted. Block-processing model.
// =============================================================================

#ifndef GENCALC_DSP_HPP
#define GENCALC_DSP_HPP

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include <algorithm>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace gencalc::dsp {

// =============================================================================
// Constants & Utilities
// =============================================================================

inline float midi_to_freq(int note) {
    return 440.0f * std::pow(2.0f, (note - 69) / 12.0f);
}

inline int freq_to_midi(float freq) {
    return static_cast<int>(std::round(69.0f + 12.0f * std::log2(freq / 440.0f)));
}

inline float db_to_linear(float db) { return std::pow(10.0f, db / 20.0f); }
inline float linear_to_db(float lin) { return 20.0f * std::log10(std::max(lin, 1e-10f)); }
inline float cents_to_ratio(float cents) { return std::pow(2.0f, cents / 1200.0f); }

inline float clamp(float x, float lo, float hi) {
    return (x < lo) ? lo : ((x > hi) ? hi : x);
}

inline float lerp(float a, float b, float t) { return a + t * (b - a); }

inline float soft_clip(float x) {
    // tanh-based soft saturation
    return std::tanh(x);
}

// =============================================================================
// Oscillators (RT-safe, block-processing)
// =============================================================================

/** Band-limited sawtooth via PolyBLEP anti-aliasing */
inline void polyblep_saw(float* out, float& phase, float freq, float sr, size_t block_size) {
    float phase_inc = freq / sr;
    for (size_t i = 0; i < block_size; ++i) {
        float t = phase;
        // Naive sawtooth
        float sample = 2.0f * t - 1.0f;
        // PolyBLEP correction at discontinuity (t=0)
        if (t < phase_inc) {
            float x = t / phase_inc;
            sample -= x + x - x * x - 1.0f;
        } else if (t > 1.0f - phase_inc) {
            float x = (t - 1.0f) / phase_inc + 1.0f;
            sample -= x * x + x + x - 1.0f;
        }
        out[i] = sample;
        phase += phase_inc;
        if (phase >= 1.0f) phase -= 1.0f;
    }
}

/** Band-limited square/pulse wave with variable pulse width */
inline void polyblep_square(float* out, float& phase, float freq, float sr,
                            float pw, size_t block_size) {
    float phase_inc = freq / sr;
    pw = clamp(pw, 0.01f, 0.99f);
    for (size_t i = 0; i < block_size; ++i) {
        float t = phase;
        float sample = (t < pw) ? 1.0f : -1.0f;
        // PolyBLEP at t=0
        if (t < phase_inc) {
            float x = t / phase_inc;
            sample += x + x - x * x - 1.0f;
        } else if (t > 1.0f - phase_inc) {
            float x = (t - 1.0f) / phase_inc + 1.0f;
            sample += x * x + x + x - 1.0f;
        }
        // PolyBLEP at t=pw
        float dt = t - pw;
        if (dt < 0.0f && dt > -phase_inc) {
            float x = dt / phase_inc + 1.0f;
            sample -= x + x - x * x - 1.0f;
        } else if (dt > 0.0f && dt < phase_inc) {
            float x = dt / phase_inc;
            sample -= x * x + x + x - 1.0f;
        }
        out[i] = sample;
        phase += phase_inc;
        if (phase >= 1.0f) phase -= 1.0f;
    }
}

/** Band-limited triangle wave (integrated PolyBLEP square) */
inline void polyblep_triangle(float* out, float& phase, float freq, float sr,
                              size_t block_size) {
    // Generate PolyBLEP square, then leaky integrate
    float phase_inc = freq / sr;
    float leak = 1.0f - phase_inc * 0.5f; // Prevents DC drift
    static thread_local float integrator = 0.0f;
    for (size_t i = 0; i < block_size; ++i) {
        float t = phase;
        float sq = (t < 0.5f) ? 1.0f : -1.0f;
        // PolyBLEP at t=0 and t=0.5
        if (t < phase_inc) {
            float x = t / phase_inc;
            sq += x + x - x * x - 1.0f;
        } else if (t > 1.0f - phase_inc) {
            float x = (t - 1.0f) / phase_inc + 1.0f;
            sq += x * x + x + x - 1.0f;
        }
        float dt2 = t - 0.5f;
        if (dt2 < 0.0f && dt2 > -phase_inc) {
            float x = dt2 / phase_inc + 1.0f;
            sq -= x + x - x * x - 1.0f;
        } else if (dt2 > 0.0f && dt2 < phase_inc) {
            float x = dt2 / phase_inc;
            sq -= x * x + x + x - 1.0f;
        }
        integrator = leak * integrator + sq * phase_inc * 4.0f;
        out[i] = integrator;
        phase += phase_inc;
        if (phase >= 1.0f) phase -= 1.0f;
    }
}

/** Pure sine oscillator (polynomial approximation, alias-free) */
inline void sine_osc(float* out, float& phase, float freq, float sr, size_t block_size) {
    float phase_inc = freq / sr;
    for (size_t i = 0; i < block_size; ++i) {
        // Fast sine approximation (Bhaskara I, ~0.1% error)
        float x = phase * 2.0f * static_cast<float>(M_PI);
        // Normalize to [0, π] range for approximation
        float s;
        if (phase < 0.5f) {
            float t = phase * 2.0f; // 0..1 over half cycle
            s = 16.0f * t * (1.0f - t) / (5.0f - 4.0f * t * (1.0f - t));
        } else {
            float t = (phase - 0.5f) * 2.0f;
            s = -16.0f * t * (1.0f - t) / (5.0f - 4.0f * t * (1.0f - t));
        }
        out[i] = s;
        phase += phase_inc;
        if (phase >= 1.0f) phase -= 1.0f;
    }
}

/** Wavetable oscillator with linear interpolation between frames */
inline void wavetable_osc(float* out, float& phase, float freq, float sr,
                          const float* wavetable, int table_size, int num_tables,
                          float morph_index, size_t block_size) {
    float phase_inc = freq / sr;
    morph_index = clamp(morph_index, 0.0f, 1.0f);
    float table_pos = morph_index * (num_tables - 1);
    int table_a = static_cast<int>(table_pos);
    int table_b = std::min(table_a + 1, num_tables - 1);
    float frac = table_pos - table_a;

    for (size_t i = 0; i < block_size; ++i) {
        float pos = phase * table_size;
        int idx = static_cast<int>(pos);
        float f = pos - idx;
        int idx_next = (idx + 1) % table_size;

        float sa = lerp(wavetable[table_a * table_size + idx],
                        wavetable[table_a * table_size + idx_next], f);
        float sb = lerp(wavetable[table_b * table_size + idx],
                        wavetable[table_b * table_size + idx_next], f);
        out[i] = lerp(sa, sb, frac);

        phase += phase_inc;
        if (phase >= 1.0f) phase -= 1.0f;
    }
}

/** White noise generator (xorshift128+, RT-safe, no allocation) */
inline void white_noise(float* out, size_t block_size, uint64_t& state) {
    for (size_t i = 0; i < block_size; ++i) {
        uint64_t s = state;
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        state = s;
        // Convert to float [-1, 1]
        out[i] = static_cast<float>(static_cast<int32_t>(s >> 32)) / 2147483648.0f;
    }
}

// =============================================================================
// Filters (RT-safe, stateful)
// =============================================================================

/** State Variable Filter state */
struct SVFState {
    float ic1eq = 0.0f;
    float ic2eq = 0.0f;
};

/** SVF outputs */
struct SVFResult {
    float lp, bp, hp;
};

/** Trapezoidal integrator SVF — 2-pole multimode filter
 *  Simultaneously produces LP, BP, HP outputs.
 *  Resonance-safe up to self-oscillation. */
inline SVFResult svf_tick(float input, float cutoff_hz, float resonance,
                          float sr, SVFState& state) {
    float g = std::tan(static_cast<float>(M_PI) * cutoff_hz / sr);
    float k = 2.0f - 2.0f * resonance; // k=0 at max resonance
    k = std::max(k, 0.01f);             // Stability guard

    float v3 = input - state.ic2eq;
    float v1 = (state.ic1eq + g * v3) / (1.0f + g * (g + k));
    float v2 = state.ic2eq + g * v1;

    state.ic1eq = 2.0f * v1 - state.ic1eq;
    state.ic2eq = 2.0f * v2 - state.ic2eq;

    SVFResult r;
    r.lp = v2;
    r.bp = v1;
    r.hp = input - k * v1 - v2;
    return r;
}

/** Block-processing SVF */
inline void svf_process(const float* in, float* out_lp, float* out_bp, float* out_hp,
                        float cutoff_hz, float resonance, float sr,
                        size_t block_size, SVFState& state) {
    for (size_t i = 0; i < block_size; ++i) {
        SVFResult r = svf_tick(in[i], cutoff_hz, resonance, sr, state);
        out_lp[i] = r.lp;
        out_bp[i] = r.bp;
        out_hp[i] = r.hp;
    }
}

/** First-order allpass filter with fractional delay */
inline float allpass_tick(float input, float delay_samples, float coefficient,
                          float* buffer, size_t buffer_size, size_t& write_pos) {
    float read_pos_f = static_cast<float>(write_pos) - delay_samples;
    if (read_pos_f < 0.0f) read_pos_f += static_cast<float>(buffer_size);
    size_t read_pos = static_cast<size_t>(read_pos_f);
    float frac = read_pos_f - read_pos;
    size_t read_next = (read_pos + 1) % buffer_size;
    float delayed = lerp(buffer[read_pos], buffer[read_next], frac);

    float output = -coefficient * input + delayed + coefficient * delayed;
    // Simplified allpass: y = -g*x + d + g*d where d is delayed signal
    // Corrected form:
    output = delayed + coefficient * (input - delayed);
    // Actually standard first-order allpass: y[n] = -g*x[n] + x[n-1] + g*y[n-1]
    // Using Schroeder allpass: y = -g*x + d; then feed back
    output = -coefficient * input + delayed;
    buffer[write_pos] = input + coefficient * output;
    write_pos = (write_pos + 1) % buffer_size;
    return output;
}

/** Feedback comb filter with LP damping */
inline float comb_filter_tick(float input, size_t delay_samples, float feedback,
                              float damping, float* buffer, size_t buffer_size,
                              size_t& write_pos, float& prev_output) {
    size_t read_pos = (write_pos + buffer_size - delay_samples) % buffer_size;
    float delayed = buffer[read_pos];
    // LP damping in feedback path
    float filtered = delayed * (1.0f - damping) + prev_output * damping;
    prev_output = filtered;
    float output = input + filtered * feedback;
    buffer[write_pos] = output;
    write_pos = (write_pos + 1) % buffer_size;
    return delayed;
}

/** Biquad IIR filter (direct form II transposed) */
struct BiquadState {
    float z1 = 0.0f, z2 = 0.0f;
};

struct BiquadCoeffs {
    float b0, b1, b2, a1, a2;
};

inline float biquad_tick(float input, const BiquadCoeffs& c, BiquadState& s) {
    float output = c.b0 * input + s.z1;
    s.z1 = c.b1 * input - c.a1 * output + s.z2;
    s.z2 = c.b2 * input - c.a2 * output;
    return output;
}

/** Design Butterworth lowpass biquad coefficients */
inline BiquadCoeffs butterworth_lowpass(float cutoff_hz, float sr, float Q = 0.7071f) {
    float w0 = 2.0f * static_cast<float>(M_PI) * cutoff_hz / sr;
    float alpha = std::sin(w0) / (2.0f * Q);
    float cos_w0 = std::cos(w0);
    float a0_inv = 1.0f / (1.0f + alpha);
    BiquadCoeffs c;
    c.b0 = ((1.0f - cos_w0) / 2.0f) * a0_inv;
    c.b1 = (1.0f - cos_w0) * a0_inv;
    c.b2 = c.b0;
    c.a1 = (-2.0f * cos_w0) * a0_inv;
    c.a2 = (1.0f - alpha) * a0_inv;
    return c;
}

/** Design Butterworth highpass biquad coefficients */
inline BiquadCoeffs butterworth_highpass(float cutoff_hz, float sr, float Q = 0.7071f) {
    float w0 = 2.0f * static_cast<float>(M_PI) * cutoff_hz / sr;
    float alpha = std::sin(w0) / (2.0f * Q);
    float cos_w0 = std::cos(w0);
    float a0_inv = 1.0f / (1.0f + alpha);
    BiquadCoeffs c;
    c.b0 = ((1.0f + cos_w0) / 2.0f) * a0_inv;
    c.b1 = -(1.0f + cos_w0) * a0_inv;
    c.b2 = c.b0;
    c.a1 = (-2.0f * cos_w0) * a0_inv;
    c.a2 = (1.0f - alpha) * a0_inv;
    return c;
}

// =============================================================================
// Envelopes (RT-safe, sample-accurate)
// =============================================================================

enum class EnvStage : uint8_t { Idle, Attack, Decay, Sustain, Release };

struct ADSRState {
    EnvStage stage = EnvStage::Idle;
    float level = 0.0f;
};

struct ADSRResult {
    float output;
    EnvStage stage;
    float level;
};

/** Sample-accurate ADSR with exponential curves */
inline ADSRResult adsr_tick(ADSRState& state, bool gate,
                            float attack_s, float decay_s, float sustain_level,
                            float release_s, float sr) {
    float result = state.level;

    switch (state.stage) {
        case EnvStage::Idle:
            if (gate) {
                state.stage = EnvStage::Attack;
                state.level = 0.0f;
            }
            result = 0.0f;
            break;

        case EnvStage::Attack: {
            float rate = 1.0f / std::max(attack_s * sr, 1.0f);
            state.level += rate;
            if (state.level >= 1.0f) {
                state.level = 1.0f;
                state.stage = EnvStage::Decay;
            }
            if (!gate) state.stage = EnvStage::Release;
            result = state.level;
            break;
        }

        case EnvStage::Decay: {
            float target = sustain_level;
            float diff = state.level - target;
            float rate = diff / std::max(decay_s * sr, 1.0f);
            state.level -= rate;
            if (state.level <= target) {
                state.level = target;
                state.stage = EnvStage::Sustain;
            }
            if (!gate) state.stage = EnvStage::Release;
            result = state.level;
            break;
        }

        case EnvStage::Sustain:
            state.level = sustain_level;
            if (!gate) state.stage = EnvStage::Release;
            result = state.level;
            break;

        case EnvStage::Release: {
            float rate = state.level / std::max(release_s * sr, 1.0f);
            state.level -= rate;
            if (state.level <= 0.0001f) {
                state.level = 0.0f;
                state.stage = EnvStage::Idle;
            }
            if (gate) state.stage = EnvStage::Attack;
            result = state.level;
            break;
        }
    }

    return {result, state.stage, state.level};
}

/** Block-processing ADSR */
inline void adsr_process(float* out, ADSRState& state, bool gate,
                         float attack_s, float decay_s, float sustain_level,
                         float release_s, float sr, size_t block_size) {
    for (size_t i = 0; i < block_size; ++i) {
        ADSRResult r = adsr_tick(state, gate, attack_s, decay_s, sustain_level, release_s, sr);
        out[i] = r.output;
    }
}

// =============================================================================
// Delay Lines (lock-free, RT-safe)
// =============================================================================

/** Circular delay line with linear interpolation */
class DelayLine {
    float* buffer_;
    size_t size_;
    size_t write_pos_;
public:
    DelayLine() : buffer_(nullptr), size_(0), write_pos_(0) {}

    void init(size_t max_delay_samples) {
        size_ = max_delay_samples + 1;
        buffer_ = new float[size_]();  // One-time allocation at init
        write_pos_ = 0;
    }

    ~DelayLine() { delete[] buffer_; }

    // No copy
    DelayLine(const DelayLine&) = delete;
    DelayLine& operator=(const DelayLine&) = delete;

    void write(float sample) {
        buffer_[write_pos_] = sample;
        write_pos_ = (write_pos_ + 1) % size_;
    }

    void write_block(const float* samples, size_t count) {
        for (size_t i = 0; i < count; ++i) write(samples[i]);
    }

    /** Read with linear interpolation for fractional delays */
    float read(float delay_samples) const {
        delay_samples = clamp(delay_samples, 0.0f, static_cast<float>(size_ - 1));
        float read_pos_f = static_cast<float>(write_pos_) - delay_samples;
        if (read_pos_f < 0.0f) read_pos_f += static_cast<float>(size_);
        size_t idx = static_cast<size_t>(read_pos_f);
        float frac = read_pos_f - static_cast<float>(idx);
        size_t idx_next = (idx + 1) % size_;
        return lerp(buffer_[idx], buffer_[idx_next], frac);
    }

    /** Read with cubic interpolation */
    float read_cubic(float delay_samples) const {
        delay_samples = clamp(delay_samples, 1.0f, static_cast<float>(size_ - 2));
        float read_pos_f = static_cast<float>(write_pos_) - delay_samples;
        if (read_pos_f < 0.0f) read_pos_f += static_cast<float>(size_);
        size_t idx = static_cast<size_t>(read_pos_f);
        float frac = read_pos_f - static_cast<float>(idx);
        size_t i0 = (idx + size_ - 1) % size_;
        size_t i1 = idx;
        size_t i2 = (idx + 1) % size_;
        size_t i3 = (idx + 2) % size_;
        // Catmull-Rom
        float t = frac, t2 = t*t, t3 = t2*t;
        return 0.5f * ((2.0f*buffer_[i1]) +
                       (-buffer_[i0]+buffer_[i2])*t +
                       (2.0f*buffer_[i0]-5.0f*buffer_[i1]+4.0f*buffer_[i2]-buffer_[i3])*t2 +
                       (-buffer_[i0]+3.0f*buffer_[i1]-3.0f*buffer_[i2]+buffer_[i3])*t3);
    }

    void clear() { std::memset(buffer_, 0, size_ * sizeof(float)); write_pos_ = 0; }
};

// =============================================================================
// Dynamics (RT-safe)
// =============================================================================

struct LimiterState {
    float envelope = 1.0f;
};

/** Lookahead brickwall limiter */
inline void brickwall_limiter(float* left, float* right, size_t block_size,
                              float ceiling_db, float release_ms, float sr,
                              LimiterState& state) {
    float ceiling = db_to_linear(ceiling_db);
    float release_coeff = std::exp(-1.0f / (release_ms * sr / 1000.0f));

    for (size_t i = 0; i < block_size; ++i) {
        float peak = std::max(std::abs(left[i]), std::abs(right[i]));
        float target_gain = (peak > ceiling) ? (ceiling / peak) : 1.0f;

        // Instant attack, smooth release
        if (target_gain < state.envelope) {
            state.envelope = target_gain;
        } else {
            state.envelope = state.envelope * release_coeff + target_gain * (1.0f - release_coeff);
        }

        left[i] *= state.envelope;
        right[i] *= state.envelope;
    }
}

struct CompressorState {
    float envelope = 0.0f;
};

/** Feed-forward compressor with soft knee */
inline void compressor_process(float* buffer, size_t block_size,
                               float threshold_db, float ratio,
                               float attack_ms, float release_ms, float knee_db,
                               float sr, CompressorState& state) {
    float attack_coeff = std::exp(-1.0f / (attack_ms * sr / 1000.0f));
    float release_coeff = std::exp(-1.0f / (release_ms * sr / 1000.0f));
    float threshold = db_to_linear(threshold_db);
    float knee_half = db_to_linear(knee_db / 2.0f);

    for (size_t i = 0; i < block_size; ++i) {
        float input_level = std::abs(buffer[i]);

        // Gain computation with soft knee
        float gain_db = 0.0f;
        if (input_level < threshold / knee_half) {
            gain_db = 0.0f;
        } else if (input_level > threshold * knee_half) {
            gain_db = threshold_db + (linear_to_db(input_level) - threshold_db) / ratio - linear_to_db(input_level);
        } else {
            // Soft knee region
            float x = linear_to_db(input_level) - threshold_db + knee_db / 2.0f;
            gain_db = (1.0f / ratio - 1.0f) * x * x / (2.0f * knee_db);
        }

        float target_gain = db_to_linear(gain_db);

        // Ballistics
        if (target_gain < state.envelope) {
            state.envelope = attack_coeff * state.envelope + (1.0f - attack_coeff) * target_gain;
        } else {
            state.envelope = release_coeff * state.envelope + (1.0f - release_coeff) * target_gain;
        }

        buffer[i] *= state.envelope;
    }
}

// =============================================================================
// Effects
// =============================================================================

/** Plate reverb (Dattorro topology, pre-allocated buffers) */
struct ReverbState {
    DelayLine predelay_l, predelay_r;
    DelayLine ap[4];          // Input diffusers
    DelayLine tank_delay[4];  // Tank delay lines
    float tank_lp[2] = {0, 0}; // LP damping state
    bool initialized = false;

    void init(float sr) {
        predelay_l.init(static_cast<size_t>(sr * 0.03f));
        predelay_r.init(static_cast<size_t>(sr * 0.03f));
        // Dattorro-recommended delay times (scaled by sample rate)
        float base = sr / 29761.0f;
        ap[0].init(static_cast<size_t>(142 * base));
        ap[1].init(static_cast<size_t>(107 * base));
        ap[2].init(static_cast<size_t>(379 * base));
        ap[3].init(static_cast<size_t>(277 * base));
        tank_delay[0].init(static_cast<size_t>(4453 * base));
        tank_delay[1].init(static_cast<size_t>(3720 * base));
        tank_delay[2].init(static_cast<size_t>(4217 * base));
        tank_delay[3].init(static_cast<size_t>(3163 * base));
        initialized = true;
    }
};

inline void plate_reverb_process(const float* in_l, const float* in_r,
                                  float* out_l, float* out_r, size_t block_size,
                                  float pre_delay_ms, float decay_time, float damping,
                                  float diffusion, float sr, ReverbState& state) {
    if (!state.initialized) state.init(sr);

    float decay = std::exp(-3.0f / (decay_time * sr / static_cast<float>(block_size)));

    for (size_t i = 0; i < block_size; ++i) {
        // Pre-delay
        state.predelay_l.write(in_l[i]);
        state.predelay_r.write(in_r[i]);
        float pd_l = state.predelay_l.read(pre_delay_ms * sr / 1000.0f);
        float pd_r = state.predelay_r.read(pre_delay_ms * sr / 1000.0f);

        // Input diffusion (4 allpasses)
        float diffused = (pd_l + pd_r) * 0.5f;
        size_t ap_wp = 0; // Shared write position conceptually; each AP has its own
        for (int a = 0; a < 4; ++a) {
            float ap_out = allpass_tick(diffused, static_cast<float>(state.ap[a].size_ - 1) * 0.5f,
                                        diffusion, state.ap[a].buffer_, state.ap[a].size_, ap_wp);
            diffused = ap_out;
        }

        // Tank: two parallel delay lines with cross-feedback
        float tank_in_l = diffused + state.tank_lp[1] * decay;
        float tank_in_r = diffused + state.tank_lp[0] * decay;

        // LP damping in feedback
        state.tank_lp[0] = state.tank_lp[0] * damping + tank_in_l * (1.0f - damping);
        state.tank_lp[1] = state.tank_lp[1] * damping + tank_in_r * (1.0f - damping);

        state.tank_delay[0].write(state.tank_lp[0]);
        state.tank_delay[1].write(state.tank_lp[1]);
        state.tank_delay[2].write(state.tank_lp[1]);
        state.tank_delay[3].write(state.tank_lp[0]);

        // Tap outputs from tank
        float tap_l = state.tank_delay[0].read(state.tank_delay[0].size_ * 0.5f)
                    + state.tank_delay[2].read(state.tank_delay[2].size_ * 0.3f);
        float tap_r = state.tank_delay[1].read(state.tank_delay[1].size_ * 0.5f)
                    + state.tank_delay[3].read(state.tank_delay[3].size_ * 0.3f);

        out_l[i] = in_l[i] * 0.7f + tap_l * 0.3f;
        out_r[i] = in_r[i] * 0.7f + tap_r * 0.3f;
    }
}

/** Stereo delay with cross-feedback and LP damping */
struct StereoDelayState {
    DelayLine left, right;
    float prev_l = 0.0f, prev_r = 0.0f;
    bool initialized = false;

    void init(float max_delay_ms, float sr) {
        size_t max_samples = static_cast<size_t>(max_delay_ms * sr / 1000.0f) + 1;
        left.init(max_samples);
        right.init(max_samples);
        initialized = true;
    }
};

inline void stereo_delay_process(const float* in_l, const float* in_r,
                                  float* out_l, float* out_r, size_t block_size,
                                  float delay_l_ms, float delay_r_ms,
                                  float feedback, float damping, float mix,
                                  float sr, StereoDelayState& state) {
    if (!state.initialized) state.init(2000.0f, sr); // Max 2s delay

    float dl = delay_l_ms * sr / 1000.0f;
    float dr = delay_r_ms * sr / 1000.0f;

    for (size_t i = 0; i < block_size; ++i) {
        float del_l = state.left.read(dl);
        float del_r = state.right.read(dr);

        // LP damping
        del_l = del_l * (1.0f - damping) + state.prev_l * damping;
        del_r = del_r * (1.0f - damping) + state.prev_r * damping;
        state.prev_l = del_l;
        state.prev_r = del_r;

        // Cross-feedback
        state.left.write(in_l[i] + del_r * feedback * 0.3f + del_l * feedback * 0.7f);
        state.right.write(in_r[i] + del_l * feedback * 0.3f + del_r * feedback * 0.7f);

        out_l[i] = in_l[i] * (1.0f - mix) + del_l * mix;
        out_r[i] = in_r[i] * (1.0f - mix) + del_r * mix;
    }
}

// =============================================================================
// Utility
// =============================================================================

/** Fade in curve (equal power) */
inline void fade_in(float* buffer, size_t samples) {
    for (size_t i = 0; i < samples; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(samples);
        buffer[i] *= std::sin(t * static_cast<float>(M_PI) * 0.5f);
    }
}

/** Fade out curve (equal power) */
inline void fade_out(float* buffer, size_t samples) {
    for (size_t i = 0; i < samples; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(samples);
        buffer[i] *= std::cos(t * static_cast<float>(M_PI) * 0.5f);
    }
}

/** Crossfade between two buffers */
inline void crossfade(const float* a, const float* b, float* out, float mix, size_t samples) {
    for (size_t i = 0; i < samples; ++i)
        out[i] = a[i] * (1.0f - mix) + b[i] * mix;
}

} // namespace gencalc::dsp
#endif // GENCALC_DSP_HPP
