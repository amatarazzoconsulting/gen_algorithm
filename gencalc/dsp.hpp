// =============================================================================
// gencalc/dsp.hpp — MTL synth / effects / DSP engine (C++20 port of music_text/mtl)
//
// Faithful translation of the Python MTL offline renderer:
//   dsp.py      -> PolyBLEP oscillators, ADSR, RBJ filter w/ 1 kHz modulation,
//                  compressor, tube, overdrive, chorus, granular, delay/reverb
//                  ambience, drum synthesis, EQ, drive, quality oversampling
//   piano.py    -> piano_voice (stiff-string dispersion, hammer, soundboard)
//   acoustic.py -> trumpet / violin / vibes / drawbar organ voices
//   synth1.py   -> Synth1 .sy1 parameter mapping
//   parser.py   -> MTL text grammar (instrument / from / import bank / effects)
//   presets/*   -> acoustic, electronic, organs, hybrid embedded verbatim;
//                  general_midi.mtl & synth1_bank.mtl load unchanged via load_file
//
// New in the C++ edition:
//   * Settings read/written through GenContainer objects (container::ObjectStore,
//     Instrument <-> Row binding, live ParamBinding with revision polling).
//   * Built-in Sequencer (tempo map, tracks, offline render + realtime block API,
//     pattern persistence in GenContainer).
//
// Header-only, standard library only. Part of the GenContainer family.
// (c) 2026 Anthony Matarazzo · MIT
// =============================================================================
#ifndef GENCALC_DSP_HPP
#define GENCALC_DSP_HPP

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

namespace gencalc::dsp {

constexpr double PI = 3.14159265358979323846;
using Buffer  = std::vector<double>;   // internal float64 (like numpy)
using Stereo  = std::vector<Buffer>;   // [channel][sample]
using FBuffer = std::vector<float>;    // export float32 (like the Python API)

struct MtlError : std::runtime_error { using std::runtime_error::runtime_error; };

inline long long pyround(double x) { return static_cast<long long>(std::nearbyint(x)); }
inline Buffer linspace(double a, double b, long n) {
    Buffer v(n);
    if (n == 1) { v[0] = a; return v; }
    for (long i = 0; i < n; ++i) v[i] = a + (b - a) * static_cast<double>(i) / (n - 1);
    return v;
}

// ---------------------------------------------------------------------------
// Deterministic RNG (uniform / normal), seedable like numpy's Generator
// ---------------------------------------------------------------------------
class Rng {
public:
    explicit Rng(std::uint64_t seed = 0x4D544C) : eng_(seed) {}
    double uniform(double lo, double hi) {
        double u = (static_cast<double>(eng_() >> 11) + 0.5) * (1.0 / 9007199254740992.0);
        return lo + (hi - lo) * u;
    }
    double normal() {                                   // Box-Muller, cached spare
        if (have_) { have_ = false; return spare_; }
        double u1 = std::max(uniform(0, 1), 1e-12), u2 = uniform(0, 1);
        double r = std::sqrt(-2.0 * std::log(u1)), a = 2 * PI * u2;
        spare_ = r * std::sin(a); have_ = true;
        return r * std::cos(a);
    }
    Buffer uniform_block(double lo, double hi, long n) { Buffer b(n); for (auto& v : b) v = uniform(lo, hi); return b; }
    Buffer normal_block(long n) { Buffer b(n); for (auto& v : b) v = normal(); return b; }
private:
    std::mt19937_64 eng_; double spare_ = 0; bool have_ = false;
};

// ---------------------------------------------------------------------------
// Pitch (dsp.frequency): "c4", "f#3", "bb2" -> Hz, A4 = 440
// ---------------------------------------------------------------------------
inline const std::vector<std::string>& drums() {
    static const std::vector<std::string> d = {"kick","snare","clap","hihat","hat",
        "closed_hat","open_hat","tom","cymbal","ride","perc"};
    return d;
}
inline bool is_drum(std::string_view p) { for (auto& d : drums()) if (d == p) return true; return false; }
inline double midi_to_freq(int note) { return 440.0 * std::pow(2.0, (note - 69) / 12.0); }
inline double frequency(std::string_view pitch) {
    if (pitch.size() < 2) throw MtlError("invalid pitch '" + std::string(pitch) + "'");
    static const std::map<char,int> semi = {{'c',0},{'d',2},{'e',4},{'f',5},{'g',7},{'a',9},{'b',11}};
    char letter = static_cast<char>(std::tolower(static_cast<unsigned char>(pitch[0])));
    auto it = semi.find(letter);
    if (it == semi.end()) throw MtlError("invalid pitch '" + std::string(pitch) + "'");
    int s = it->second; std::size_t pos = 1;
    if (pitch[1] == '#') { s += 1; pos = 2; }
    else if (pitch[1] == 'b') { s -= 1; pos = 2; }
    int octave = std::stoi(std::string(pitch.substr(pos)));
    return midi_to_freq((octave + 1) * 12 + s);
}

// ---------------------------------------------------------------------------
// Biquads: RBJ low/high-pass (dsp._coefficients) + scipy-compatible Butterworth
// (bilinear transform with pre-warping), SOS cascades.
// ---------------------------------------------------------------------------
struct Biquad { double b0=1,b1=0,b2=0,a1=0,a2=0; };   // a0 normalized to 1

inline Biquad rbj(double cutoff, double rate, double q, bool highpass) {
    double w = 2*PI*cutoff/rate, c = std::cos(w), al = std::sin(w)/(2*q);
    Biquad f; double a0 = 1 + al;
    if (!highpass) { f.b0=(1-c)/2/a0; f.b1=(1-c)/a0; f.b2=f.b0; }
    else           { f.b0=(1+c)/2/a0; f.b1=-(1+c)/a0; f.b2=f.b0; }
    f.a1 = -2*c/a0; f.a2 = (1-al)/a0;
    return f;
}
inline Biquad butter1(double fc, double rate, bool hp) {
    double k = std::tan(PI*fc/rate), n = 1.0/(1+k); Biquad f;
    if (!hp) { f.b0=k*n; f.b1=k*n; } else { f.b0=n; f.b1=-n; }
    f.a1 = (k-1)*n; return f;
}
inline Biquad butter2(double fc, double rate, bool hp) {
    double k = std::tan(PI*fc/rate), k2 = k*k, n = 1.0/(1+std::sqrt(2.0)*k+k2); Biquad f;
    if (!hp) { f.b0=k2*n; f.b1=2*f.b0; f.b2=f.b0; } else { f.b0=n; f.b1=-2*n; f.b2=n; }
    f.a1 = 2*(k2-1)*n; f.a2 = (1-std::sqrt(2.0)*k+k2)*n; return f;
}
inline Biquad butter_bp1(double lo, double hi, double rate) {   // butter(1,[lo,hi],'bandpass')
    double w1 = 2*rate*std::tan(PI*lo/rate), w2 = 2*rate*std::tan(PI*hi/rate);
    double bw = w2-w1, w02 = w1*w2, c = 2*rate, den = c*c + bw*c + w02; Biquad f;
    f.b0 = bw*c/den; f.b1 = 0; f.b2 = -f.b0;
    f.a1 = 2*(w02-c*c)/den; f.a2 = (c*c-bw*c+w02)/den; return f;
}
inline std::vector<Biquad> butter(int order, double fc, double rate, bool hp) {
    if (order == 1) return {butter1(fc,rate,hp)};
    if (order == 2) return {butter2(fc,rate,hp)};
    if (order == 3) return {butter1(fc,rate,hp), butter2(fc,rate,hp)};
    throw MtlError("butter order 1..3 supported");
}
inline Buffer sosfilt(const std::vector<Biquad>& sos, const Buffer& x) {
    Buffer y = x;
    for (const auto& f : sos) {
        double z1 = 0, z2 = 0;
        for (std::size_t i = 0; i < y.size(); ++i) {
            double in = y[i], out = f.b0*in + z1;
            z1 = f.b1*in - f.a1*out + z2;
            z2 = f.b2*in - f.a2*out;
            y[i] = out;
        }
    }
    return y;
}
inline Buffer biquad_filt(const Biquad& f, const Buffer& x) { return sosfilt({f}, x); }

// ---------------------------------------------------------------------------
// resample_poly: scipy-compatible FIR (Kaiser beta 5, half_len 10*max), zero
// padding, integer up/down. Direct polyphase evaluation with delay compensation.
// ---------------------------------------------------------------------------
inline double bessel_i0(double x) {
    double sum = 1, term = 1;
    for (int k = 1; k < 64; ++k) { term *= (x*x/4)/(static_cast<double>(k)*k); sum += term; if (term < 1e-16*sum) break; }
    return sum;
}
inline Buffer resample_poly(const Buffer& x, int up, int down) {
    if (up <= 0 || down <= 0) throw MtlError("resample ratios must be positive");
    if (up == down || x.empty()) return x;
    long max_rate = std::max(up, down), half_len = 10*max_rate, ntaps = 2*half_len + 1;
    double fc = 1.0/max_rate, beta = 5.0, i0b = bessel_i0(beta);
    Buffer h(ntaps);
    for (long n = 0; n < ntaps; ++n) {
        double m = static_cast<double>(n - half_len);
        double sinc = (m == 0.0) ? 1.0 : std::sin(PI*fc*m)/(PI*fc*m);
        double t = (ntaps > 1) ? 2.0*n/(ntaps-1) - 1.0 : 0.0;
        double win = bessel_i0(beta*std::sqrt(std::max(0.0, 1-t*t)))/i0b;
        h[n] = up*fc*sinc*win;
    }
    long nx = static_cast<long>(x.size()), n_out = (nx*up + down - 1)/down;
    Buffer y(n_out, 0.0);
    for (long n = 0; n < n_out; ++n) {
        long t = n*down + half_len, k0 = t % up; double acc = 0;
        for (long k = k0; k < ntaps; k += up) {
            long j = (t - k)/up;
            if (j >= 0 && j < nx) acc += h[k]*x[j];
        }
        y[n] = acc;
    }
    return y;
}

// ---------------------------------------------------------------------------
// FFT convolution (signal.fftconvolve, mode='full')
// ---------------------------------------------------------------------------
inline void fft(std::vector<std::complex<double>>& a, bool inverse) {
    std::size_t n = a.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (std::size_t len = 2; len <= n; len <<= 1) {
        double ang = 2*PI/static_cast<double>(len)*(inverse ? 1 : -1);
        std::complex<double> wl(std::cos(ang), std::sin(ang));
        for (std::size_t i = 0; i < n; i += len) {
            std::complex<double> w(1, 0);
            for (std::size_t k = 0; k < len/2; ++k) {
                auto u = a[i+k], v = a[i+k+len/2]*w;
                a[i+k] = u+v; a[i+k+len/2] = u-v; w *= wl;
            }
        }
    }
    if (inverse) for (auto& v : a) v /= static_cast<double>(n);
}
inline Buffer fftconvolve_full(const Buffer& a, const Buffer& b) {
    if (a.empty() || b.empty()) return {};
    std::size_t need = a.size()+b.size()-1, n = 1;
    while (n < need) n <<= 1;
    std::vector<std::complex<double>> fa(n), fb(n);
    for (std::size_t i = 0; i < a.size(); ++i) fa[i] = a[i];
    for (std::size_t i = 0; i < b.size(); ++i) fb[i] = b[i];
    fft(fa,false); fft(fb,false);
    for (std::size_t i = 0; i < n; ++i) fa[i] *= fb[i];
    fft(fa,true);
    Buffer out(need);
    for (std::size_t i = 0; i < need; ++i) out[i] = fa[i].real();
    return out;
}

// Fraction.limit_denominator (continued fractions)
inline std::pair<long,long> limit_denominator(double value, long max_den) {
    long p0=0,q0=1,p1=1,q1=0; double x = value;
    for (;;) {
        long a = static_cast<long>(std::floor(x)), q2 = q0 + a*q1;
        if (q2 > max_den) break;
        long p2 = p0 + a*p1;
        p0=p1; q0=q1; p1=p2; q1=q2;
        double frac = x - static_cast<double>(a);
        if (frac == 0.0) break;
        x = 1.0/frac;
    }
    if (q1 == 0) return {p1, 1};
    long k = (max_den - q0)/q1, pb = p0 + k*p1, qb = q0 + k*q1;
    double e1 = std::fabs(value - static_cast<double>(p1)/q1);
    double e2 = std::fabs(value - static_cast<double>(pb)/(qb ? qb : 1));
    if (qb > 0 && qb <= max_den && e2 < e1) return {pb, qb};
    return {p1, q1};
}

// ---------------------------------------------------------------------------
// Instrument — mirrors model.Instrument field-for-field (defaults preserved)
// ---------------------------------------------------------------------------
struct Instrument {
    std::string name;
    std::string engine = "synth";
    std::string waveform = "sine";
    double attack = 0.005, decay = 0.12, sustain = 0.65, release = 0.15;
    double cutoff = 12000.0, resonance = 0.707;
    std::string filter_type = "lowpass";
    int unison = 1; double detune = 0.01, drive = 0.0;
    double reverb = 0.0, reverb_seconds = 1.5;
    double delay = 0.0, delay_time = 0.25, feedback = 0.3;
    double lfo_rate = 0.0, lfo_depth = 0.0;
    std::optional<int> program;
    std::array<double,9> drawbars = {8,8,8,0,0,0,0,0,0};
    double rotary = 0.8, percussion = 0.15;
    double vibrato_rate = 5.5, vibrato_depth = 0.003;
    std::string sample_path; std::string root_pitch = "c4";
    double hammer = 0.5, soundboard = 0.35, string_detune = 0.7, pedal = 0.0, stereo_width = 0.65;
    std::string sample_map; std::string reverb_type = "hall";
    double tube_drive = 0.0, tube_bias = 0.5, tube_mix = 1.0;
    double overdrive_drive = 0.0, overdrive_tone = 5000.0, overdrive_mix = 1.0;
    double compressor_threshold = 1.0, compressor_ratio = 1.0, compressor_attack = 0.01,
           compressor_release = 0.1, compressor_makeup = 1.0;
    double chorus_rate = 0.0, chorus_depth = 0.002, chorus_mix = 0.0;
    double eq_low = 1.0, eq_mid = 1.0, eq_high = 1.0;
    std::string sf2_path, sf2_preset;
    std::vector<std::string> layers; std::vector<double> layer_balance;
    std::string oscillator2_waveform; double oscillator2_level = 0.0;
    int oscillator2_semitones = 0; double oscillator2_detune = 0.0;
    double grain_size = 0.08, grain_density = 12.0, grain_spray = 0.0, grain_pitch = 0.0, grain_mix = 0.0;
};

// ---------------------------------------------------------------------------
// Oscillators (dsp.oscillator + _blep) and ADSR (dsp.envelope)
// ---------------------------------------------------------------------------
inline Buffer blep(const Buffer& phase, double step) {
    Buffer r(phase.size(), 0.0);
    for (std::size_t i = 0; i < phase.size(); ++i) {
        double p = phase[i];
        if (p < step) { double x = p/step; r[i] = 2*x - x*x - 1; }
        else if (p > 1-step) { double x = (p-1)/step; r[i] = x*x + 2*x + 1; }
    }
    return r;
}
inline Buffer oscillator(const std::string& wave, double freq, long count, double rate, double phase_offset = 0.0) {
    Buffer out(count, 0.0);
    if (freq >= rate/2) return out;
    double step = freq/rate;
    Buffer phase(count);
    for (long i = 0; i < count; ++i) phase[i] = std::fmod(i*step + phase_offset, 1.0);
    if (wave == "sine") {
        for (long i = 0; i < count; ++i) out[i] = std::sin(2*PI*phase[i]);
    } else if (wave == "saw") {
        Buffer b = blep(phase, step);
        for (long i = 0; i < count; ++i) out[i] = 2*phase[i] - 1 - b[i];
    } else if (wave == "square") {
        Buffer b1 = blep(phase, step), ph2(count);
        for (long i = 0; i < count; ++i) ph2[i] = std::fmod(phase[i]+0.5, 1.0);
        Buffer b2 = blep(ph2, step);
        for (long i = 0; i < count; ++i) out[i] = (phase[i] < 0.5 ? 1.0 : -1.0) + b1[i] - b2[i];
    } else {                                            // band-limited triangle
        int hmax = std::min(64, static_cast<int>(std::ceil(rate/(2*freq))));
        for (int h = 1; h < hmax; h += 2) {
            double sign = (((h-1)/2) % 2 == 0) ? 1.0 : -1.0;
            double amp = sign/(static_cast<double>(h)*h);
            for (long i = 0; i < count; ++i) out[i] += amp*std::sin(2*PI*phase[i]*h);
        }
        for (auto& v : out) v *= 8/(PI*PI);
    }
    return out;
}
inline Buffer envelope(long count, long gate_samples, const Instrument& inst, double rate) {
    Buffer level(count);
    double attack = std::max(inst.attack, 0.001), decay = std::max(inst.decay, 1.0/rate);
    for (long i = 0; i < count; ++i) {
        double t = static_cast<double>(i)/rate;
        level[i] = (t < attack) ? t/attack
            : inst.sustain + (1-inst.sustain)*std::exp(-5*std::max(t-attack,0.0)/decay);
    }
    long gate = std::min(gate_samples, count-1), rc = count - gate;
    if (rc > 0) {
        double g = level[gate];
        for (long i = 0; i < rc; ++i) {
            double ramp = (rc == 1) ? 1.0 : 1.0 - static_cast<double>(i)/(rc-1);
            level[gate+i] = g*ramp*ramp;
        }
    }
    return level;
}

// ---------------------------------------------------------------------------
// Effects (dsp._filter / _compressor / _tube / _overdrive / _chorus / _granular)
// ---------------------------------------------------------------------------
inline Buffer modulated_filter(const Buffer& x, double rate, const Instrument& inst,
                               long start_sample, const std::function<double(double)>& curve) {
    double limit = rate*0.45; bool hp = inst.filter_type == "highpass";
    if (!curve && inst.lfo_depth == 0.0)
        return biquad_filt(rbj(std::min(inst.cutoff, limit), rate, inst.resonance, hp), x);
    Buffer out(x.size());
    long step = std::max(1LL, pyround(rate/1000.0)), n = static_cast<long>(x.size());
    double x1=0,x2=0,y1=0,y2=0;
    for (long off = 0; off < n; off += step) {
        long seglen = std::min(step, n-off);
        double time = (start_sample + off + seglen/2.0)/rate;
        double cutoff = curve ? curve(time) : inst.cutoff;
        cutoff += inst.lfo_depth*std::sin(2*PI*inst.lfo_rate*time);
        cutoff = std::clamp(cutoff, 20.0, limit);
        Biquad f = rbj(cutoff, rate, inst.resonance, hp);
        double z1 = f.b1*x1 + f.b2*x2 - f.a1*y1 - f.a2*y2;
        double z2 = f.b2*x1 - f.a2*y1;
        for (long i = 0; i < seglen; ++i) {
            double in = x[off+i], o = f.b0*in + z1;
            z1 = f.b1*in - f.a1*o + z2; z2 = f.b2*in - f.a2*o;
            out[off+i] = o;
        }
        if (seglen > 1) { x2 = x[off+seglen-2]; y2 = out[off+seglen-2]; }
        else { x2 = x1; y2 = y1; }
        x1 = x[off+seglen-1]; y1 = out[off+seglen-1];
    }
    return out;
}
inline Buffer compressor(const Buffer& x, double rate, const Instrument& inst) {
    if (inst.compressor_ratio <= 1.0) return x;
    double thr = inst.compressor_threshold;
    long attack = std::max(1LL, pyround(inst.compressor_attack*rate));
    long release = std::max(1LL, pyround(inst.compressor_release*rate));
    Buffer out(x.size()); double state = 1.0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        double det = std::fabs(x[i]), gain = 1.0;
        if (det > thr && det > 0.0) gain = (thr*std::pow(det/thr, 1.0/inst.compressor_ratio))/det;
        gain = std::clamp(gain, 0.0, 1.0);
        double coeff = 1.0 - ((gain < state) ? 1.0/attack : 1.0/release);
        state = (i == 0) ? gain : coeff*state + (1-coeff)*gain;
        out[i] = x[i]*state*inst.compressor_makeup;
    }
    return out;
}
inline Buffer tube(const Buffer& x, const Instrument& inst) {
    if (inst.tube_drive <= 0.0) return x;
    double asym = inst.tube_bias*0.12, base = std::tanh(asym);
    Buffer out(x.size());
    for (std::size_t i = 0; i < x.size(); ++i) {
        double wet = std::tanh(x[i]*(1+inst.tube_drive) + asym) - base;
        out[i] = x[i]*(1-inst.tube_mix) + wet*inst.tube_mix;
    }
    return out;
}
inline Buffer overdrive(const Buffer& x, double rate, const Instrument& inst) {
    if (inst.overdrive_drive <= 0.0) return x;
    Buffer wet(x.size());
    for (std::size_t i = 0; i < x.size(); ++i) wet[i] = std::tanh(x[i]*(1+inst.overdrive_drive*3));
    wet = biquad_filt(butter2(std::min(inst.overdrive_tone, rate*0.45), rate, false), wet);
    Buffer out(x.size());
    for (std::size_t i = 0; i < x.size(); ++i) out[i] = x[i]*(1-inst.overdrive_mix) + wet[i]*inst.overdrive_mix;
    return out;
}
inline Buffer chorus(const Buffer& x, double rate, const Instrument& inst) {
    if (inst.chorus_mix <= 0.0 || inst.chorus_rate <= 0.0) return x;
    long n = static_cast<long>(x.size()); Buffer out(n);
    for (long i = 0; i < n; ++i) {
        double t = i/rate;
        double delay = inst.chorus_depth*(1 + std::sin(2*PI*inst.chorus_rate*t));
        long s = pyround(delay*rate), src = i - s;
        double wet = (src >= 0) ? x[src] : 0.0;
        out[i] = x[i]*(1-inst.chorus_mix) + wet*inst.chorus_mix;
    }
    return out;
}
inline Stereo granular(const Stereo& src, double rate, const Instrument& inst, Rng& rng) {
    if (inst.grain_mix <= 0.0 || src.empty() || src[0].empty()) return src;
    long len = static_cast<long>(src[0].size());
    long grain_size = std::max(16LL, pyround(inst.grain_size*rate));
    long hop = std::max(1LL, pyround(rate/inst.grain_density)), half = grain_size/2;
    Buffer window(grain_size);
    for (long i = 0; i < grain_size; ++i)
        window[i] = (grain_size == 1) ? 1.0 : 0.5 - 0.5*std::cos(2*PI*i/(grain_size-1));
    double ratio = std::pow(2.0, inst.grain_pitch/12.0);
    std::size_t ch = src.size();
    Stereo result(ch, Buffer(len, 0.0)); Buffer weights(len, 0.0);
    for (long center = 0; center < len; center += hop) {
        long jitter = pyround(rng.uniform(-inst.grain_spray, inst.grain_spray)*rate);
        long grain_start = center - half;
        long dest_start = std::max(0LL, grain_start), dest_end = std::min(len, grain_start + grain_size);
        if (dest_end <= dest_start) continue;
        long window_start = dest_start - grain_start;
        for (long d = dest_start; d < dest_end; ++d) {
            long pos = d - center;
            double sp = std::clamp(static_cast<double>(center+jitter) + pos*ratio, 0.0, static_cast<double>(len-1));
            long i0 = static_cast<long>(std::floor(sp)), i1 = std::min(i0+1, len-1);
            double frac = sp - i0, w = window[window_start + (d - dest_start)];
            for (std::size_t c = 0; c < ch; ++c)
                result[c][d] += (src[c][i0]*(1-frac) + src[c][i1]*frac)*w;
            weights[d] += w;
        }
    }
    Stereo wet = src, out(ch, Buffer(len));
    for (long d = 0; d < len; ++d)
        if (weights[d] > 1e-8)
            for (std::size_t c = 0; c < ch; ++c) wet[c][d] = result[c][d]/weights[d];
    for (std::size_t c = 0; c < ch; ++c)
        for (long d = 0; d < len; ++d)
            out[c][d] = src[c][d]*(1-inst.grain_mix) + wet[c][d]*inst.grain_mix;
    return out;
}
inline Buffer granular_mono(const Buffer& x, double rate, const Instrument& inst, Rng& rng) {
    if (inst.grain_mix <= 0.0) return x;
    return granular({x}, rate, inst, rng)[0];
}

// ---------------------------------------------------------------------------
// Ambience (dsp.ambience): finite delay echo train + deterministic FIR reverb
// ---------------------------------------------------------------------------
inline Buffer ambience(Buffer audio, const Instrument& inst, double rate, Rng& rng) {
    if (inst.delay > 0.0) {
        long step = std::max(1LL, pyround(inst.delay_time*rate));
        long repeats = std::min(static_cast<long>(3.0*rate/step), 64LL);
        long len = static_cast<long>(audio.size());
        Buffer dry = audio, out(len + repeats*step, 0.0);
        for (long i = 0; i < len; ++i) out[i] = dry[i]*(1-inst.delay);
        for (long r = 1; r <= repeats; ++r) {
            double gain = inst.delay*std::pow(inst.feedback, r-1);
            if (gain < 0.001) break;
            for (long i = 0; i < len; ++i) out[r*step+i] += dry[i]*gain;
        }
        audio = std::move(out);
    }
    if (inst.reverb > 0.0) {
        static const std::map<std::string,double> decay = {{"room",10},{"hall",8},{"cathedral",5.5},
            {"plate",7},{"spring",9},{"chamber",9},{"ambient",6.5},{"shimmer",5.2}};
        static const std::map<std::string,double> pre = {{"room",.005},{"hall",.015},{"cathedral",.035},
            {"plate",.008},{"spring",.020},{"chamber",.012},{"ambient",.050},{"shimmer",.060}};
        static const std::map<std::string,double> cut = {{"room",7000},{"hall",6000},{"cathedral",5000},
            {"plate",8000},{"spring",3500},{"chamber",6500},{"ambient",4500},{"shimmer",9000}};
        const std::string& ty = inst.reverb_type;
        double dec = decay.count(ty) ? decay.at(ty) : 8.0;
        double pd  = pre.count(ty) ? pre.at(ty) : .015;
        double cf  = cut.count(ty) ? cut.at(ty) : 6000.0;
        long count = pyround(inst.reverb_seconds*rate);
        Buffer impulse(count);
        for (long i = 0; i < count; ++i) {
            double t = static_cast<double>(i)/rate;
            impulse[i] = rng.normal()*std::exp(-t*(dec/inst.reverb_seconds));
        }
        long p = pyround(pd*rate);
        for (long i = 0; i < p && i < count; ++i) impulse[i] = 0.0;
        impulse = biquad_filt(butter2(std::min(cf, rate*0.4), rate, false), impulse);
        if (ty == "spring") {
            long sh = pyround(0.023*rate); Buffer rolled(count);
            for (long i = 0; i < count; ++i) rolled[i] = impulse[(i - sh + count) % count];
            for (long i = 0; i < count; ++i) impulse[i] += 0.35*rolled[i];
        } else if (ty == "shimmer") {
            Buffer sh = resample_poly(resample_poly(impulse, 2, 1), 1, 2);
            for (long i = 0; i < count; ++i) {
                double s = (i < static_cast<long>(sh.size())) ? sh[i] : 0.0;
                impulse[i] = 0.75*impulse[i] + 0.25*s;
            }
        }
        double energy = 0; for (double v : impulse) energy += v*v;
        double norm = std::max(std::sqrt(energy), 1e-12);
        for (double& v : impulse) v /= norm;
        Buffer wet = fftconvolve_full(audio, impulse);
        Buffer out(wet.size(), 0.0);
        for (std::size_t i = 0; i < audio.size(); ++i) out[i] = audio[i]*(1-inst.reverb);
        for (std::size_t i = 0; i < wet.size(); ++i) out[i] += wet[i]*inst.reverb*0.4;
        audio = std::move(out);
    }
    return audio;
}

// ---------------------------------------------------------------------------
// Voices: drum (dsp._drum), piano (piano.py), acoustic (acoustic.py)
// ---------------------------------------------------------------------------
inline Buffer drum_voice(const Instrument& inst, double rate, Rng& rng) {
    std::string name = inst.name;
    if (name == "hat" || name == "closed_hat") name = "hihat";
    static const std::map<std::string,double> durations = {{"kick",.75},{"snare",.4},{"clap",.3},
        {"hihat",.12},{"open_hat",.6},{"tom",.55},{"cymbal",1.5},{"ride",1.2},{"perc",.25}};
    double base = durations.count(name) ? durations.at(name) : 0.5;
    double duration = std::min(3.0, base*std::max(0.5, inst.decay/0.12));
    long n = pyround(duration*rate);
    Buffer t(n), noise = rng.uniform_block(-1, 1, n), audio(n, 0.0);
    for (long i = 0; i < n; ++i) t[i] = static_cast<double>(i)/rate;
    if (name == "kick" || name == "tom") {
        double low = name=="kick"?48:110, high = name=="kick"?155:230, tau = name=="kick"?.028:.025;
        double env = name=="kick"?8:12;
        for (long i = 0; i < n; ++i) {
            double tt = t[i];
            double phase = 2*PI*(low*tt + (high-low)*tau*(1-std::exp(-tt/tau)));
            audio[i] = std::sin(phase)*std::exp(-tt*env) + 0.12*noise[i]*std::exp(-tt*450);
            if (name=="kick") audio[i] += 0.10*std::sin(2*PI*920*tt)*std::exp(-tt*180)
                                       + 0.07*std::sin(2*PI*64*tt)*std::exp(-tt*5);
            else              audio[i] += 0.08*std::sin(2*PI*330*tt)*std::exp(-tt*25);
        }
    } else if (name == "snare" || name == "clap") {
        Buffer high = biquad_filt(butter2(1200, rate, true), noise);
        for (long i = 0; i < n; ++i) {
            double tt = t[i];
            if (name=="snare")
                audio[i] = 0.75*high[i]*std::exp(-tt*22) + 0.35*std::sin(2*PI*185*tt)*std::exp(-tt*35);
            else {
                double e = 0.38*(std::exp(-tt*95) + std::exp(-(tt-.012)*(tt-.012)*18000)
                                 + std::exp(-(tt-.024)*(tt-.024)*18000));
                audio[i] = 0.8*high[i]*e;
            }
        }
    } else {
        Buffer high = sosfilt(butter(3, std::min(6500.0, rate*0.35), rate, true), noise);
        double dec = (name=="hihat") ? 55 : 7;
        for (long i = 0; i < n; ++i) audio[i] = high[i]*std::exp(-t[i]*dec);
    }
    for (long i = 0; i < n; ++i) audio[i] *= std::min(t[i]/0.0008, 1.0);
    return audio;
}

inline Buffer piano_voice(const Instrument& inst, double freq, const Buffer& t, double rate,
                          Rng& rng, double velocity, double gate_seconds) {
    long n = static_cast<long>(t.size());
    double stiffness = 0.00008 + 0.00035*std::pow(freq/440.0, 1.4);
    double brightness = 3.5 + 24*std::pow(velocity, 1.5)*(0.5 + inst.hammer);
    double detuning = std::pow(2.0, inst.string_detune/1200.0) - 1.0;
    int strings = freq < 130 ? 1 : freq < 260 ? 2 : 3;
    Buffer audio(n, 0.0);
    for (int k = 1; k <= 96; ++k) {
        double partial = freq*k*std::sqrt((1 + stiffness*k*k)/(1 + stiffness));
        if (partial*(1+detuning) >= 0.45*rate) break;
        double weight = (0.4 + 0.6*std::fabs(std::sin(PI*k*0.137)))*std::exp(-k/brightness)/std::pow(k, 1.15);
        double damping = 0.3 + 0.23*std::pow(freq/220.0, 0.65) + 0.018*std::pow(k, 1.45)*std::pow(freq/220.0, 0.3);
        double coupling = rng.uniform(0.94, 1.06);
        for (long i = 0; i < n; ++i) {
            double phase = 2*PI*partial*t[i];
            double decay = 0.72*std::exp(-t[i]*damping) + 0.28*std::exp(-t[i]*(damping*3+2));
            double mode;
            if (strings == 1) mode = std::sin(phase);
            else if (strings == 2) mode = std::sin(phase)*std::cos(phase*detuning*coupling*0.5);
            else mode = std::sin(phase)*(1 + 2*std::cos(phase*detuning*coupling))/3.0;
            audio[i] += mode*weight*decay;
        }
    }
    Buffer noise = rng.normal_block(n);
    noise = biquad_filt(butter_bp1(std::min(600.0, rate*0.05), std::min(6500.0, rate*0.4), rate), noise);
    for (long i = 0; i < n; ++i)
        audio[i] += noise[i]*(0.005 + 0.055*velocity*velocity)*std::exp(-t[i]*(160 - 60*inst.hammer));
    static const std::pair<double,double> res[] = {{98,.6},{185,1},{310,.7},{520,.4}};
    for (auto& rg : res) {
        if (rg.first >= 0.45*rate) continue;
        for (long i = 0; i < n; ++i)
            audio[i] += inst.soundboard*0.045*rg.second*std::sin(2*PI*rg.first*t[i])*std::exp(-t[i]*(12 + rg.first/50));
    }
    if (gate_seconds >= 0.0)
        for (long i = 0; i < n; ++i)
            if (t[i] >= gate_seconds)
                audio[i] += noise[i]*0.012*(1-inst.pedal)*std::exp(-(t[i]-gate_seconds)*95);
    for (auto& v : audio) v *= 0.95;
    return audio;
}

inline Buffer acoustic_voice(const Instrument& inst, double freq, const Buffer& t, double rate, Rng& rng, double velocity) {
    long n = static_cast<long>(t.size());
    Buffer audio(n, 0.0), phase(n);
    for (long i = 0; i < n; ++i) {
        double vib = inst.vibrato_depth*(1 - std::exp(-t[i]*5));
        phase[i] = 2*PI*freq*t[i] - freq*vib/inst.vibrato_rate*std::cos(2*PI*inst.vibrato_rate*t[i]);
    }
    if (inst.engine == "organ") {
        static const double ratios[9] = {0.5,1.5,1,2,3,4,5,6,8};
        double weights[9], sum = 0;
        for (int k = 0; k < 9; ++k) {
            weights[k] = (std::pow(10.0, inst.drawbars[k]*3/20.0) - 1)/(std::pow(10.0, 24.0/20.0) - 1);
            sum += weights[k];
        }
        for (int k = 0; k < 9; ++k) {
            if (freq*ratios[k] >= rate*0.45) continue;
            for (long i = 0; i < n; ++i) audio[i] += weights[k]*std::sin(phase[i]*ratios[k]);
        }
        double norm = std::max(1.0, std::sqrt(sum));
        for (auto& v : audio) v /= norm;
        if (freq*3 < rate*0.45)
            for (long i = 0; i < n; ++i) audio[i] += inst.percussion*std::sin(phase[i]*3)*std::exp(-t[i]*12);
        Buffer click = rng.uniform_block(-1, 1, n);
        for (long i = 0; i < n; ++i) audio[i] += 0.025*click[i]*std::exp(-t[i]*220);
        for (long i = 0; i < n; ++i) audio[i] *= 1 - 0.12*std::sin(2*PI*inst.rotary*t[i]);
        for (auto& v : audio) v *= 0.7;
        return audio;
    }
    if (inst.engine == "vibes") {
        static const double parts[3][3] = {{1,1,.7},{4,.2,2},{9.2,.06,5}};
        for (auto& p : parts) {
            if (freq*p[0] >= rate*0.45) continue;
            for (long i = 0; i < n; ++i) audio[i] += p[1]*std::sin(2*PI*freq*p[0]*t[i])*std::exp(-t[i]*p[2]);
        }
        for (long i = 0; i < n; ++i) audio[i] *= 0.82 + 0.18*std::sin(2*PI*inst.vibrato_rate*t[i]);
        for (auto& v : audio) v *= 0.75;
        return audio;
    }
    int limit = std::min(48, static_cast<int>(rate*0.45/(freq*(1+inst.vibrato_depth))));
    for (int k = 1; k <= limit; ++k) {
        if (inst.engine == "trumpet") {
            double formant = 1 + 0.8*std::exp(-std::pow((k*freq-1500)/900.0, 2));
            for (long i = 0; i < n; ++i) {
                double bright = 3 + velocity*12*(1-std::exp(-t[i]*35));
                double weight = std::exp(-k/bright)/std::sqrt(static_cast<double>(k));
                audio[i] += weight*formant*std::sin(phase[i]*k);
            }
        } else {                                        // violin / cello / viola
            double weight = 1.0/std::pow(k, 1.25);
            double formant = 0.65 + 0.6*std::exp(-std::pow((k*freq-500)/280.0, 2))
                                  + 0.5*std::exp(-std::pow((k*freq-2600)/1100.0, 2));
            for (long i = 0; i < n; ++i) audio[i] += weight*formant*std::sin(phase[i]*k);
        }
    }
    Buffer noise = rng.uniform_block(-1, 1, n);
    noise = biquad_filt(butter1(1500, rate, true), noise);
    double ng = inst.engine=="trumpet" ? 0.025 : 0.045;
    for (long i = 0; i < n; ++i) audio[i] += noise[i]*ng*(1-std::exp(-t[i]*30));
    double scale = inst.engine=="trumpet" ? 0.38 : 0.5;
    for (auto& v : audio) v *= scale;
    return audio;
}

// ---------------------------------------------------------------------------
// Insert chain + WAV loader + engine hooks
// ---------------------------------------------------------------------------
inline Buffer apply_insert_chain(Buffer audio, const Instrument& inst, double rate,
                                 long start_sample, const std::function<double(double)>& curve) {
    audio = modulated_filter(audio, rate, inst, start_sample, curve);
    if (inst.eq_low != 1.0 || inst.eq_mid != 1.0 || inst.eq_high != 1.0) {
        Buffer low = biquad_filt(butter2(250, rate, false), audio);
        Buffer high = biquad_filt(butter2(4000, rate, true), audio);
        for (std::size_t i = 0; i < audio.size(); ++i) {
            double mid = audio[i] - low[i] - high[i];
            audio[i] = low[i]*inst.eq_low + mid*inst.eq_mid + high[i]*inst.eq_high;
        }
    }
    audio = compressor(audio, rate, inst);
    audio = tube(audio, inst);
    audio = overdrive(audio, rate, inst);
    audio = chorus(audio, rate, inst);
    if (inst.drive > 0.0) {
        double norm = std::tanh(1 + inst.drive);
        for (auto& v : audio) v = std::tanh(v*(1+inst.drive))/norm;
    }
    return audio;
}

struct WavData { Stereo channels; std::uint32_t rate = 44100; };
inline WavData read_wav(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw MtlError("cannot open wav " + path);
    auto rd4 = [&]{ char b[4]; f.read(b,4); return std::string(b,4); };
    auto u32 = [&]{ unsigned char b[4]; f.read((char*)b,4);
        return std::uint32_t(b[0])|(std::uint32_t(b[1])<<8)|(std::uint32_t(b[2])<<16)|(std::uint32_t(b[3])<<24); };
    auto u16 = [&]{ unsigned char b[2]; f.read((char*)b,2); return std::uint16_t(b[0])|(std::uint16_t(b[1])<<8); };
    if (rd4() != "RIFF") throw MtlError("not RIFF"); u32();
    if (rd4() != "WAVE") throw MtlError("not WAVE");
    std::uint16_t fmt=0, ch=0, bits=0; std::uint32_t sr=0; std::vector<char> data;
    while (f) {
        std::string id = rd4(); if (!f) break;
        std::uint32_t sz = u32();
        if (id == "fmt ") { fmt=u16(); ch=u16(); sr=u32(); u32(); u16(); bits=u16(); if (sz>16) f.seekg(sz-16, std::ios::cur); }
        else if (id == "data") { data.resize(sz); f.read(data.data(), sz); }
        else f.seekg(sz + (sz&1), std::ios::cur);
    }
    if (ch == 0 || sr == 0 || bits == 0) throw MtlError("bad wav " + path);
    WavData w; w.rate = sr; w.channels.resize(ch);
    std::size_t bytes = bits/8, frames = data.size()/(ch*bytes);
    for (auto& c : w.channels) c.resize(frames);
    for (std::size_t i = 0; i < frames; ++i)
        for (int c = 0; c < ch; ++c) {
            std::size_t off = (i*ch + c)*bytes; double v = 0;
            if (fmt == 3 && bits == 32) { float fv; std::memcpy(&fv, data.data()+off, 4); v = fv; }
            else if (bits == 16) { short s = short(std::uint16_t((unsigned char)data[off])|(std::uint16_t((unsigned char)data[off+1])<<8)); v = s/32768.0; }
            else if (bits == 24) { int s = int((unsigned char)data[off])|(int((unsigned char)data[off+1])<<8)|(int((signed char)data[off+2])<<16); v = s/8388608.0; }
            else if (bits == 32) { int s; std::memcpy(&s, data.data()+off, 4); v = s/2147483648.0; }
            w.channels[c][i] = v;
        }
    return w;
}

struct Instrument;  // (already defined above)
struct EngineHooks {
    // Asset engines plug in here (multisampler / soundfont / custom sample loader).
    std::function<Stereo(const Instrument&, const std::string& pitch, int count, int rate, Rng&, double velocity)> multisampler;
    std::function<Buffer(const Instrument&, const std::string& pitch, double gate, int rate, double velocity)> soundfont;
    std::function<WavData(const std::string& path)> sample_loader;   // overrides built-in WAV reader
};
inline EngineHooks& hooks() { static EngineHooks h; return h; }

inline Buffer load_sample_mono(const std::string& path, int target_rate) {
    WavData w = hooks().sample_loader ? hooks().sample_loader(path) : read_wav(path);
    if (w.channels.empty()) return {};
    Buffer mono(w.channels[0].size(), 0.0);
    for (auto& c : w.channels) for (std::size_t i = 0; i < mono.size(); ++i) mono[i] += c[i];
    for (auto& v : mono) v /= static_cast<double>(w.channels.size());
    if (static_cast<int>(w.rate) != target_rate) {
        auto nd = limit_denominator(static_cast<double>(target_rate)/w.rate, 4096);
        mono = resample_poly(mono, static_cast<int>(nd.first), static_cast<int>(nd.second));
    }
    return mono;
}

// ---------------------------------------------------------------------------
// Bank + MTL text parser (parser.py) + embedded presets + Synth1 mapping
// ---------------------------------------------------------------------------
class Bank {
public:
    std::unordered_map<std::string, Instrument> instruments;
    const Instrument* find(const std::string& name) const {
        auto it = instruments.find(name);
        return it == instruments.end() ? nullptr : &it->second;
    }
    void add(Instrument inst) { instruments[inst.name] = std::move(inst); }
    void load_file(const std::string& path, double bpm = 120.0);   // defined after parser
    void load_text(const std::string& text, double bpm = 120.0);
};

namespace detail {
inline std::vector<std::string> tokenize(const std::string& line) {
    std::vector<std::string> out; std::string cur; bool inq = false;
    for (char c : line) {
        if (c == '"') { inq = !inq; continue; }
        if (!inq && (c == ' ' || c == '\t')) { if (!cur.empty()) { out.push_back(cur); cur.clear(); } }
        else cur += c;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}
inline double plain_number(const std::string& tok) {
    auto slash = tok.find('/');
    if (slash != std::string::npos)
        return std::stod(tok.substr(0, slash))/std::stod(tok.substr(slash+1));
    return std::stod(tok);
}
inline double seconds(const std::string& tok) {
    if (tok.size() > 2 && tok.substr(tok.size()-2) == "ms") return std::stod(tok.substr(0, tok.size()-2))/1000.0;
    if (!tok.empty() && tok.back() == 's') return std::stod(tok.substr(0, tok.size()-1));
    return plain_number(tok);
}
inline double hz(const std::string& tok) {
    if (tok.size() > 2 && tok.substr(tok.size()-2) == "hz") return std::stod(tok.substr(0, tok.size()-2));
    return plain_number(tok);
}
inline double db_to_lin(const std::string& tok) {
    std::string v = tok;
    if (v.size() > 2 && v.substr(v.size()-2) == "db") v = v.substr(0, v.size()-2);
    return std::pow(10.0, std::stod(v)/20.0);
}
inline double clampd(double v, double lo, double hi) { return std::clamp(v, lo, hi); }

inline void apply_property(Instrument& inst, const std::vector<std::string>& a, double bpm) {
    if (a.empty()) return;
    const std::string& key = a[0];
    auto val = [&](std::size_t i) { return a.at(i); };
    auto has = [&](std::size_t n) { return a.size() >= n; };
    if (key == "type" && has(2)) {
        std::string e = val(1);
        if (e == "wavetable" || e == "virtual_analog") e = "synth";
        inst.engine = e;
    } else if (key == "oscillator" && has(2)) {
        inst.waveform = val(1);
        for (std::size_t i = 2; i + 1 < a.size(); i += 2) {
            if (a[i] == "unison") inst.unison = static_cast<int>(clampd(plain_number(a[i+1]), 1, 8));
            else if (a[i] == "detune") inst.detune = clampd(plain_number(a[i+1]), 0, 0.1);
        }
    } else if (key == "oscillator2" && has(2)) {
        inst.oscillator2_waveform = val(1);
        for (std::size_t i = 2; i + 1 < a.size(); i += 2) {
            if (a[i] == "level") inst.oscillator2_level = clampd(plain_number(a[i+1]), 0, 1);
            else if (a[i] == "transpose") inst.oscillator2_semitones = static_cast<int>(clampd(plain_number(a[i+1]), -48, 48));
            else if (a[i] == "detune") inst.oscillator2_detune = clampd(plain_number(a[i+1]), 0, 0.1);
        }
    } else if (key == "envelope") {
        for (std::size_t i = 1; i + 1 < a.size(); i += 2) {
            if (a[i] == "attack") inst.attack = seconds(a[i+1]);
            else if (a[i] == "decay") inst.decay = seconds(a[i+1]);
            else if (a[i] == "release") inst.release = seconds(a[i+1]);
            else if (a[i] == "sustain") inst.sustain = clampd(plain_number(a[i+1]), 0, 1);
        }
    } else if (key == "filter" && has(4)) {
        inst.filter_type = val(1);
        inst.cutoff = clampd(hz(val(3)), 20, 96000);
        if (has(6)) inst.resonance = clampd(plain_number(val(5)), 0.1, 10);
    } else if (key == "lfo" && has(7)) {
        std::string rate = val(2);
        if (rate.find('/') != std::string::npos) {          // rhythmic fraction of a whole note
            double frac = plain_number(rate);
            inst.lfo_rate = bpm/(240.0*frac);
        } else inst.lfo_rate = clampd(hz(rate), 0.01, 30);
        inst.lfo_depth = clampd(hz(val(6)), 0, 96000);
    } else if (key == "distortion" && has(2)) {
        static const std::map<std::string,double> levels = {{"none",0},{"light",1},{"medium",2},{"heavy",4}};
        inst.drive = levels.count(val(1)) ? levels.at(val(1)) : clampd(plain_number(val(1)), 0, 8);
    } else if (key == "delay" && has(7)) {
        inst.delay_time = clampd(seconds(val(2)), 1e-4, 3);
        inst.feedback = clampd(plain_number(val(4)), 0, 0.9);
        inst.delay = clampd(plain_number(val(6)), 0, 1);
    } else if (key == "reverb" && has(4)) {
        static const std::map<std::string,double> secs = {{"room",.6},{"hall",1.5},{"cathedral",3},
            {"plate",1.8},{"spring",1.2},{"chamber",1},{"ambient",2.5},{"shimmer",3.5}};
        inst.reverb_type = val(1);
        inst.reverb = clampd(plain_number(val(3)), 0, 1);
        if (secs.count(val(1))) inst.reverb_seconds = secs.at(val(1));
    } else if (key == "chorus") {
        for (std::size_t i = 1; i + 1 < a.size(); i += 2) {
            if (a[i] == "rate") inst.chorus_rate = clampd(hz(a[i+1]), 0.01, 30);
            else if (a[i] == "depth") inst.chorus_depth = clampd(seconds(a[i+1]), 0, 0.02);
            else if (a[i] == "mix") inst.chorus_mix = clampd(plain_number(a[i+1]), 0, 1);
        }
    } else if (key == "compressor") {
        for (std::size_t i = 1; i + 1 < a.size(); i += 2) {
            if (a[i] == "threshold") inst.compressor_threshold = db_to_lin(a[i+1]);
            else if (a[i] == "ratio") inst.compressor_ratio = clampd(plain_number(a[i+1]), 1, 100);
            else if (a[i] == "attack") inst.compressor_attack = seconds(a[i+1]);
            else if (a[i] == "release") inst.compressor_release = seconds(a[i+1]);
            else if (a[i] == "makeup") inst.compressor_makeup = db_to_lin(a[i+1]);
        }
    } else if (key == "tube") {
        for (std::size_t i = 1; i + 1 < a.size(); i += 2) {
            if (a[i] == "drive") inst.tube_drive = clampd(plain_number(a[i+1]), 0, 20);
            else if (a[i] == "bias") inst.tube_bias = clampd(plain_number(a[i+1]), 0, 1);
            else if (a[i] == "mix") inst.tube_mix = clampd(plain_number(a[i+1]), 0, 1);
        }
    } else if (key == "overdrive") {
        for (std::size_t i = 1; i + 1 < a.size(); i += 2) {
            if (a[i] == "drive") inst.overdrive_drive = clampd(plain_number(a[i+1]), 0, 20);
            else if (a[i] == "tone") inst.overdrive_tone = clampd(hz(a[i+1]), 200, 96000);
            else if (a[i] == "mix") inst.overdrive_mix = clampd(plain_number(a[i+1]), 0, 1);
        }
    } else if (key == "equalizer" && has(7)) {
        inst.eq_low = clampd(plain_number(val(2)), 0, 4);
        inst.eq_mid = clampd(plain_number(val(4)), 0, 4);
        inst.eq_high = clampd(plain_number(val(6)), 0, 4);
    } else if (key == "granular") {
        for (std::size_t i = 1; i + 1 < a.size(); i += 2) {
            if (a[i] == "size") inst.grain_size = clampd(seconds(a[i+1]), 0.005, 0.5);
            else if (a[i] == "density") inst.grain_density = clampd(hz(a[i+1]), 1, 200);
            else if (a[i] == "spray") inst.grain_spray = clampd(seconds(a[i+1]), 0, 2);
            else if (a[i] == "pitch") inst.grain_pitch = clampd(plain_number(a[i+1]), -24, 24);
            else if (a[i] == "mix") inst.grain_mix = clampd(plain_number(a[i+1]), 0, 1);
        }
    } else if (key == "layers" && has(2)) {
        inst.layers.assign(a.begin()+1, a.end()); inst.engine = "layered";
    } else if (key == "layer_balance" && has(2)) {
        inst.layer_balance.clear();
        for (std::size_t i = 1; i < a.size(); ++i) inst.layer_balance.push_back(clampd(plain_number(a[i]), 0, 1));
    } else if ((key=="hammer"||key=="soundboard"||key=="pedal"||key=="stereo_width") && has(2)) {
        double v = clampd(plain_number(val(1)), 0, 1);
        if (key=="hammer") inst.hammer=v; else if (key=="soundboard") inst.soundboard=v;
        else if (key=="pedal") inst.pedal=v; else inst.stereo_width=v;
    } else if (key == "string_detune" && has(2)) inst.string_detune = clampd(plain_number(val(1)), 0, 10);
    else if (key == "program" && has(2)) inst.program = static_cast<int>(plain_number(val(1)));
    else if (key == "drawbars" && has(10)) {
        for (int i = 0; i < 9; ++i) inst.drawbars[i] = clampd(plain_number(val(1+i)), 0, 8);
    } else if (key == "rotary" && has(2)) inst.rotary = clampd(plain_number(val(1)), 0, 10);
    else if (key == "percussion" && has(2)) inst.percussion = clampd(plain_number(val(1)), 0, 1);
    else if (key == "vibrato" && has(5)) {
        inst.vibrato_rate = clampd(hz(val(2)), 0.1, 12);
        inst.vibrato_depth = clampd(plain_number(val(4)), 0, 0.02);
    } else if (key == "root" && has(2)) inst.root_pitch = val(1);
    else if (key == "sample" && has(2)) { inst.sample_path = val(1); inst.engine = "sampler"; }
    else {                                              // free-form descriptors (parser._describe)
        for (auto& w : a) {
            if (w=="warm") inst.cutoff=900; else if (w=="dark"||w=="deep") inst.cutoff=500;
            else if (w=="bright"||w=="airy"||w=="sharp") inst.cutoff=10000;
            else if (w=="soft"||w=="gentle"||w=="smooth") inst.attack=0.03;
            else if (w=="short") { inst.decay=0.06; inst.release=0.05; }
            else if (w=="long") { inst.decay=0.5; inst.release=0.6; }
            else if (w=="punchy") { inst.attack=0.001; inst.decay=0.25; }
            else if (w=="distorted"||w=="gritty"||w=="aggressive") inst.drive=2.0;
        }
    }
}
} // namespace detail

// Embedded preset banks (verbatim from mtl/presets/*.mtl)
inline const char* bank_acoustic() { return R"MTL(
instrument concert_trumpet
    type trumpet
    envelope attack 35ms decay 170ms sustain 0.82 release 180ms
    filter lowpass cutoff 9000hz resonance 0.65
    vibrato rate 5.3hz depth 0.0025
    reverb room mix 0.08
instrument solo_violin
    type violin
    envelope attack 110ms decay 250ms sustain 0.85 release 280ms
    filter lowpass cutoff 8200hz resonance 0.6
    vibrato rate 5.8hz depth 0.004
    reverb hall mix 0.10
instrument studio_vibes
    type vibes
    envelope attack 2ms decay 800ms sustain 0.75 release 900ms
    filter lowpass cutoff 10000hz
    vibrato rate 5.5hz depth 0
    reverb room mix 0.10
instrument acoustic_piano
    type piano
    envelope attack 1ms decay 40ms sustain 1 release 350ms
    filter lowpass cutoff 14000hz
    hammer 0.5
    soundboard 0.35
    string_detune 0.7
instrument felt_keys from acoustic_piano
    envelope attack 8ms decay 180ms sustain 0.74 release 650ms
    hammer 0.18
    soundboard 0.58
    string_detune 0.35
    pedal 0.12
    filter lowpass cutoff 7200hz
instrument silver_grand from acoustic_piano
    envelope attack 1ms decay 60ms sustain 0.92 release 420ms
    hammer 0.82
    soundboard 0.62
    string_detune 1.1
    stereo_width 0.9
instrument honey_upright from acoustic_piano
    envelope attack 4ms decay 80ms sustain 0.8 release 240ms
    hammer 0.36
    soundboard 0.72
    string_detune 1.6
    stereo_width 0.42
    filter lowpass cutoff 6200hz
instrument dusky_trumpet from concert_trumpet
    envelope attack 70ms decay 220ms sustain 0.72 release 260ms
    filter lowpass cutoff 5400hz resonance 0.8
    vibrato rate 4.8hz depth 0.0014
    reverb room mix 0.12
instrument bright_fanfare from concert_trumpet
    envelope attack 12ms decay 140ms sustain 0.88 release 220ms
    filter lowpass cutoff 12000hz resonance 0.48
    vibrato rate 5.7hz depth 0.0032
    reverb hall mix 0.14
instrument willow_violin from solo_violin
    envelope attack 180ms decay 350ms sustain 0.78 release 500ms
    filter lowpass cutoff 6100hz resonance 0.52
    vibrato rate 5.1hz depth 0.0025
    reverb hall mix 0.18
instrument amber_cello
    type violin
    envelope attack 220ms decay 400ms sustain 0.9 release 650ms
    filter lowpass cutoff 3900hz resonance 0.72
    vibrato rate 4.4hz depth 0.0018
    reverb room mix 0.13
instrument reed_viola
    type violin
    envelope attack 95ms decay 280ms sustain 0.82 release 380ms
    filter lowpass cutoff 5200hz resonance 0.88
    vibrato rate 5.5hz depth 0.003
    reverb room mix 0.1
instrument cloud_vibes from studio_vibes
    envelope attack 18ms decay 1200ms sustain 0.48 release 1100ms
    filter lowpass cutoff 7600hz resonance 0.55
    vibrato rate 4.8hz depth 0.0007
    reverb hall mix 0.22
instrument bell_vibes from studio_vibes
    envelope attack 1ms decay 550ms sustain 0.3 release 700ms
    filter lowpass cutoff 14500hz resonance 0.42
    vibrato rate 6.2hz depth 0.001
    reverb plate mix 0.14
instrument nylon_pluck
    type pluck
    envelope attack 2ms decay 420ms sustain 0.22 release 260ms
    filter lowpass cutoff 6800hz resonance 0.55
    reverb room mix 0.09
instrument cedar_pluck
    type pluck
    envelope attack 8ms decay 800ms sustain 0.34 release 480ms
    filter lowpass cutoff 4200hz resonance 0.42
    chorus rate 0.18hz depth 0.0015 mix 0.12
    reverb hall mix 0.14
)MTL"; }

inline const char* bank_electronic() { return R"MTL(
instrument velvet_pad
    oscillator saw unison 5 detune 0.007
    filter lowpass cutoff 2600hz resonance 0.65
    envelope attack 300ms decay 700ms sustain 0.65 release 1100ms
    reverb hall mix 0.20
instrument focused_sub
    oscillator sine
    envelope attack 6ms decay 120ms sustain 0.8 release 80ms
    filter lowpass cutoff 350hz
instrument cutting_lead
    oscillator saw unison 5 detune 0.012
    envelope attack 5ms decay 200ms sustain 0.65 release 180ms
    filter lowpass cutoff 6500hz resonance 0.8
    delay time 0.25s feedback 0.3 mix 0.16
instrument moving_bass
    oscillator square unison 3 detune 0.008
    filter lowpass cutoff 1200hz resonance 0.9
    lfo rate 1/8 target filter.cutoff depth 900hz
    distortion medium
instrument glass_sub
    type synth
    oscillator sine unison 1
    oscillator2 triangle level 0.18 transpose -12
    filter lowpass cutoff 240hz resonance 0.55
    envelope attack 8ms decay 140ms sustain 0.82 release 90ms
    compressor threshold -12db ratio 2.2 attack 12ms release 110ms
instrument ember_bass
    type synth
    oscillator saw unison 2 detune 0.004
    oscillator2 sine level 0.52 transpose -12
    filter lowpass cutoff 680hz resonance 0.92
    envelope attack 3ms decay 210ms sustain 0.68 release 120ms
    distortion light
instrument amber_pulse
    type synth
    oscillator square unison 2 detune 0.003
    filter lowpass cutoff 2400hz resonance 0.75
    envelope attack 4ms decay 190ms sustain 0.48 release 130ms
    lfo rate 1/8 target filter.cutoff depth 420hz
instrument prism_stab
    type synth
    oscillator saw unison 4 detune 0.012
    oscillator2 square level 0.2 transpose 12
    filter lowpass cutoff 4300hz resonance 0.82
    envelope attack 2ms decay 260ms sustain 0.28 release 160ms
    chorus rate 0.42hz depth 0.002 mix 0.16
instrument linen_chord
    type synth
    oscillator triangle unison 4 detune 0.009
    oscillator2 sine level 0.22 transpose 7
    filter lowpass cutoff 3100hz resonance 0.55
    envelope attack 110ms decay 620ms sustain 0.68 release 900ms
    chorus rate 0.2hz depth 0.003 mix 0.28
    reverb hall mix 0.18
instrument ion_drive
    type synth
    oscillator saw unison 3 detune 0.006
    oscillator2 noise level 0.08 transpose 0
    filter lowpass cutoff 7200hz resonance 0.68
    envelope attack 5ms decay 180ms sustain 0.62 release 210ms
    overdrive drive 2.4 tone 5400hz mix 0.32
    delay time 0.25s feedback 0.24 mix 0.14
instrument cobalt_fm
    type fm
    filter lowpass cutoff 7800hz resonance 0.42
    envelope attack 6ms decay 720ms sustain 0.34 release 520ms
    chorus rate 0.28hz depth 0.002 mix 0.18
    reverb plate mix 0.16
instrument orbit_bell
    type fm
    filter lowpass cutoff 11500hz resonance 0.38
    envelope attack 1ms decay 980ms sustain 0.16 release 850ms
    delay time 0.375s feedback 0.22 mix 0.18
    reverb shimmer mix 0.2
instrument vapor_sweep
    type synth
    oscillator saw unison 5 detune 0.016
    oscillator2 triangle level 0.24 transpose 12 detune 0.004
    filter lowpass cutoff 1800hz resonance 0.72
    envelope attack 450ms decay 850ms sustain 0.7 release 1500ms
    lfo rate 1/2 target filter.cutoff depth 1150hz
    chorus rate 0.12hz depth 0.004 mix 0.34
    reverb hall mix 0.24
instrument graphite_keys
    type fm
    filter lowpass cutoff 5200hz resonance 0.62
    envelope attack 2ms decay 360ms sustain 0.28 release 260ms
    overdrive drive 1.25 tone 3600hz mix 0.16
    reverb room mix 0.1
instrument radio_static
    type synth
    oscillator noise unison 1
    oscillator2 sine level 0.12 transpose 7
    filter highpass cutoff 820hz resonance 1.1
    envelope attack 60ms decay 700ms sustain 0.42 release 950ms
    granular size 80ms density 18hz spray 120ms pitch 5 mix 0.18
    delay time 0.5s feedback 0.3 mix 0.16
instrument velvet_sequence
    type synth
    oscillator triangle unison 2 detune 0.006
    oscillator2 square level 0.16 transpose 12
    filter lowpass cutoff 5100hz resonance 0.64
    envelope attack 12ms decay 440ms sustain 0.42 release 280ms
    lfo rate 1/16 target filter.cutoff depth 360hz
    delay time 0.25s feedback 0.18 mix 0.12
)MTL"; }

inline const char* bank_organs() { return R"MTL(
instrument jazz_drawbar
    type organ
    drawbars 8 8 8 0 0 0 0 0 0
    rotary 0.8
    percussion 0.22
    vibrato rate 6hz depth 0.001
    envelope attack 3ms decay 10ms sustain 1 release 45ms
    filter lowpass cutoff 10000hz
instrument rock_drawbar from jazz_drawbar
    drawbars 8 8 8 8 6 4 4 2 1
    rotary 5.8
    distortion light
instrument cathedral_organ from jazz_drawbar
    drawbars 8 0 8 8 0 8 0 0 8
    rotary 0
    percussion 0
    envelope attack 35ms decay 10ms sustain 1 release 550ms
    reverb cathedral mix 0.22
instrument soft_reed_organ from jazz_drawbar
    drawbars 0 0 8 3 6 1 4 0 2
    percussion 0
    rotary 0.4
instrument smoke_wheel from jazz_drawbar
    drawbars 8 7 6 2 0 0 0 0 0
    rotary 2.6
    percussion 0.08
    vibrato rate 5.2hz depth 0.0014
    filter lowpass cutoff 4600hz
    distortion light
instrument bright_leslie from rock_drawbar
    drawbars 8 8 8 7 5 3 2 1 0
    rotary 7.2
    percussion 0.3
    vibrato rate 6.4hz depth 0.002
    overdrive drive 1.5 tone 5200hz mix 0.18
instrument soft_drawbar from jazz_drawbar
    drawbars 4 3 6 0 0 0 0 0 0
    rotary 0.25
    percussion 0
    envelope attack 22ms decay 40ms sustain 0.9 release 160ms
    reverb room mix 0.12
instrument stone_pipe from cathedral_organ
    drawbars 8 0 5 8 2 6 0 0 7
    rotary 0
    envelope attack 90ms decay 20ms sustain 1 release 850ms
    reverb cathedral mix 0.3
instrument peal_organ from cathedral_organ
    drawbars 8 0 8 7 0 5 0 0 8
    envelope attack 28ms decay 15ms sustain 1 release 700ms
    filter lowpass cutoff 7400hz
    reverb cathedral mix 0.34
instrument reed_chapel from soft_reed_organ
    drawbars 0 0 7 4 5 0 2 0 1
    rotary 0.15
    envelope attack 55ms decay 25ms sustain 0.95 release 520ms
    filter lowpass cutoff 5200hz
    reverb hall mix 0.2
instrument pulse_organ from jazz_drawbar
    drawbars 8 8 0 0 0 0 0 0 0
    rotary 4.8
    percussion 0.42
    vibrato rate 6.8hz depth 0.003
    envelope attack 1ms decay 75ms sustain 0.76 release 85ms
instrument dusty_combo from soft_reed_organ
    drawbars 2 5 8 2 0 0 0 0 0
    rotary 1.1
    percussion 0.04
    filter lowpass cutoff 3600hz resonance 0.8
    tube drive 1.6 bias 0.48 mix 0.18
    reverb room mix 0.08
instrument choir_wheel from cathedral_organ
    drawbars 8 0 6 5 4 4 0 0 3
    rotary 0.5
    percussion 0
    vibrato rate 5.3hz depth 0.001
    envelope attack 150ms decay 30ms sustain 1 release 900ms
    reverb hall mix 0.24
instrument glass_stops from cathedral_organ
    drawbars 6 0 0 7 0 6 0 0 8
    rotary 0
    percussion 0
    filter lowpass cutoff 12500hz resonance 0.36
    reverb cathedral mix 0.26
instrument low_fundamental from jazz_drawbar
    drawbars 8 5 3 0 0 0 0 0 0
    rotary 0.35
    percussion 0
    filter lowpass cutoff 1500hz resonance 0.7
    compressor threshold -14db ratio 2.2 attack 12ms release 120ms
instrument rotating_brass from rock_drawbar
    drawbars 8 7 6 6 4 3 2 0 0
    rotary 5.6
    percussion 0.18
    vibrato rate 5.9hz depth 0.0024
    overdrive drive 1.8 tone 6100hz mix 0.2
    reverb room mix 0.1
)MTL"; }

inline const char* bank_hybrid() { return R"MTL(
import bank "electronic"
import bank "acoustic"
import bank "organs"
instrument glass_string
    type synth
    oscillator triangle unison 3 detune 0.004
    oscillator2 sine level 0.28 transpose 12
    filter lowpass cutoff 5200hz resonance 0.7
    envelope attack 35ms decay 900ms sustain 0.62 release 900ms
    chorus rate 0.22hz depth 0.0035 mix 0.32
    reverb hall mix 0.16
instrument layered_sky
    type layered
    layers velvet_pad glass_string
    layer_balance 0.78 0.48
    filter lowpass cutoff 4800hz resonance 0.65
    reverb ambient mix 0.24
    granular size 120ms density 10hz spray 35ms pitch 0 mix 0.08
instrument vector_lead
    oscillator saw unison 4 detune 0.009
    oscillator2 square level 0.18 transpose 12 detune 0.003
    filter lowpass cutoff 6100hz resonance 0.82
    envelope attack 8ms decay 260ms sustain 0.58 release 240ms
    lfo rate 1/8 target filter.cutoff depth 520hz
    overdrive drive 1.8 tone 6200hz mix 0.24
    delay time 0.375s feedback 0.28 mix 0.16
instrument contour_bass
    type synth
    oscillator square unison 2 detune 0.004
    oscillator2 sine level 0.42 transpose -12
    filter lowpass cutoff 980hz resonance 0.88
    envelope attack 4ms decay 180ms sustain 0.7 release 100ms
    compressor threshold -12db ratio 2.5 attack 8ms release 90ms
instrument grain_halo
    oscillator sine unison 2 detune 0.006
    oscillator2 triangle level 0.35 transpose 7
    filter lowpass cutoff 7200hz resonance 0.55
    envelope attack 180ms decay 700ms sustain 0.72 release 1300ms
    granular size 95ms density 15hz spray 90ms pitch 7 mix 0.22
    reverb shimmer mix 0.22
    delay time 0.5s feedback 0.35 mix 0.12
instrument metallic_keys
    type fm
    envelope attack 3ms decay 900ms sustain 0.18 release 600ms
    filter lowpass cutoff 11000hz resonance 0.5
    chorus rate 0.35hz depth 0.0025 mix 0.18
    reverb plate mix 0.18
instrument coral_mallet
    layers studio_vibes cobalt_fm
    layer_balance 0.82 0.42
    envelope attack 12ms decay 800ms sustain 0.52 release 900ms
    reverb hall mix 0.18
instrument felt_circuit
    layers felt_keys velvet_pad
    layer_balance 0.74 0.3
    filter lowpass cutoff 6200hz resonance 0.58
    chorus rate 0.24hz depth 0.002 mix 0.18
instrument brass_mist
    layers dusky_trumpet glass_string
    layer_balance 0.7 0.36
    filter lowpass cutoff 7600hz resonance 0.55
    reverb room mix 0.14
instrument organ_aurora
    layers jazz_drawbar vapor_sweep
    layer_balance 0.72 0.3
    rotary 1.4
    reverb hall mix 0.2
instrument hollow_choir
    layers solo_violin vapor_sweep
    layer_balance 0.7 0.32
    envelope attack 190ms decay 750ms sustain 0.68 release 1200ms
    granular size 110ms density 12hz spray 45ms pitch 0 mix 0.08
instrument copper_tine
    layers acoustic_piano graphite_keys
    layer_balance 0.84 0.34
    filter lowpass cutoff 8400hz resonance 0.5
    chorus rate 0.3hz depth 0.0015 mix 0.12
instrument moon_cello
    layers amber_cello grain_halo
    layer_balance 0.78 0.24
    filter lowpass cutoff 4800hz resonance 0.62
    reverb hall mix 0.21
instrument wire_pluck
    layers nylon_pluck ion_drive
    layer_balance 0.8 0.2
    filter lowpass cutoff 6400hz resonance 0.5
    delay time 0.375s feedback 0.22 mix 0.12
instrument opal_drawbar
    layers cathedral_organ orbit_bell
    layer_balance 0.7 0.28
    rotary 0.35
    reverb cathedral mix 0.2
instrument reed_shimmer
    layers reed_viola cobalt_fm
    layer_balance 0.76 0.28
    filter lowpass cutoff 6600hz resonance 0.62
    chorus rate 0.18hz depth 0.003 mix 0.22
instrument low_tide
    layers focused_sub amber_cello
    layer_balance 0.86 0.24
    filter lowpass cutoff 950hz resonance 0.7
    compressor threshold -12db ratio 2.4 attack 10ms release 100ms
instrument cloud_brass
    layers bright_fanfare grain_halo
    layer_balance 0.78 0.25
    filter lowpass cutoff 8800hz resonance 0.52
    reverb hall mix 0.22
instrument violet_halo
    oscillator triangle unison 4 detune 0.008
    oscillator2 sine level 0.28 transpose 12 detune 0.002
    filter lowpass cutoff 4300hz resonance 0.55
    envelope attack 240ms decay 650ms sustain 0.72 release 1300ms
    chorus rate 0.16hz depth 0.004 mix 0.3
    granular size 120ms density 10hz spray 50ms pitch 5 mix 0.12
instrument tungsten_voice
    oscillator saw unison 3 detune 0.007
    oscillator2 square level 0.16 transpose -12
    filter lowpass cutoff 2700hz resonance 0.8
    envelope attack 24ms decay 320ms sustain 0.62 release 450ms
    overdrive drive 1.4 tone 3200hz mix 0.16
    delay time 0.25s feedback 0.18 mix 0.1
instrument prism_organ
    type organ
    drawbars 8 4 7 3 2 0 0 0 0
    rotary 1.2
    percussion 0.12
    vibrato rate 5.4hz depth 0.0015
    chorus rate 0.28hz depth 0.003 mix 0.22
    reverb plate mix 0.16
instrument granular_lute
    type pluck
    envelope attack 5ms decay 700ms sustain 0.22 release 500ms
    filter lowpass cutoff 5200hz resonance 0.62
    granular size 75ms density 16hz spray 80ms pitch 7 mix 0.16
    delay time 0.5s feedback 0.24 mix 0.14
)MTL"; }

inline const char* builtin_bank_text(const std::string& name) {
    if (name == "acoustic") return bank_acoustic();
    if (name == "electronic") return bank_electronic();
    if (name == "organs") return bank_organs();
    if (name == "hybrid") return bank_hybrid();
    return nullptr;
}

inline void parse_mtl(const std::string& text, Bank& bank, double bpm, int depth = 0) {
    if (depth > 8) throw MtlError("import bank nesting too deep");
    std::istringstream in(text);
    std::string line; Instrument* cur = nullptr;
    while (std::getline(in, line)) {
        auto comment = line.find("//");
        if (comment != std::string::npos) line = line.substr(0, comment);
        auto a = detail::tokenize(line);
        if (a.empty()) continue;
        if (a[0] == "import" && a.size() >= 3 && a[1] == "bank") {
            const char* t = builtin_bank_text(a[2]);
            if (t) parse_mtl(t, bank, bpm, depth+1);
            continue;
        }
        if (a[0] == "instrument" && a.size() >= 2) {
            Instrument inst; inst.name = a[1];
            if (a.size() >= 4 && a[2] == "from") {
                const Instrument* parent = bank.find(a[3]);
                if (!parent) throw MtlError("unknown parent '" + a[3] + "' for " + inst.name);
                inst = *parent; inst.name = a[1];
            }
            bank.add(inst);
            cur = const_cast<Instrument*>(bank.find(a[1]));
            continue;
        }
        if (cur) detail::apply_property(*cur, a, bpm);
    }
}
inline void Bank::load_text(const std::string& text, double bpm) { parse_mtl(text, *this, bpm); }
inline void Bank::load_file(const std::string& path, double bpm) {
    std::ifstream f(path);
    if (!f) throw MtlError("cannot open bank " + path);
    std::stringstream ss; ss << f.rdbuf();
    parse_mtl(ss.str(), *this, bpm);
}
inline Bank builtin_banks(double bpm = 120.0) {
    Bank b;
    parse_mtl(bank_acoustic(), b, bpm);
    parse_mtl(bank_electronic(), b, bpm);
    parse_mtl(bank_organs(), b, bpm);
    parse_mtl(bank_hybrid(), b, bpm);
    return b;
}

// Synth1 .sy1 parameter mapping (synth1.py)
inline Instrument synth1_instrument(const std::string& name, const std::map<int,int>& p) {
    auto get = [&](int k, int d) { auto it = p.find(k); return it == p.end() ? d : it->second; };
    static const std::map<int,std::string> waves = {{0,"sine"},{1,"saw"},{2,"square"},{3,"triangle"}};
    static const char* osc2_waves[4] = {"saw","square","triangle","noise"};
    Instrument inst; inst.name = name; inst.engine = "synth";
    inst.waveform = waves.count(get(0,1)) ? waves.at(get(0,1)) : "saw";
    inst.oscillator2_waveform = osc2_waves[std::min(3, get(76,0)*4/128)];
    inst.oscillator2_level = get(3,0)/127.0;
    inst.unison = std::min(8, std::max(1, static_cast<int>(pyround(1 + get(44,0)*7.0/127))));
    inst.detune = get(45,0)/1270.0;
    inst.cutoff = 20*std::pow(20000.0/20, get(16,110)/127.0);
    inst.resonance = 0.1 + get(17,8)*9.9/127;
    inst.filter_type = get(13,0) >= 64 ? "highpass" : "lowpass";
    inst.drive = get(18,0)*8.0/127;
    if (get(26,0)) {
        inst.delay_time = 0.01 + get(27,24)*1.49/127;
        inst.feedback = get(29,0)*0.85/127;
        inst.delay = get(30,0)/127.0;
    }
    if (get(31,0)) {
        inst.chorus_rate = 0.1 + get(34,32)*4.9/127;
        inst.chorus_depth = 0.0002 + get(33,24)*0.0098/127;
        inst.chorus_mix = get(35,40)/127.0;
    }
    return inst;
}

// ---------------------------------------------------------------------------
// Top-level render (dsp.synthesize / dsp.process_audio)
// ---------------------------------------------------------------------------
struct RenderOptions {
    long start_sample = 0;
    std::function<double(double)> cutoff_curve;
    double velocity = 0.8;
    const Bank* bank = nullptr;     // required for the layered engine
};

inline Buffer process_audio_mono(Buffer audio, const Instrument& inst, int rate, int quality,
                                 Rng& rng, long start_sample, const std::function<double(double)>& curve) {
    int factor = quality <= 2 ? 1 : quality <= 4 ? 2 : 4;
    double r = static_cast<double>(rate)*factor;
    if (factor > 1) audio = resample_poly(audio, factor, 1);
    audio = apply_insert_chain(audio, inst, r, start_sample*factor, curve);
    if (factor > 1) audio = resample_poly(audio, 1, factor);
    audio = granular_mono(audio, inst, rate, rng);
    audio = ambience(audio, inst, rate, rng);
    return audio;
}

inline Buffer render_voice(const Instrument& inst, std::string_view pitch, double gate_seconds,
                           int rate, int quality, Rng& rng, const RenderOptions& opt = {}) {
    int factor = quality <= 2 ? 1 : quality <= 4 ? 2 : 4;
    double irate = static_cast<double>(rate)*factor;
    Buffer audio;
    if (inst.engine == "drum") {
        audio = drum_voice(inst, irate, rng);
    } else if (inst.engine == "layered") {
        if (!opt.bank) throw MtlError("layered engine requires a bank in RenderOptions");
        double release = std::max(inst.release, 0.005);
        long count = std::max(2LL, pyround((gate_seconds + release)*irate));
        audio.assign(count, 0.0);
        for (std::size_t li = 0; li < inst.layers.size(); ++li) {
            const Instrument* child = opt.bank->find(inst.layers[li]);
            if (!child) throw MtlError("unknown layer '" + inst.layers[li] + "'");
            double bal = li < inst.layer_balance.size() ? inst.layer_balance[li] : 1.0;
            Buffer cv = render_voice(*child, pitch, gate_seconds, rate, quality, rng, opt);
            for (long i = 0; i < count && i < static_cast<long>(cv.size()); ++i) audio[i] += bal*cv[i];
        }
        audio = apply_insert_chain(audio, inst, irate, opt.start_sample*factor, opt.cutoff_curve);
        if (factor > 1) audio = resample_poly(audio, 1, factor);
        audio = granular_mono(audio, inst, rate, rng);
        audio = ambience(audio, inst, rate, rng);
        for (auto& v : audio) v *= 0.35;
        return audio;
    } else {
        double release = std::max({inst.release, 0.005,
            (inst.engine=="piano"||inst.engine=="multisampler") ? inst.pedal*2 : 0.0});
        long count = std::max(2LL, pyround((gate_seconds + release)*irate));
        long gate = std::min(pyround(gate_seconds*irate), count-1);
        double freq = is_drum(pitch) ? 0.0 : frequency(pitch);
        Buffer t(count);
        for (long i = 0; i < count; ++i) t[i] = i/irate;
        audio.assign(count, 0.0);
        if (inst.engine == "multisampler") {
            if (!hooks().multisampler) throw MtlError("multisampler engine requires a hook");
            Stereo ms = hooks().multisampler(inst, std::string(pitch), count, static_cast<int>(irate), rng, opt.velocity);
            Buffer mono = ms.empty() ? Buffer(count, 0.0) : ms[0];
            mono.resize(count, 0.0);
            Buffer env = envelope(count, gate, inst, irate);
            for (long i = 0; i < count; ++i) mono[i] *= env[i];
            long fade = std::min(count, pyround(0.005*irate));
            for (long i = 0; i < fade; ++i) {
                double ramp = (fade==1)?1.0:1.0 - static_cast<double>(i)/(fade-1);
                mono[count-fade+i] *= ramp;
            }
            mono = process_audio_mono(mono, inst, static_cast<int>(irate), 1, rng, opt.start_sample*factor, opt.cutoff_curve);
            if (factor > 1) mono = resample_poly(mono, 1, factor);
            for (auto& v : mono) v *= 0.35;
            return mono;
        }
        if (inst.engine == "soundfont") {
            if (!hooks().soundfont) throw MtlError("soundfont engine requires a hook");
            Buffer sf = hooks().soundfont(inst, std::string(pitch), gate_seconds, rate, opt.velocity);
            sf = process_audio_mono(sf, inst, rate, quality, rng, opt.start_sample, opt.cutoff_curve);
            for (auto& v : sf) v *= 0.35;
            return sf;
        }
        if (inst.engine == "piano") {
            audio = piano_voice(inst, freq, t, irate, rng, opt.velocity, gate_seconds);
        } else if (inst.engine=="trumpet"||inst.engine=="violin"||inst.engine=="vibes"||inst.engine=="organ") {
            audio = acoustic_voice(inst, freq, t, irate, rng, opt.velocity);
        } else if (inst.engine == "sampler") {
            Buffer sample = load_sample_mono(inst.sample_path, static_cast<int>(irate));
            double root = frequency(inst.root_pitch);
            auto nd = limit_denominator(root/freq, 4096);
            long need = static_cast<long>(std::ceil(static_cast<double>(count)*nd.second/nd.first)) + 64;
            if (need < static_cast<long>(sample.size())) sample.resize(need);
            sample = resample_poly(sample, static_cast<int>(nd.first), static_cast<int>(nd.second));
            for (long i = 0; i < count && i < static_cast<long>(sample.size()); ++i) audio[i] = sample[i];
        } else if (inst.engine == "pluck" || inst.engine == "bell") {
            std::vector<double> ratios;
            if (inst.engine == "pluck") { for (int r = 1; r < 25; ++r) ratios.push_back(r); }
            else ratios = {1, 2.756, 5.404, 8.933, 13.34, 18.64};
            for (std::size_t k = 0; k < ratios.size(); ++k) {
                double ratio = ratios[k];
                if (freq*ratio >= irate*0.45) continue;
                double damping = 1.5 + ratio*(inst.engine=="pluck" ? 0.45 : 0.12);
                double amp = 1.0/std::pow(static_cast<double>(k+1), 1.4);
                for (long i = 0; i < count; ++i)
                    audio[i] += std::sin(2*PI*freq*ratio*t[i])*std::exp(-t[i]*damping)*amp;
            }
            for (auto& v : audio) v *= 0.65;
        } else if (inst.engine == "fm") {
            double index = std::max(0.0, std::min(2.0, (irate*0.4/freq - 1)/2));
            for (long i = 0; i < count; ++i)
                audio[i] = std::sin(2*PI*freq*t[i] + index*std::exp(-t[i]*3)*std::sin(4*PI*freq*t[i]));
        } else if (inst.waveform == "noise") {
            audio = rng.uniform_block(-1, 1, count);
        } else {
            std::vector<double> offsets = inst.unison > 1 ? linspace(-1, 1, inst.unison) : std::vector<double>{0.0};
            for (std::size_t u = 0; u < offsets.size(); ++u) {
                Buffer o = oscillator(inst.waveform, freq*(1+offsets[u]*inst.detune), count, irate, u*0.137);
                for (long i = 0; i < count; ++i) audio[i] += o[i];
            }
            for (auto& v : audio) v /= inst.unison;
        }
        if (!inst.oscillator2_waveform.empty() && inst.oscillator2_level > 0.0) {
            double f2 = freq*std::pow(2.0, inst.oscillator2_semitones/12.0)*(1+inst.oscillator2_detune);
            Buffer second = oscillator(inst.oscillator2_waveform, f2, count, irate, 0.271);
            for (long i = 0; i < count; ++i)
                audio[i] = (audio[i] + second[i]*inst.oscillator2_level)/(1+inst.oscillator2_level);
        }
        Buffer env = envelope(count, gate, inst, irate);
        for (long i = 0; i < count; ++i) audio[i] *= env[i];
    }
    audio = apply_insert_chain(audio, inst, irate, opt.start_sample*factor, opt.cutoff_curve);
    long fade = std::min(static_cast<long>(audio.size()), std::max(2LL, pyround(0.005*irate)));
    for (long i = 0; i < fade; ++i) {
        double ramp = (fade==1)?1.0:1.0 - static_cast<double>(i)/(fade-1);
        audio[audio.size()-fade+i] *= ramp;
    }
    if (factor > 1) audio = resample_poly(audio, 1, factor);
    audio = granular_mono(audio, inst, rate, rng);
    audio = ambience(audio, inst, rate, rng);
    for (auto& v : audio) v *= 0.35;
    return audio;
}

inline FBuffer synthesize(const Instrument& inst, std::string_view pitch, double gate_seconds,
                          int rate, int quality, Rng& rng, const RenderOptions& opt = {}) {
    Buffer b = render_voice(inst, pitch, gate_seconds, rate, quality, rng, opt);
    FBuffer f(b.size());
    for (std::size_t i = 0; i < b.size(); ++i) f[i] = static_cast<float>(b[i]);
    return f;
}

// process_audio: track insert chain on mono/stereo WAV audio, preserving channels
inline Stereo process_audio(const Stereo& audio, const Instrument& inst, int rate, int quality,
                            Rng& rng, long start_sample = 0, const std::function<double(double)>& curve = {}) {
    int factor = quality <= 2 ? 1 : quality <= 4 ? 2 : 4;
    Stereo channels;
    for (const auto& ch : audio) {
        Buffer c = ch;
        if (factor > 1) c = resample_poly(c, factor, 1);
        c = apply_insert_chain(c, inst, static_cast<double>(rate)*factor, start_sample*factor, curve);
        if (factor > 1) c = resample_poly(c, 1, factor);
        channels.push_back(std::move(c));
    }
    Stereo processed = granular(channels, rate, inst, rng);
    Stereo out;
    for (auto& c : processed) out.push_back(ambience(std::move(c), inst, rate, rng));
    return out;
}

// ---------------------------------------------------------------------------
// GenContainer bindings: settings read/written through container objects
// ---------------------------------------------------------------------------
namespace container {

using Value = std::variant<double, std::int64_t, bool, std::string,
                           std::vector<double>, std::vector<std::string>>;
using Row = std::map<std::string, Value>;

// Abstract GenContainer facade. Wrap your mapdb / UniversalDB / gc_codegen
// component by implementing read/write/revision/list against its tables.
struct ObjectStore {
    virtual ~ObjectStore() = default;
    virtual bool read(std::string_view object, Row& out) = 0;
    virtual void write(std::string_view object, const Row& row) = 0;
    virtual std::uint64_t revision(std::string_view object) = 0;   // change detection
    virtual std::vector<std::string> list(std::string_view prefix) = 0;
};

// Standalone in-memory implementation (also useful for tests / presets).
class MemoryStore : public ObjectStore {
public:
    bool read(std::string_view object, Row& out) override {
        auto it = rows_.find(std::string(object));
        if (it == rows_.end()) return false;
        out = it->second; return true;
    }
    void write(std::string_view object, const Row& row) override {
        rows_[std::string(object)] = row; ++rev_[std::string(object)];
    }
    std::uint64_t revision(std::string_view object) override {
        auto it = rev_.find(std::string(object));
        return it == rev_.end() ? 0 : it->second;
    }
    std::vector<std::string> list(std::string_view prefix) override {
        std::vector<std::string> out;
        for (auto& kv : rows_)
            if (kv.first.rfind(std::string(prefix), 0) == 0) out.push_back(kv.first);
        std::sort(out.begin(), out.end());
        return out;
    }
private:
    std::map<std::string, Row> rows_;
    std::map<std::string, std::uint64_t> rev_;
};

inline double as_double(const Value& v, double d = 0) {
    if (auto p = std::get_if<double>(&v)) return *p;
    if (auto p = std::get_if<std::int64_t>(&v)) return static_cast<double>(*p);
    if (auto p = std::get_if<bool>(&v)) return *p ? 1.0 : 0.0;
    return d;
}
inline std::string as_string(const Value& v, const std::string& d = "") {
    if (auto p = std::get_if<std::string>(&v)) return *p;
    return d;
}

// Instrument <-> Row. Column names match the Python field names exactly, so
// existing GenContainer rows / presets remain compatible.
inline Row instrument_to_row(const Instrument& i) {
    Row r;
    r["name"] = i.name; r["engine"] = i.engine; r["waveform"] = i.waveform;
    r["attack"] = i.attack; r["decay"] = i.decay; r["sustain"] = i.sustain; r["release"] = i.release;
    r["cutoff"] = i.cutoff; r["resonance"] = i.resonance; r["filter_type"] = i.filter_type;
    r["unison"] = static_cast<std::int64_t>(i.unison); r["detune"] = i.detune; r["drive"] = i.drive;
    r["reverb"] = i.reverb; r["reverb_seconds"] = i.reverb_seconds; r["reverb_type"] = i.reverb_type;
    r["delay"] = i.delay; r["delay_time"] = i.delay_time; r["feedback"] = i.feedback;
    r["lfo_rate"] = i.lfo_rate; r["lfo_depth"] = i.lfo_depth;
    if (i.program) r["program"] = static_cast<std::int64_t>(*i.program);
    r["drawbars"] = std::vector<double>(i.drawbars.begin(), i.drawbars.end());
    r["rotary"] = i.rotary; r["percussion"] = i.percussion;
    r["vibrato_rate"] = i.vibrato_rate; r["vibrato_depth"] = i.vibrato_depth;
    r["sample_path"] = i.sample_path; r["root_pitch"] = i.root_pitch;
    r["hammer"] = i.hammer; r["soundboard"] = i.soundboard; r["string_detune"] = i.string_detune;
    r["pedal"] = i.pedal; r["stereo_width"] = i.stereo_width; r["sample_map"] = i.sample_map;
    r["tube_drive"] = i.tube_drive; r["tube_bias"] = i.tube_bias; r["tube_mix"] = i.tube_mix;
    r["overdrive_drive"] = i.overdrive_drive; r["overdrive_tone"] = i.overdrive_tone; r["overdrive_mix"] = i.overdrive_mix;
    r["compressor_threshold"] = i.compressor_threshold; r["compressor_ratio"] = i.compressor_ratio;
    r["compressor_attack"] = i.compressor_attack; r["compressor_release"] = i.compressor_release;
    r["compressor_makeup"] = i.compressor_makeup;
    r["chorus_rate"] = i.chorus_rate; r["chorus_depth"] = i.chorus_depth; r["chorus_mix"] = i.chorus_mix;
    r["eq_low"] = i.eq_low; r["eq_mid"] = i.eq_mid; r["eq_high"] = i.eq_high;
    r["sf2_path"] = i.sf2_path; r["sf2_preset"] = i.sf2_preset;
    r["layers"] = i.layers; r["layer_balance"] = i.layer_balance;
    r["oscillator2_waveform"] = i.oscillator2_waveform; r["oscillator2_level"] = i.oscillator2_level;
    r["oscillator2_semitones"] = static_cast<std::int64_t>(i.oscillator2_semitones);
    r["oscillator2_detune"] = i.oscillator2_detune;
    r["grain_size"] = i.grain_size; r["grain_density"] = i.grain_density; r["grain_spray"] = i.grain_spray;
    r["grain_pitch"] = i.grain_pitch; r["grain_mix"] = i.grain_mix;
    return r;
}
inline void instrument_from_row(Instrument& i, const Row& r) {
    auto D = [&](const char* k, double& dst) { auto it = r.find(k); if (it != r.end()) dst = as_double(it->second, dst); };
    auto S = [&](const char* k, std::string& dst) { auto it = r.find(k); if (it != r.end()) dst = as_string(it->second, dst); };
    S("name", i.name); S("engine", i.engine); S("waveform", i.waveform);
    D("attack", i.attack); D("decay", i.decay); D("sustain", i.sustain); D("release", i.release);
    D("cutoff", i.cutoff); D("resonance", i.resonance); S("filter_type", i.filter_type);
    { auto it = r.find("unison"); if (it != r.end()) i.unison = static_cast<int>(as_double(it->second, i.unison)); }
    D("detune", i.detune); D("drive", i.drive);
    D("reverb", i.reverb); D("reverb_seconds", i.reverb_seconds); S("reverb_type", i.reverb_type);
    D("delay", i.delay); D("delay_time", i.delay_time); D("feedback", i.feedback);
    D("lfo_rate", i.lfo_rate); D("lfo_depth", i.lfo_depth);
    { auto it = r.find("program"); if (it != r.end()) i.program = static_cast<int>(as_double(it->second, 0)); }
    { auto it = r.find("drawbars"); if (it != r.end()) if (auto p = std::get_if<std::vector<double>>(&it->second))
        for (std::size_t k = 0; k < 9 && k < p->size(); ++k) i.drawbars[k] = (*p)[k]; }
    D("rotary", i.rotary); D("percussion", i.percussion);
    D("vibrato_rate", i.vibrato_rate); D("vibrato_depth", i.vibrato_depth);
    S("sample_path", i.sample_path); S("root_pitch", i.root_pitch);
    D("hammer", i.hammer); D("soundboard", i.soundboard); D("string_detune", i.string_detune);
    D("pedal", i.pedal); D("stereo_width", i.stereo_width); S("sample_map", i.sample_map);
    D("tube_drive", i.tube_drive); D("tube_bias", i.tube_bias); D("tube_mix", i.tube_mix);
    D("overdrive_drive", i.overdrive_drive); D("overdrive_tone", i.overdrive_tone); D("overdrive_mix", i.overdrive_mix);
    D("compressor_threshold", i.compressor_threshold); D("compressor_ratio", i.compressor_ratio);
    D("compressor_attack", i.compressor_attack); D("compressor_release", i.compressor_release);
    D("compressor_makeup", i.compressor_makeup);
    D("chorus_rate", i.chorus_rate); D("chorus_depth", i.chorus_depth); D("chorus_mix", i.chorus_mix);
    D("eq_low", i.eq_low); D("eq_mid", i.eq_mid); D("eq_high", i.eq_high);
    S("sf2_path", i.sf2_path); S("sf2_preset", i.sf2_preset);
    { auto it = r.find("layers"); if (it != r.end()) if (auto p = std::get_if<std::vector<std::string>>(&it->second)) i.layers = *p; }
    { auto it = r.find("layer_balance"); if (it != r.end()) if (auto p = std::get_if<std::vector<double>>(&it->second)) i.layer_balance = *p; }
    S("oscillator2_waveform", i.oscillator2_waveform); D("oscillator2_level", i.oscillator2_level);
    { auto it = r.find("oscillator2_semitones"); if (it != r.end()) i.oscillator2_semitones = static_cast<int>(as_double(it->second, 0)); }
    D("oscillator2_detune", i.oscillator2_detune);
    D("grain_size", i.grain_size); D("grain_density", i.grain_density); D("grain_spray", i.grain_spray);
    D("grain_pitch", i.grain_pitch); D("grain_mix", i.grain_mix);
}

// Live control: poll the object's revision and pull changed fields into the
// Instrument each block. push() writes the current instrument back.
class ParamBinding {
public:
    ParamBinding(ObjectStore& store, std::string object, Instrument& target)
        : store_(&store), object_(std::move(object)), target_(&target),
          last_(store.revision(object_)) {}
    bool refresh() {
        std::uint64_t rev = store_->revision(object_);
        if (rev == last_) return false;
        Row row;
        if (store_->read(object_, row)) instrument_from_row(*target_, row);
        last_ = rev;
        return true;
    }
    void push() { store_->write(object_, instrument_to_row(*target_)); last_ = store_->revision(object_); }
private:
    ObjectStore* store_; std::string object_; Instrument* target_; std::uint64_t last_;
};

// Persist a whole bank as container objects: "<prefix>/<instrument name>".
inline void store_bank(ObjectStore& store, const std::string& prefix, const Bank& bank) {
    for (auto& kv : bank.instruments)
        store.write(prefix + "/" + kv.first, instrument_to_row(kv.second));
}
inline void load_bank(ObjectStore& store, const std::string& prefix, Bank& bank) {
    for (const auto& obj : store.list(prefix + "/")) {
        Row row;
        if (store.read(obj, row)) {
            Instrument inst; instrument_from_row(inst, row);
            if (inst.name.empty()) inst.name = obj.substr(prefix.size()+1);
            bank.add(std::move(inst));
        }
    }
}
} // namespace container

// ---------------------------------------------------------------------------
// Built-in Sequencer (tempo map, tracks, offline render + realtime block API,
// pattern persistence in GenContainer)
// ---------------------------------------------------------------------------
struct Note {
    double start = 0.0;        // beats
    double length = 0.25;      // beats
    std::string pitch = "c4";  // "c4", "f#3", or a drum name
    double velocity = 0.8;
    int channel = 0;
};
struct Track {
    std::string instrument;
    double gain = 1.0;
    double pan = 0.0;          // -1 left .. +1 right (equal-power)
    std::vector<Note> notes;
};
struct TempoChange { double beat = 0.0; double bpm = 120.0; };

class Sequencer {
public:
    int sample_rate = 48000;
    int quality = 2;
    double bpm = 120.0;
    std::vector<TempoChange> tempo_map;      // empty -> constant bpm
    std::vector<Track> tracks;
    const Bank* bank = nullptr;
    double loop_start = -1.0, loop_end = -1.0;
    std::uint64_t seed = 0x4D544C;

    // -- tempo map helpers -------------------------------------------------
    double beat_to_seconds(double beat) const {
        if (tempo_map.empty()) return beat*60.0/bpm;
        double sec = 0.0, prev_beat = 0.0, prev_bpm = tempo_map.front().bpm;
        for (std::size_t i = 0; i < tempo_map.size(); ++i) {
            double b = tempo_map[i].beat;
            if (beat <= b) break;
            double end = std::min(beat, (i+1 < tempo_map.size()) ? tempo_map[i+1].beat : beat);
            sec += (end - prev_beat)*60.0/prev_bpm;
            prev_beat = end; prev_bpm = tempo_map[i].bpm;
            if (end >= beat) break;
        }
        if (beat > prev_beat) sec += (beat - prev_beat)*60.0/prev_bpm;
        return sec;
    }
    double total_beats() const {
        double end = 0.0;
        for (auto& t : tracks) for (auto& n : t.notes) end = std::max(end, n.start + n.length);
        return end;
    }

    // -- offline render ----------------------------------------------------
    Stereo render(double tail_seconds = 2.0) const {
        if (!bank) throw MtlError("Sequencer requires a bank");
        double end_sec = beat_to_seconds(total_beats()) + tail_seconds;
        long total = static_cast<long>(std::ceil(end_sec*sample_rate)) + 1;
        Stereo out(2, Buffer(total, 0.0));
        Rng rng(seed);
        for (const auto& track : tracks) {
            const Instrument* inst = bank->find(track.instrument);
            if (!inst) throw MtlError("unknown instrument '" + track.instrument + "'");
            double gl = track.gain*std::cos((track.pan+1)*PI/4);
            double gr = track.gain*std::sin((track.pan+1)*PI/4);
            for (const auto& note : track.notes) {
                double gate = beat_to_seconds(note.start + note.length) - beat_to_seconds(note.start);
                long offset = static_cast<long>(beat_to_seconds(note.start)*sample_rate);
                RenderOptions opt; opt.velocity = note.velocity; opt.bank = bank;
                opt.start_sample = offset;
                Buffer voice = render_voice(*inst, note.pitch, gate, sample_rate, quality, rng, opt);
                for (std::size_t i = 0; i < voice.size(); ++i) {
                    long j = offset + static_cast<long>(i);
                    if (j >= total) break;
                    out[0][j] += voice[i]*gl;
                    out[1][j] += voice[i]*gr;
                }
            }
        }
        return out;
    }

    // -- realtime block API ------------------------------------------------
    void play() { playing_ = true; }
    void stop() { playing_ = false; active_.clear(); }
    void seek(double beats) { position_beats_ = beats; active_.clear(); scheduled_.clear(); }
    double position() const { return position_beats_; }
    bool playing() const { return playing_; }

    // Mix `frames` stereo frames into out (interleaved L,R). Reference
    // implementation: voices are rendered offline at note-on and streamed.
    void process(float* out, std::size_t frames) {
        for (std::size_t i = 0; i < frames*2; ++i) out[i] = 0.0f;
        if (!playing_ || !bank) return;
        double sec_per_beat = 60.0/bpm;
        for (std::size_t f = 0; f < frames; ++f) {
            double beat = position_beats_;
            for (std::size_t ti = 0; ti < tracks.size(); ++ti) {
                const Track& track = tracks[ti];
                const Instrument* inst = bank->find(track.instrument);
                if (!inst) continue;
                double gl = track.gain*std::cos((track.pan+1)*PI/4);
                double gr = track.gain*std::sin((track.pan+1)*PI/4);
                for (std::size_t ni = 0; ni < track.notes.size(); ++ni) {
                    std::string key = std::to_string(ti) + ":" + std::to_string(ni);
                    const Note& note = track.notes[ni];
                    if (beat >= note.start && beat < note.start + note.length && !scheduled_.count(key)) {
                        scheduled_.insert(key);
                        double gate = note.length*sec_per_beat;
                        RenderOptions opt; opt.velocity = note.velocity; opt.bank = bank;
                        Rng rng(seed + ni*131 + ti*17);
                        ActiveVoice av;
                        av.buffer = render_voice(*inst, note.pitch, gate, sample_rate, quality, rng, opt);
                        av.gl = gl; av.gr = gr;
                        active_.push_back(std::move(av));
                    }
                }
            }
            double l = 0, r = 0;
            for (auto it = active_.begin(); it != active_.end();) {
                if (it->pos < it->buffer.size()) {
                    double s = it->buffer[it->pos++];
                    l += s*it->gl; r += s*it->gr; ++it;
                } else it = active_.erase(it);
            }
            out[f*2] = static_cast<float>(l);
            out[f*2+1] = static_cast<float>(r);
            position_beats_ += 1.0/(sample_rate*sec_per_beat);
            if (loop_end > loop_start && position_beats_ >= loop_end) {
                position_beats_ = loop_start; active_.clear(); scheduled_.clear();
            }
        }
    }

    // -- GenContainer pattern persistence ----------------------------------
    // Objects: "<seq>" {bpm,quality,sample_rate}; "<seq>/track/<i>" {instrument,
    // gain,pan}; "<seq>/track/<i>/note/<j>" {start,length,pitch,velocity,channel}.
    void save_pattern(container::ObjectStore& store, const std::string& seq) const {
        container::Row head;
        head["bpm"] = bpm; head["quality"] = static_cast<std::int64_t>(quality);
        head["sample_rate"] = static_cast<std::int64_t>(sample_rate);
        store.write(seq, head);
        for (std::size_t i = 0; i < tracks.size(); ++i) {
            std::string tp = seq + "/track/" + std::to_string(i);
            container::Row tr;
            tr["instrument"] = tracks[i].instrument; tr["gain"] = tracks[i].gain; tr["pan"] = tracks[i].pan;
            store.write(tp, tr);
            for (std::size_t j = 0; j < tracks[i].notes.size(); ++j) {
                const Note& n = tracks[i].notes[j];
                container::Row nr;
                nr["start"] = n.start; nr["length"] = n.length; nr["pitch"] = n.pitch;
                nr["velocity"] = n.velocity; nr["channel"] = static_cast<std::int64_t>(n.channel);
                store.write(tp + "/note/" + std::to_string(j), nr);
            }
        }
    }
    void load_pattern(container::ObjectStore& store, const std::string& seq) {
        container::Row head;
        if (store.read(seq, head)) {
            bpm = container::as_double(head["bpm"], bpm);
            quality = static_cast<int>(container::as_double(head["quality"], quality));
            sample_rate = static_cast<int>(container::as_double(head["sample_rate"], sample_rate));
        }
        tracks.clear();
        for (std::size_t i = 0; ; ++i) {
            std::string tp = seq + "/track/" + std::to_string(i);
            container::Row tr;
            if (!store.read(tp, tr)) break;
            Track t;
            t.instrument = container::as_string(tr["instrument"]);
            t.gain = container::as_double(tr["gain"], 1.0);
            t.pan = container::as_double(tr["pan"], 0.0);
            for (std::size_t j = 0; ; ++j) {
                container::Row nr;
                if (!store.read(tp + "/note/" + std::to_string(j), nr)) break;
                Note n;
                n.start = container::as_double(nr["start"], 0);
                n.length = container::as_double(nr["length"], 0.25);
                n.pitch = container::as_string(nr["pitch"], "c4");
                n.velocity = container::as_double(nr["velocity"], 0.8);
                n.channel = static_cast<int>(container::as_double(nr["channel"], 0));
                t.notes.push_back(n);
            }
            tracks.push_back(std::move(t));
        }
    }

private:
    struct ActiveVoice { Buffer buffer; std::size_t pos = 0; double gl = 1, gr = 1; };
    bool playing_ = false;
    double position_beats_ = 0.0;
    std::vector<ActiveVoice> active_;
    std::map<std::string, bool> scheduled_;
};

} // namespace gencalc::dsp

// Convenience alias: the MTL C++ library lives at gencalc::dsp.
namespace mtl = gencalc::dsp;

#endif // GENCALC_DSP_HPP
