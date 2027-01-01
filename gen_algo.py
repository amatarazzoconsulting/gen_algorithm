#!/usr/bin/env python3
# =============================================================================
# gen_algo.py v1.4.1 — Algorithm compiler -> cppux ABI plugin
# Part of the GenContainer family · (c) 2026 Anthony Matarazzo · MIT
# =============================================================================
from __future__ import annotations
import argparse, hashlib, json, os, platform, re, shlex, shutil, subprocess, sys
from pathlib import Path
from typing import Any, Dict, List, Optional, Set, Tuple
try:
    import yaml
except ImportError:
    print("gen_algo: PyYAML required (pip install pyyaml)", file=sys.stderr)
    sys.exit(10)
VERSION = "1.4.1"
SCHEMA = "genalgo/v1"
PRECISION_TYPES = {"float32","float64","float128","decimal128","arbitrary","bigint"}
STAGE_TYPES = {"script","function","visitor","aggregate","ai_inference","geometry","probability","dsp_node"}
OUTPUT_MODES = {"append","replace","upsert"}
BACKENDS = {"mapdb","memory","sqlite","postgresql","mysql","csv","json","audio_buffer"}
COLUMN_TYPES = {"uuid","text","memo","blob","int","real","bool","date","time","datetime","json",
                "enum","ref","decimal","money","bigint128","bigint256","bigint512","bigint1024","bigint_arbitrary"}
BIGINT_TYPES = {"bigint128","bigint256","bigint512","bigint1024","bigint_arbitrary"}
OPTIMIZE_LEVELS = {"O0","O1","O2","O3","Os","Oz"}
IDENT_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")
PRECISION_CPP = {"float32":"float","float64":"double","float128":"boost::multiprecision::float128",
    "decimal128":"boost::multiprecision::cpp_dec_float_50","arbitrary":"boost::multiprecision::cpp_dec_float_100",
    "bigint":"boost::multiprecision::cpp_int"}
# FIX: <immintrin.h> is x86-only/unrelated to arbitrary precision; modular_arithmetic.hpp does not exist.
PRECISION_INCLUDES = {"float32":[],"float64":[],
    "float128":["#include <boost/multiprecision/float128.hpp>"],
    "decimal128":["#include <boost/multiprecision/cpp_dec_float.hpp>"],
    "arbitrary":["#include <boost/multiprecision/cpp_dec_float.hpp>"],
    "bigint":["#include <boost/multiprecision/cpp_int.hpp>","#include <boost/multiprecision/integer.hpp>"]}
BOOST_PRECISIONS = {"float128","decimal128","arbitrary","bigint"}
LIB_INCLUDES = {"math":"#include <gencalc/math.hpp>","numerics":"#include <gencalc/numerics.hpp>",
    "linalg":"#include <gencalc/linalg.hpp>","signal":"#include <gencalc/signal.hpp>",
    "geometry":"#include <gencalc/geometry.hpp>","probability":"#include <gencalc/probability.hpp>",
    "stats":"#include <gencalc/stats.hpp>","quantum":"#include <gencalc/quantum.hpp>",
    "bigint":"#include <gencalc/bigint.hpp>","crypto":"#include <gencalc/crypto.hpp>",
    "ai":"#include <gencalc/ai.hpp>","parallel":"#include <gencalc/parallel.hpp>",
    "dsp":"#include <gencalc/dsp.hpp>","image":"#include <gencalc/image/types.hpp>",
    "scene":"#include <gencalc/scene/types.hpp>","dispatch":"#include <gencalc/dispatch.hpp>"}

def _reg(sym, sig, ret, desc, dom, params, ex, cpp, lib):
    return {"symbolic":sym,"signature":sig,"returns":ret,"description":desc,"domain":dom,
            "params":params,"example":ex,"cpp":cpp,"lib":lib}
FUNCTION_REGISTRY: Dict[str, dict] = {
 "sqrt":_reg("√x","sqrt(x)","numeric_t","Square root of x.","math",{"x":"radicand"},"r = sqrt(a*a + b*b)","boost::multiprecision::sqrt","math"),
 "abs":_reg("|x|","abs(x)","numeric_t","Absolute value / magnitude.","math",{"x":"value"},"m = abs(v)","boost::multiprecision::abs","math"),
 "pow":_reg("x^n","pow(x, n)","numeric_t","Raise x to power n.","math",{"x":"base","n":"exponent"},"e = pow(f, 2) * hbar","boost::multiprecision::pow","math"),
 "exp":_reg("e^x","exp(x)","numeric_t","Exponential function eˣ.","math",{"x":"exponent"},"d = exp(-lam * t)","boost::multiprecision::exp","math"),
 "log":_reg("ln(x)","log(x)","numeric_t","Natural logarithm.","math",{"x":"argument"},"H = -sum(p * log(p))","boost::multiprecision::log","math"),
 "sin":_reg("sin(θ)","sin(x)","numeric_t","Trigonometric sine.","math",{"x":"radians"},"y = A * sin(w*t)","boost::multiprecision::sin","math"),
 "cos":_reg("cos(θ)","cos(x)","numeric_t","Trigonometric cosine.","math",{"x":"radians"},"x = r * cos(th)","boost::multiprecision::cos","math"),
 "tan":_reg("tan(θ)","tan(x)","numeric_t","Trigonometric tangent.","math",{"x":"radians"},"slope = tan(angle)","boost::multiprecision::tan","math"),
 "integrate":_reg("∫ f dx","integrate(f, domain)","numeric_t","Numerical quadrature. Adaptive Gauss-Kronrod.","calculus",{"f":"integrand","domain":"bounds"},"norm = integrate(|ψ|², [0,L])","gencalc::numerics::integrate","numerics"),
 "differentiate":_reg("df/dx","differentiate(f, x)","numeric_t","Numerical differentiation.","calculus",{"f":"function","x":"variable"},"v = differentiate(pos, t)","gencalc::numerics::differentiate","numerics"),
 "partial":_reg("∂f/∂x","partial(f, x)","numeric_t","Partial derivative.","calculus",{"f":"function","x":"variable"},"gx = partial(V, x)","gencalc::numerics::partial_derivative","numerics"),
 "laplacian":_reg("∇²f","laplacian(f)","numeric_t","Laplacian operator ∇²f.","pde",{"f":"scalar field"},"T = -ℏ²/(2m) * laplacian(ψ)","gencalc::numerics::laplacian","numerics"),
 "divergence":_reg("∇·F","divergence(F)","numeric_t","Divergence of vector field.","vector_calculus",{"F":"vector field"},"src = div(E)","gencalc::numerics::divergence","numerics"),
 "curl":_reg("∇×F","curl(F)","vector_t","Curl of vector field.","vector_calculus",{"F":"vector field"},"B = curl(A)","gencalc::numerics::curl","numerics"),
 "solve":_reg("Ax=b","solve(A, b)","vector_t","Solve linear system Ax=b.","linear_algebra",{"A":"matrix","b":"vector"},"x = solve(K, f)","gencalc::linalg::solve","linalg"),
 "eigenvalues":_reg("λᵢ(M)","eigenvalues(M)","vector_t","Eigenvalues of square matrix.","linear_algebra",{"M":"matrix"},"E = eigenvalues(H)","gencalc::linalg::eigenvalues","linalg"),
 "eigenvectors":_reg("vᵢ(M)","eigenvectors(M)","matrix_t","Eigenvectors as matrix columns.","linear_algebra",{"M":"matrix"},"ψ = eigenvectors(H)","gencalc::linalg::eigenvectors","linalg"),
 "determinant":_reg("det(A)","determinant(A)","numeric_t","Matrix determinant.","linear_algebra",{"A":"matrix"},"J = det(Jac)","gencalc::linalg::determinant","linalg"),
 "inverse":_reg("A⁻¹","inverse(A)","matrix_t","Matrix inverse.","linear_algebra",{"A":"matrix"},"G = inv(H - E*I)","gencalc::linalg::inverse","linalg"),
 "transpose":_reg("Aᵀ","transpose(A)","matrix_t","Matrix transpose.","linear_algebra",{"A":"matrix"},"At = transpose(A)","gencalc::linalg::transpose","linalg"),
 "trace":_reg("Tr(A)","trace(A)","numeric_t","Sum of diagonal elements.","linear_algebra",{"A":"matrix"},"Z = trace(exp(-β*H))","gencalc::linalg::trace","linalg"),
 "dot":_reg("A·B","dot(A, B)","numeric_t","Dot product.","linear_algebra",{"A":"vector","B":"vector"},"w = dot(F, d)","gencalc::geometry::dot_product","geometry"),
 "cross":_reg("A×B","cross(A, B)","vector_t","Cross product (3D).","linear_algebra",{"A":"3-vector","B":"3-vector"},"τ = cross(r, F)","gencalc::geometry::cross_product","geometry"),
 "norm_squared":_reg("|ψ|²","norm_squared(v)","numeric_t","Squared L2 norm.","math",{"v":"vector"},"ρ = norm_squared(ψ)","gencalc::linalg::norm_squared","linalg"),
 "inner_product":_reg("⟨a|O|b⟩","inner_product(bra, op, ket)","numeric_t","Quantum matrix element ⟨a|O|b⟩.","quantum",{"bra":"⟨a|","op":"operator","ket":"|b⟩"},"E = inner_product(ψ, H, ψ)","gencalc::quantum::inner_product","quantum"),
 "expectation_value":_reg("⟨ψ|O|ψ⟩","expectation_value(ψ, O)","numeric_t","Quantum expectation value.","quantum",{"ψ":"state","O":"observable"},"⟨x⟩ = expectation_value(ψ, x_op)","gencalc::quantum::expectation_value","quantum"),
 "commutator":_reg("[A,B]","commutator(A, B)","matrix_t","Commutator AB−BA.","quantum",{"A":"operator","B":"operator"},"[x,p] = commutator(x_op, p_op)","gencalc::quantum::commutator","quantum"),
 "tensor_product":_reg("A⊗B","tensor_product(A, B)","matrix_t","Kronecker/tensor product.","quantum",{"A":"matrix","B":"matrix"},"H = tensor_product(H1, I2)","gencalc::quantum::tensor_product","quantum"),
 "fft":_reg("𝓕{f}","fft(signal)","complex_vector_t","Fast Fourier Transform.","signal",{"signal":"input array"},"spec = fft(ts)","gencalc::signal::fft","signal"),
 "ifft":_reg("𝓕⁻¹{F}","ifft(spectrum)","complex_vector_t","Inverse FFT.","signal",{"spectrum":"frequency array"},"sig = ifft(spec)","gencalc::signal::ifft","signal"),
 "convolve":_reg("f*g","convolve(f, g)","vector_t","Convolution of two signals.","signal",{"f":"signal","g":"kernel"},"out = convolve(s, k)","gencalc::signal::convolve","signal"),
 "distance":_reg("d(a,b)","distance(a, b, metric)","numeric_t","Point distance.","geometry",{"a":"point","b":"point","metric":"name"},"r = distance(a, b, 'euclidean')","gencalc::geometry::distance","geometry"),
 "normalize":_reg("v̂","normalize(v)","vector_t","Unit vector.","geometry",{"v":"vector"},"n = normalize(g)","gencalc::geometry::normalize","geometry"),
 "sample":_reg("X~𝒟","sample(dist, params, n)","vector_t","Random samples from distribution.","probability",{"dist":"name","params":"dist params","n":"count"},"noise = sample('normal', {mean:0,std:1}, 10000)","gencalc::probability::sample","probability"),
 "mean":_reg("μ","mean(data)","numeric_t","Arithmetic mean.","stats",{"data":"dataset"},"μ = mean(E)","gencalc::stats::mean","stats"),
 "variance":_reg("σ²","variance(data)","numeric_t","Sample variance.","stats",{"data":"dataset"},"σ² = var(m)","gencalc::stats::variance","stats"),
 "stddev":_reg("σ","stddev(data)","numeric_t","Standard deviation.","stats",{"data":"dataset"},"σ = stddev(d)","gencalc::stats::stddev","stats"),
 "correlation":_reg("ρ","correlation(X, Y)","numeric_t","Pearson correlation.","stats",{"X":"dataset","Y":"dataset"},"r = corr(T,P)","gencalc::stats::correlation","stats"),
 "sum":_reg("Σ","sum(var, start, end, expr)","numeric_t","Parallel summation.","discrete",{"var":"index","start":"lower","end":"upper","expr":"summand"},"S = sum(i, 0, N, E[i])","gencalc::parallel::parallel_sum","parallel"),
 "reduce":_reg("⊕","reduce(op, values)","numeric_t","Parallel reduction.","parallel",{"op":"operator","values":"dataset"},"total = reduce('sum', vals)","gencalc::parallel::reduce","parallel"),
 "bigint":_reg("ℤ(n)","bigint(value)","bigint_t","Construct arbitrary-precision integer.","bigint",{"value":"numeric or string"},"n = bigint('0xDEAD')","boost::multiprecision::cpp_int","bigint"),
 "bigint_mod":_reg("a mod n","bigint_mod(a, n)","bigint_t","Modular reduction. Constant-time.","bigint",{"a":"dividend","n":"modulus"},"r = bigint_mod(exp_val, mod)","gencalc::bigint::mod","bigint"),
 "bigint_powm":_reg("aᵉ mod n","bigint_powm(base, exp, mod)","bigint_t","Modular exponentiation. Montgomery multiplication.","bigint",{"base":"base","exp":"exponent","mod":"modulus"},"c = bigint_powm(m, e, n)","gencalc::bigint::powm","bigint"),
 "bigint_gcd":_reg("gcd(a,b)","bigint_gcd(a, b)","bigint_t","Greatest common divisor.","bigint",{"a":"integer","b":"integer"},"g = bigint_gcd(n, phi)","gencalc::bigint::gcd","bigint"),
 "bigint_inv_mod":_reg("a⁻¹ mod n","bigint_inv_mod(a, n)","bigint_t","Modular multiplicative inverse.","bigint",{"a":"value","n":"modulus"},"d = bigint_inv_mod(e, phi)","gencalc::bigint::inv_mod","bigint"),
 "bigint_is_prime":_reg("prime?(n)","bigint_is_prime(n, rounds)","bool","Miller-Rabin primality test.","bigint",{"n":"candidate","rounds":"test rounds"},"if bigint_is_prime(c, 40): use(c)","gencalc::bigint::is_prime","bigint"),
 "sha256_bigint":_reg("SHA256ₙ(d)","sha256_bigint(data)","bigint256_t","SHA-256 hash as 256-bit big integer.","crypto",{"data":"input"},"h = sha256_bigint(prev||val)","gencalc::crypto::sha256_bigint","crypto"),
 "hmac_sha512_bigint":_reg("HMAC₅₁₂(k,m)","hmac_sha512_bigint(key, msg)","bigint512_t","HMAC-SHA-512 as 512-bit big integer.","crypto",{"key":"key","msg":"message"},"chain = hmac_sha512_bigint(prev, hash)","gencalc::crypto::hmac_sha512_bigint","crypto"),
 "merkle_root_bigint":_reg("Merkle(d)","merkle_root_bigint(leaves)","bigint256_t","Merkle tree root over bigint leaves.","crypto",{"leaves":"list"},"root = merkle_root_bigint(hashes)","gencalc::crypto::merkle_root_bigint","crypto"),
 "ecdsa_sign_bigint":_reg("Sign(m,k)","ecdsa_sign_bigint(msg, key)","ecdsa_sig_t","ECDSA signature. Returns .r and .s bigint fields.","crypto",{"msg":"hash","key":"private key"},"sig = ecdsa_sign_bigint(hash, priv)","gencalc::crypto::ecdsa_sign_bigint","crypto"),
 "ecdsa_verify_bigint":_reg("Verify(m,r,s,Q)","ecdsa_verify_bigint(msg,r,s,pub)","bool","ECDSA verification.","crypto",{"msg":"hash","r":"r","s":"s","pub":"public key"},"ok = ecdsa_verify_bigint(h, r, s, pub)","gencalc::crypto::ecdsa_verify_bigint","crypto"),
 "infer":_reg("AI(m,x)","infer(channel, input)","tensor_t","AI model inference.","ai",{"channel":"model","input":"data"},"y = infer('pot_v2', desc)","gencalc::ai::infer","ai"),
 "optimize":_reg("argmin","optimize(obj, bounds, method)","opt_result_t","Numerical optimization.","ai",{"obj":"objective","bounds":"bounds","method":"optimizer"},"r = optimize(loss, bounds, 'bayesian')","gencalc::ai::optimize","ai"),
 "polyblep_saw":_reg("saw(t)","polyblep_saw(phase, freq, sr, block_size)","buffer_t","Band-limited sawtooth via PolyBLEP anti-aliasing.","dsp",{"phase":"current phase 0..1","freq":"Hz","sr":"sample rate","block_size":"samples"},"out = polyblep_saw(phase, 440.0, 48000, 256)","gencalc::dsp::polyblep_saw","dsp"),
 "polyblep_square":_reg("sq(t,pw)","polyblep_square(phase, freq, sr, pw, block_size)","buffer_t","Band-limited square/pulse with variable pulse width.","dsp",{"phase":"phase","freq":"Hz","sr":"sample rate","pw":"pulse width 0.01–0.99","block_size":"samples"},"out = polyblep_square(ph, 220.0, 48000, 0.25, 256)","gencalc::dsp::polyblep_square","dsp"),
 "svf_process":_reg("SVF(x,fc,Q)","svf_process(input, cutoff, resonance, sr, state)","(lp, bp, hp)","State Variable Filter. Multimode 2-pole LP/BP/HP/notch. Resonance-safe.","dsp",{"input":"audio buffer","cutoff":"Hz","resonance":"0–1","sr":"sample rate","state":"SVFState"},"lp, bp, hp = svf_process(sig, 2000.0, 0.4, 48000, state)","gencalc::dsp::svf_process","dsp"),
 "adsr_process":_reg("ADSR(t)","adsr_process(state, gate, a, d, s, r, sr, block_size)","{output, stage, level}","Sample-accurate ADSR envelope with exponential curves.","dsp",{"state":"ADSRState","gate":"bool","a":"attack s","d":"decay s","s":"sustain","r":"release s","sr":"sample rate","block_size":"samples"},"env = adsr_process(state, gate, 0.01, 0.3, 0.7, 0.5, 48000, 256)","gencalc::dsp::adsr_process","dsp"),
 "midi_to_freq":_reg("f(n)","midi_to_freq(note)","numeric_t","MIDI note to frequency. A4=440Hz at note 69.","dsp",{"note":"MIDI note 0–127"},"f = midi_to_freq(60)","gencalc::dsp::midi_to_freq","dsp"),
 "img_gaussian_blur":_reg("Gσ(I)","img.gaussian_blur(src, sigma)","ImageBuffer","Gaussian blur via IIR approximation. RT-safe.","image",{"src":"ImageSource","sigma":"blur radius"},"blurred = img.gaussian_blur(frame, 2.5)","gencalc::image::filter::gaussian_blur","image"),
 "img_bloom":_reg("bloom(I)","img.bloom(src, threshold, intensity, radius)","ImageBuffer","HDR bloom/glow effect.","image",{"src":"ImageSource","threshold":"luminance threshold","intensity":"glow strength","radius":"blur radius"},"glowing = img.bloom(hdr_frame, 0.8, 0.4, 12)","gencalc::image::effects::bloom","image"),
 "scene_subdivide_adaptive":_reg("Tess(M,cam)","tessellation.subdivide_adaptive(verts, indices, scheme, cam_pos, fov, vp_h, error)","SubdivResult","Adaptive tessellation with camera-distance-based LOD.","scene",{"verts":"input vertices","indices":"input indices","scheme":"SubdivScheme","cam_pos":"camera position","fov":"FOV","vp_h":"viewport height","error":"target pixel error"},"result = tessellation.subdivide_adaptive(mesh, idx, PN_Triangles, cam, fov, h, 1.0)","gencalc::scene::tessellation::subdivide_adaptive","scene"),
}
# FIX: powm before mod; infix/prefix ops expand to calls; 'lambda' is a C++ keyword;
#      plain '^' is power in math scripts, not C++ XOR.
SYMBOLIC_PATTERNS = [
    (re.compile(r"⟨\s*(\w+)\s*\|\s*(\w+)\s*\|\s*(\w+)\s*⟩"), r"inner_product(\1, \2, \3)"),
    (re.compile(r"\|(\w+)\|²"), r"norm_squared(\1)"),
    (re.compile(r"\|(\w+)\|(?!²)"), r"abs(\1)"),
    (re.compile(r"\(([^()]+)\)\s*²"), r"pow((\1), 2)"),
    (re.compile(r"\(([^()]+)\)\s*³"), r"pow((\1), 3)"),
    (re.compile(r"(\w+)²"), r"pow(\1, 2)"),
    (re.compile(r"(\w+)³"), r"pow(\1, 3)"),
    (re.compile(r"(\w+)\s*\^\s*(\w+)\s+mod\s+(\w+)"), r"bigint_powm(\1, \2, \3)"),
    (re.compile(r"(\w+)\s+mod\s+(\w+)"), r"bigint_mod(\1, \2)"),
    (re.compile(r"(\w+)\s*\^\s*(\w+)"), r"pow(\1, \2)"),
    (re.compile(r"(\w+)\s*·\s*(\w+)"), r"dot(\1, \2)"),
    (re.compile(r"(\w+)\s*×\s*(\w+)"), r"cross(\1, \2)"),
    (re.compile(r"(\w+)\s*⊗\s*(\w+)"), r"tensor_product(\1, \2)"),
    (re.compile(r"√\s*(\w+)"), r"sqrt(\1)"),
    (re.compile(r"∇²\s*(\w+)"), r"laplacian(\1)"),
    (re.compile(r"∇·\s*(\w+)"), r"divergence(\1)"),
    (re.compile(r"∇×\s*(\w+)"), r"curl(\1)"),
    (re.compile(r"ℏ"), "hbar"), (re.compile(r"∇²"), "laplacian"),
    (re.compile(r"∇·"), "divergence"), (re.compile(r"∇×"), "curl"),
    (re.compile(r"∇"), "nabla"), (re.compile(r"∂"), "partial"),
    (re.compile(r"∫"), "integrate"), (re.compile(r"[Σ∑]"), "sum"),
    (re.compile(r"[Π∏]"), "product"), (re.compile(r"√"), "sqrt"),
    (re.compile(r"⊗"), "tensor_product"), (re.compile(r"·"), "dot"),
    (re.compile(r"×"), "cross"), (re.compile(r"≤"), "<="),
    (re.compile(r"≥"), ">="), (re.compile(r"≠"), "!="),
    (re.compile(r"÷"), "/"), (re.compile(r"−"), "-"),
    (re.compile(r"π"), "pi"), (re.compile(r"∞"), "INFINITY"),
    (re.compile(r"ψ"), "psi"), (re.compile(r"Ψ"), "Psi"),
    (re.compile(r"φ"), "phi"), (re.compile(r"Φ"), "Phi"),
    (re.compile(r"α"), "alpha"), (re.compile(r"β"), "beta"),
    (re.compile(r"γ"), "gamma"), (re.compile(r"δ"), "delta"),
    (re.compile(r"ε"), "epsilon"), (re.compile(r"λ"), "lambda_"),
    (re.compile(r"μ"), "mu"), (re.compile(r"σ"), "sigma"),
    (re.compile(r"ω"), "omega"), (re.compile(r"Ω"), "Omega"),
    (re.compile(r"θ"), "theta"), (re.compile(r"ρ"), "rho"),
    (re.compile(r"τ"), "tau"), (re.compile(r"χ"), "chi"),
    (re.compile(r"ξ"), "xi"),
]

class AlgoError(Exception):
    def __init__(self, code, msg):
        super().__init__(f"{code}: {msg}")
        self.code = code

class Diag:
    def __init__(self, strict=False):
        self.strict = strict
        self.items: List[Dict[str, str]] = []
    def error(self, code, msg, path=""):
        self.items.append({"level":"error","code":code,"message":msg,"path":path})
    def warn(self, code, msg, path=""):
        self.items.append({"level":"error" if self.strict else "warning","code":code,"message":msg,"path":path})
    def info(self, code, msg, path=""):
        self.items.append({"level":"info","code":code,"message":msg,"path":path})
    @property
    def has_errors(self):
        return any(i["level"] == "error" for i in self.items)
    def report(self, fmt="text"):
        if fmt == "json":
            print(json.dumps({"diagnostics": self.items}, indent=2)); return
        for i in self.items:
            loc = f" [{i['path']}]" if i["path"] else ""
            print(f"{i['level']:7s} {i['code']}: {i['message']}{loc}")
        if not self.items:
            print("ok: no diagnostics")
    def raise_if_errors(self):
        errs = [i for i in self.items if i["level"] == "error"]
        if errs:
            raise AlgoError(errs[0]["code"], errs[0]["message"])

def cpp_escape(s: str) -> str:
    out = []
    for ch in str(s):
        if ch == "\\": out.append("\\\\")
        elif ch == '"': out.append('\\"')
        elif ch == "\n": out.append("\\n")
        elif ch == "\r": out.append("\\r")
        elif ch == "\t": out.append("\\t")
        elif ord(ch) < 0x20: out.append(f"\\x{ord(ch):02x}")
        else: out.append(ch)
    return "".join(out)

_STRING_SEG = re.compile(r"""('(?:[^'\\]|\\.)*'|"(?:[^"\\]|\\.)*")""")
def _segments(line: str):
    parts = _STRING_SEG.split(line)
    return [(bool(i % 2), p) for i, p in enumerate(parts) if p != ""]
def _strip_comment(line: str) -> str:
    in_str = None; esc = False
    for i, ch in enumerate(line):
        if esc: esc = False; continue
        if in_str:
            if ch == "\\": esc = True
            elif ch == in_str: in_str = None
        elif ch in "'\"": in_str = ch
        elif ch == "#": return line[:i]
    return line

_CPP_RESERVED = {
    "auto","break","case","catch","class","const","constexpr","continue","default","delete","do",
    "double","else","enum","false","float","for","goto","if","int","long","namespace","new","noexcept",
    "nullptr","return","short","sizeof","static","static_cast","struct","switch","template","this",
    "throw","true","try","typedef","typename","using","void","while","bool","char","size_t","std",
    "boost","gencalc","gen_container","in_row","out_row","p","st","and","or","not","xor","unsigned",
    "numeric_t","string","vector",
}
_CORE_STD = {"sqrt","abs","pow","exp","log","sin","cos","tan"}
_FUNC_CALL_RE = re.compile(r"\b(" + "|".join(map(re.escape,
    sorted(FUNCTION_REGISTRY.keys(), key=len, reverse=True))) + r")\s*\(")
_IDENT_RE = re.compile(r"(?<![\w:.>])([A-Za-z_]\w*)\b")
_FIELD_RE = re.compile(r"\b(input|output|params|state)\.(\w+)")

class ScriptCompiler:
    """Compiles one dual-syntax script stage to a C++ loop body.

    Semantics: bare assignments create/assign output columns out_row.fields["x"];
    bare identifiers matching input columns read in_row.fields.at("col");
    input./output./params./state. are explicit accessors; for/if/while open blocks
    closed by 'end' (or implicitly at end of script); '+=' auto-declares on first use.
    """
    def __init__(self, cpp_type, diag, path, columns=None):
        self.cpp_type = cpp_type; self.diag = diag; self.path = path
        self.columns: Set[str] = set(columns or [])
        self.required_libs: Set[str] = set(); self.used_functions: Set[str] = set()
        self.extra_includes: Set[str] = set(); self.uses_state = False
        self._declared: Set[str] = set(); self._depth = 0

    def normalize(self, script):
        def seg(s):
            for pat, repl in SYMBOLIC_PATTERNS:
                s = pat.sub(repl, s)
            return s
        return "".join(t if is_str else seg(t) for is_str, t in _segments(script))

    def _cpp_for_function(self, fname):
        info = FUNCTION_REGISTRY[fname]
        # FIX: float32/float64 must not be forced through Boost.Math.
        if self.cpp_type in ("float", "double") and fname in _CORE_STD:
            return "std::" + fname, None
        return info["cpp"], info["lib"]

    def _transform_expr(self, expr):
        # FIX: bigint literals FIRST (the generic call pass used to eat them,
        # producing invalid C++ like cpp_int('0xDEAD')).
        def biglit(m):
            self.used_functions.add("bigint"); self.required_libs.add("bigint")
            self.extra_includes.add("#include <boost/multiprecision/cpp_int.hpp>")
            return 'boost::multiprecision::cpp_int("%s")' % cpp_escape(m.group(1))
        expr = re.sub(r"\bbigint\s*\(\s*'([^']*)'\s*\)", biglit, expr)
        expr = re.sub(r'\bbigint\s*\(\s*"([^"]*)"\s*\)', biglit, expr)
        expr = re.sub(r"\bbigint\s*\(\s*(\d+)\s*\)", biglit, expr)
        def func_sub(m):
            fname = m.group(1); cpp, lib = self._cpp_for_function(fname)
            self.used_functions.add(fname)
            if lib: self.required_libs.add(lib)
            if fname == "bigint":
                self.extra_includes.add("#include <boost/multiprecision/cpp_int.hpp>")
            return cpp + "("
        def field_sub(m):
            obj, fld = m.group(1), m.group(2)
            if obj == "input":  return f'in_row.fields.at("{fld}")'
            if obj == "output": return f'out_row.fields["{fld}"]'
            if obj == "params": return f'p.at("{fld}")'
            self.uses_state = True
            return f'st["{fld}"]'
        def ident_sub(m):
            name = m.group(1); tail = m.string[m.end():]
            if re.match(r"\s*(\(|::|\.)", tail): return name
            if name in self._declared or name in _CPP_RESERVED: return name
            if name in FUNCTION_REGISTRY: return name
            if name in self.columns: return f'in_row.fields.at("{name}")'
            return name
        out = []
        for is_str, text in _segments(expr):
            if is_str: out.append(text); continue
            text = _FUNC_CALL_RE.sub(func_sub, text)
            text = _FIELD_RE.sub(field_sub, text)
            text = _IDENT_RE.sub(ident_sub, text)
            out.append(text)
        return "".join(out)

    def compile(self, script):
        self._declared = set(); self._depth = 0; self.uses_state = False
        raw_lines = [_strip_comment(r).strip() for r in str(script).split("\n")]
        # FIX: hoist assignment targets to row scope so branch-assigned vars stay visible.
        loop_vars, hoist = set(), []
        for line in raw_lines:
            if not line or line == "pass": continue
            mf = re.match(r"^for\s+(\w+)\s+in\s+range\(", self.normalize(line))
            if mf: loop_vars.add(mf.group(1))
        self._declared.update(loop_vars)
        for line in raw_lines:
            if not line or line == "pass": continue
            ma = re.match(r"^([A-Za-z_]\w*)\s*(?:[+\-*/%])?=(?!=)", self.normalize(line))
            if ma:
                v = ma.group(1)
                if v not in loop_vars and v not in self._declared:
                    self._declared.add(v); hoist.append(v)
        lines = [f'        auto& {v} = out_row.fields["{v}"];' for v in hoist]
        for lineno, line in enumerate(raw_lines, 1):
            if not line or line == "pass": continue
            try:
                lines.extend(self._compile_line(line))
            except Exception as e:
                self.diag.error("C100", f"line {lineno}: {e}", f"{self.path}:{lineno}")
                lines.append(f"        // ERR: {str(e).replace(chr(10), ' ')}")
        while self._depth > 0:
            lines.append("        " + "    " * (self._depth - 1) + "}")
            self._depth -= 1
        return "\n".join(lines), self.uses_state

    def _compile_line(self, line):
        line = self.normalize(line)
        ind = "        " + "    " * self._depth
        if line == "end":
            if self._depth == 0: raise ValueError("'end' without matching block")
            self._depth -= 1
            return ["        " + "    " * self._depth + "}"]
        if line == "else:":
            if self._depth == 0: raise ValueError("'else:' without matching if")
            return ["        " + "    " * (self._depth - 1) + "} else {"]
        m = re.match(r"^if\s+(.+?)\s*:\s*$", line)
        if m:
            self._depth += 1
            return [f"{ind}if ({self._transform_expr(m.group(1))}) {{"]
        m = re.match(r"^while\s+(.+?)\s*:\s*$", line)
        if m:
            self._depth += 1
            return [f"{ind}while ({self._transform_expr(m.group(1))}) {{"]
        m = re.match(r"^for\s+(\w+)\s+in\s+range\(([^)]*)\)\s*:?\s*$", line)
        if m:
            var = m.group(1); args = [a.strip() for a in m.group(2).split(",") if a.strip()]
            if not 1 <= len(args) <= 3: raise ValueError("range() takes 1..3 arguments")
            t = [self._transform_expr(a) for a in args]
            lo = t[0] if len(t) >= 2 else "0"; hi = t[1] if len(t) >= 2 else t[0]
            step = t[2] if len(t) == 3 else "1"
            self._declared.add(var); self._depth += 1
            return [f"{ind}for (size_t {var} = static_cast<size_t>({lo}); "
                    f"{var} < static_cast<size_t>({hi}); {var} += static_cast<size_t>({step})) {{"]
        m = re.match(r"^([A-Za-z_]\w*)\s*=(?!=)\s*(.+)$", line)
        if m:
            var, rhs = m.group(1), self._transform_expr(m.group(2))
            out = []
            if var not in self._declared:
                out.append(f'{ind}auto& {var} = out_row.fields["{var}"];'); self._declared.add(var)
            out.append(f"{ind}{var} = {rhs};")
            return out
        m = re.match(r"^([A-Za-z_]\w*)\s*([+\-*/%])=(?!=)\s*(.+)$", line)
        if m:
            var, op, rhs = m.group(1), m.group(2), self._transform_expr(m.group(3))
            out = []
            if var not in self._declared:
                out.append(f'{ind}auto& {var} = out_row.fields["{var}"];'); self._declared.add(var)
            out.append(f"{ind}{var} {op}= {rhs};")
            return out
        stmt = self._transform_expr(line)
        if not stmt.endswith((";", "{", "}")): stmt += ";"
        return [ind + stmt]

    def doxygen(self):
        out = {}
        for fn in sorted(self.used_functions):
            info = FUNCTION_REGISTRY.get(fn)
            if info:
                out[fn] = (f"/** @brief {info['description']}\n *  @signature {info['signature']}\n"
                           f" *  @domain {info['domain']}\n *  @example {info['example']}\n */")
        return out

def normalize_data_sources(spec) -> List[dict]:
    data = spec.get("data") or []
    if isinstance(data, dict): data = data.get("sources") or []
    if not isinstance(data, list): return []
    return [d for d in data if isinstance(d, dict)]

class AlgoSpecParser:
    def __init__(self, spec, diag):
        self.spec = spec if isinstance(spec, dict) else {}
        self.diag = diag
        self.pipelines: Dict[str, dict] = {}; self.data_sources: Dict[str, dict] = {}
        self.forms: Dict[str, dict] = {}; self.build_config: dict = {}
        self._parse()
    def _parse(self):
        if not self.spec:
            self.diag.error("C000", "spec root must be a non-empty YAML mapping"); return
        if self.spec.get("apiVersion") != SCHEMA:
            self.diag.error("C001", f"apiVersion must be {SCHEMA}", "apiVersion")
        if self.spec.get("kind") != "algorithm":
            self.diag.error("C002", "kind must be 'algorithm'", "kind")
        meta = self.spec.get("metadata") or {}
        if not isinstance(meta, dict):
            self.diag.error("C003", "metadata must be a mapping", "metadata"); meta = {}
        if not meta.get("name"):
            self.diag.error("C003", "metadata.name required", "metadata")
        elif not re.match(r"^[a-z][a-z0-9_]{0,63}$", str(meta.get("name", ""))):
            self.diag.error("C004", "metadata.name must match [a-z][a-z0-9_]{0,63}", "metadata.name")
        for src in normalize_data_sources(self.spec):
            n = src.get("name")
            if not n: self.diag.error("C030", "data source missing name", "data"); continue
            if n in self.data_sources:
                self.diag.error("C033", f"duplicate data source '{n}'", f"data.{n}"); continue
            if src.get("backend") not in BACKENDS:
                self.diag.error("C031", f"invalid backend '{src.get('backend')}'", f"data.{n}")
            cols = {}
            for c in src.get("columns") or []:
                if not isinstance(c, dict):
                    self.diag.error("C032", "column entry must be a mapping", f"data.{n}"); continue
                cn, ct = c.get("name"), c.get("type")
                if not cn: self.diag.error("C032", "column missing name", f"data.{n}"); continue
                if cn in cols: self.diag.error("C034", f"duplicate column '{cn}'", f"data.{n}"); continue
                if ct not in COLUMN_TYPES:
                    self.diag.error("C032", f"column '{cn}' invalid type '{ct}'", f"data.{n}")
                cols[cn] = c
            self.data_sources[n] = {"spec": src, "columns": cols}
        for f in self.spec.get("forms") or []:
            if isinstance(f, dict) and f.get("name"): self.forms[f["name"]] = f
        pipes = self.spec.get("pipelines") or []
        if not isinstance(pipes, list):
            self.diag.error("C010", "pipelines must be a list", "pipelines"); pipes = []
        for i, p in enumerate(pipes):
            path = f"pipelines[{i}]"
            if not isinstance(p, dict):
                self.diag.error("C010", "pipeline entry must be a mapping", path); continue
            pn = p.get("name")
            if not pn: self.diag.error("C010", "pipeline missing name", path); continue
            if not IDENT_RE.match(str(pn)):
                self.diag.error("C012", f"pipeline name '{pn}' must be a C++ identifier", path); continue
            if pn in self.pipelines:
                self.diag.error("C011", f"duplicate pipeline '{pn}'", path); continue
            self._validate_pipeline(pn, p, path); self.pipelines[pn] = p
        bc = self.spec.get("build") or {}
        if not isinstance(bc, dict):
            self.diag.error("C040", "build must be a mapping", "build"); bc = {}
        self.build_config = bc
        opt = str(bc.get("optimize", "O3")).lstrip("-/")
        if opt not in OPTIMIZE_LEVELS:
            self.diag.warn("C041", f"unknown optimize level '{bc.get('optimize')}', using O3", "build.optimize")
        flags = bc.get("flags", [])
        if flags is not None and not isinstance(flags, (list, str)):
            self.diag.error("C042", "build.flags must be a list or string", "build.flags")
        comp = _compiler_basename(bc.get("compiler") or "")
        if comp in ("cl", "clang-cl", "msvc"):
            for pn, p in self.pipelines.items():
                if p.get("precision") == "float128":
                    self.diag.warn("C043", "float128 requires Boost.float128 (GCC/Clang + libquadmath); unsupported by MSVC",
                                   f"pipelines.{pn}.precision")
    def _validate_pipeline(self, name, pipe, path):
        prec = pipe.get("precision", "float64")
        if prec not in PRECISION_TYPES:
            self.diag.error("C020", f"invalid precision '{prec}'", f"{path}.precision")
        inp = pipe.get("input") or {}
        if not isinstance(inp, dict):
            self.diag.error("C021", "input must be a mapping", f"{path}.input"); inp = {}
        if inp.get("source") and inp["source"] not in self.data_sources:
            self.diag.error("C021", f"unknown input source '{inp['source']}'", f"{path}.input")
        stages = pipe.get("stages") or []
        if not isinstance(stages, list):
            self.diag.error("C022", "stages must be a list", f"{path}.stages"); stages = []
        if not stages: self.diag.error("C022", "pipeline has no stages", path)
        names_seen = set()
        for j, s in enumerate(stages):
            sp = f"{path}.stages[{j}]"
            if not isinstance(s, dict):
                self.diag.error("C023", "stage entry must be a mapping", sp); continue
            sn = s.get("name")
            if not sn: self.diag.error("C023", "stage missing name", sp); continue
            if not IDENT_RE.match(str(sn)):
                self.diag.error("C023", f"stage name '{sn}' must be a C++ identifier", sp); continue
            if sn in names_seen:
                self.diag.error("C024", f"duplicate stage name '{sn}'", sp); continue
            names_seen.add(sn)
            st = s.get("type", "script")
            if st not in STAGE_TYPES:
                self.diag.error("C025", f"invalid stage type '{st}'", f"{sp}.type")
            if st == "script":
                body = s.get("script")
                if not body or not isinstance(body, str) or not body.strip():
                    self.diag.error("C026", "script stage missing body", sp)
            if st == "function":
                fn = s.get("function")
                if not fn: self.diag.error("C027", "function stage missing function", sp)
                elif not IDENT_RE.match(str(fn)):
                    self.diag.error("C027", f"function '{fn}' must be an identifier", sp)
            if st == "aggregate":
                agg = s.get("function", "sum")
                if not IDENT_RE.match(str(agg)):
                    self.diag.error("C027", f"aggregate function '{agg}' must be an identifier", sp)
            if st == "visitor" and not s.get("visitor"):
                self.diag.error("C028", "visitor stage missing visitor", sp)
            if st in ("visitor", "geometry", "probability", "dsp_node"):
                self.diag.warn("C104", f"stage type '{st}' is a host-side pass-through in generated code", sp)
        chunks = pipe.get("parallel_chunks")
        if chunks is not None:
            try:
                if int(chunks) < 1: raise ValueError
            except (TypeError, ValueError):
                self.diag.error("C045", f"parallel_chunks must be a positive integer, got '{chunks}'", f"{path}.parallel_chunks")
        out = pipe.get("output") or {}
        if not isinstance(out, dict):
            self.diag.error("C029", "output must be a mapping", f"{path}.output"); out = {}
        if out.get("mode") and out["mode"] not in OUTPUT_MODES:
            self.diag.error("C029", f"invalid output mode '{out['mode']}'", f"{path}.output")

def _compiler_basename(compiler):
    base = os.path.basename(str(compiler)).lower()
    if base.endswith(".exe"): base = base[:-4]
    return base
def detect_compiler(preferred=None):
    # FIX: return a basename, not a full path (flag selection compares names).
    if preferred and shutil.which(preferred): return _compiler_basename(preferred)
    for c in ["g++", "clang++", "cl"]:
        if shutil.which(c): return c
    return None
def detect_cmake(): return shutil.which("cmake")
def _is_x86(): return platform.machine().lower() in ("x86_64","amd64","i386","i686","x86")
def get_platform_flags(compiler, optimize="O3", debug=False, extra_flags=None):
    base = _compiler_basename(compiler or "")
    opt = str(optimize or "O3").lstrip("-/")
    if opt not in OPTIMIZE_LEVELS: opt = "O3"
    flags = []
    if base in ("cl", "clang-cl"):
        flags.extend(["/std:c++20", "/EHsc", "/W3", "/bigobj"])
        if debug: flags.extend(["/Od", "/Zi", "/DDEBUG"])
        else:
            msvc_opt = {"O0":"Od","O1":"O1","O2":"O2","O3":"O2","Os":"O1","Oz":"O1"}
            flags.append("/" + msvc_opt[opt])          # FIX: MSVC has no /O3
        if _is_x86(): flags.append("/arch:AVX2")        # FIX: no /arch:AVX2 on ARM64
    else:
        flags.extend(["-std=c++20", "-Wall", "-Wextra", "-fPIC"])
        if debug: flags.extend(["-O0", "-g", "-DDEBUG"])  # FIX: separate flags, not one string
        else: flags.append("-" + opt)
        if _is_x86(): flags.extend(["-mavx2", "-mfma"])   # FIX: no -mavx2/-mfma on ARM
        if platform.system() == "Linux": flags.append("-pthread")
    if extra_flags:
        if isinstance(extra_flags, str): flags.extend(shlex.split(extra_flags))  # FIX: str.extend exploded chars
        elif isinstance(extra_flags, (list, tuple)): flags.extend(str(f) for f in extra_flags)
    return flags

class PluginGenerator:
    def __init__(self, parser: AlgoSpecParser, diag: Diag):
        self.p = parser; self.diag = diag
        self.name = parser.spec.get("metadata", {}).get("name", "algo")
    def generate_all(self) -> Dict[str, str]:
        files = {}; all_libs: Set[str] = set(); all_doxy: Dict[str, str] = {}
        all_extra: Set[str] = set(); pipe_meta: Dict[str, dict] = {}; pipeline_srcs = []
        for pname, pipe in self.p.pipelines.items():
            src, libs, used, doxy, extra = self._gen_pipeline(pname, pipe)
            pipeline_srcs.append(src)
            all_libs.update(libs); all_doxy.update(doxy); all_extra.update(extra)
            pipe_meta[pname] = {"functions": sorted(used), "libraries": sorted(libs)}
        needs_boost = (any(p.get("precision","float64") in BOOST_PRECISIONS for p in self.p.pipelines.values())
                       or any("cpp_int" in i or "float128" in i or "cpp_dec_float" in i for i in all_extra))
        files[f"{self.name}_abi.h"] = self._abi_header()
        files[f"{self.name}_plugin.hpp"] = self._plugin_header(all_libs, all_extra)
        files[f"{self.name}_plugin.cpp"] = self._plugin_source(pipeline_srcs, all_doxy)
        files[f"{self.name}_data_bridge.hpp"] = self._data_bridge()
        files[f"{self.name}_lib.hpp"] = self._lib_header(all_libs, all_extra)
        files[f"{self.name}_lib.cpp"] = self._lib_source()
        files["CMakeLists.txt"] = self._cmake(all_libs, needs_boost)
        files["function_catalog.json"] = json.dumps(
            {n: {k: v for k, v in info.items() if k != "cpp"} for n, info in FUNCTION_REGISTRY.items()}, indent=2)
        files["algo_manifest.json"] = self._manifest(all_libs, pipe_meta)
        return files
    def _abi_header(self):
        guard = f"{self.name.upper()}_ABI_H"
        return f"""/**
 * {self.name} — Stable C ABI for cppux plugin host · Generated by gen_algo {VERSION}
 * Return codes: 0 = ok, -1 = fail, -2 = cancelled, 1 = output truncated.
 * String-out functions return -1 when max_len == 0.
 */
#ifndef {guard}
#define {guard}
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {{
#endif
typedef void* algo_handle_t;
algo_handle_t algo_create(const char* config_json);
void          algo_destroy(algo_handle_t handle);
int           algo_run(algo_handle_t h, const char* pipeline, const char* params_json);
int           algo_status(algo_handle_t h, char* out_json, size_t max_len);
int           algo_result(algo_handle_t h, const char* pipeline, char* out_json, size_t max_len);
int           algo_cancel(algo_handle_t h, const char* pipeline);
int           algo_list_pipelines(algo_handle_t h, char* out_json, size_t max_len);
int           algo_search_functions(algo_handle_t h, const char* query, char* out_json, size_t max_len);
int           algo_result_bigint(algo_handle_t h, const char* pipeline, const char* field, char* out_hex, size_t max_len);
int           algo_set_param_bigint(algo_handle_t h, const char* pipeline, const char* param, const char* hex_value);
const char*   algo_version(void);
const char*   algo_precision(algo_handle_t h, const char* pipeline);
#ifdef __cplusplus
}}
#endif
#endif /* {guard} */
"""
    @staticmethod
    def _dedup(seq):
        seen, out = set(), []
        for x in seq:
            if x not in seen: seen.add(x); out.append(x)
        return out
    def _precision_and_lib_includes(self, libs, extra):
        incs = ["#include <string>","#include <vector>","#include <unordered_map>","#include <memory>",
                "#include <mutex>","#include <atomic>","#include <thread>","#include <cstddef>"]
        precs = {p.get("precision","float64") for p in self.p.pipelines.values()}
        for pr in sorted(precs): incs.extend(PRECISION_INCLUDES.get(pr, []))
        incs.extend(sorted(extra))
        for lib in sorted(libs):
            if lib in LIB_INCLUDES: incs.append(LIB_INCLUDES[lib])
        return self._dedup(incs)
    def _plugin_header(self, libs, extra):
        # FIX: include guard now actually wraps the whole file.
        guard = f"{self.name.upper()}_PLUGIN_HPP"
        includes = self._precision_and_lib_includes(libs, extra)
        decls = []
        for pn, pipe in self.p.pipelines.items():
            ct = PRECISION_CPP[pipe.get("precision","float64")]
            decls.append(f"""
using numeric_t_{pn} = {ct};
struct Row_{pn} {{ std::unordered_map<std::string, numeric_t_{pn}> fields; }};
struct Result_{pn} {{
    bool success = true; std::string message;
    std::vector<Row_{pn}> rows;
    std::unordered_map<std::string, numeric_t_{pn}> scalars;
}};
Result_{pn} run_pipeline_{pn}(const std::unordered_map<std::string, numeric_t_{pn}>& params);
""")
        return (f"#ifndef {guard}\n#define {guard}\n" + "\n".join(includes)
                + "\n\nnamespace gen_algo {\n" + "\n".join(decls)
                + f"\n}} // namespace gen_algo\n#endif /* {guard} */\n")
    def _data_bridge(self):
        guard = f"{self.name.upper()}_DATA_BRIDGE_HPP"
        return f"""#ifndef {guard}
#define {guard}
#include <string>
#include <vector>
/** Data-layer bridge: implemented by the gen_data_component (GenContainer) build. */
namespace gen_container {{
template <class RowT> std::vector<RowT> query_rows(const std::string& table, const std::string& filter);
template <class RowT> void write_rows(const std::string& table, const std::vector<RowT>& rows, const std::string& mode);
}} // namespace gen_container
#endif /* {guard} */
"""
    def _gen_pipeline(self, pname, pipe):
        ct = PRECISION_CPP[pipe.get("precision","float64")]
        parallel = bool(pipe.get("parallel", False))
        try: chunks = int(pipe.get("parallel_chunks") or 0)
        except (TypeError, ValueError): chunks = 0
        stages = pipe.get("stages") or []; inp = pipe.get("input") or {}; out = pipe.get("output") or {}
        libs: Set[str] = set(); used: Set[str] = set(); extra: Set[str] = set(); doxy: Dict[str, str] = {}
        src_name = inp.get("source", "")
        columns = list(self.p.data_sources.get(src_name, {}).get("columns", {}).keys())
        stage_funcs, stage_calls = [], []
        for i, stage in enumerate(stages):
            if not isinstance(stage, dict): continue
            sn = str(stage.get("name", f"stage_{i}"))
            if not IDENT_RE.match(sn): sn = re.sub(r"\W", "_", sn)
            st = stage.get("type", "script")
            if st == "script":
                compiler = ScriptCompiler(ct, self.diag, f"pipelines.{pname}.stages[{i}]", columns)
                body, uses_state = compiler.compile(stage.get("script", ""))
                libs.update(compiler.required_libs); used.update(compiler.used_functions)
                extra.update(compiler.extra_includes); doxy.update(compiler.doxygen())
                state_decl = f"    std::unordered_map<std::string, {ct}> st;\n" if uses_state else ""
                if parallel and chunks > 1:
                    if uses_state:
                        self.diag.warn("C103", f"stage '{sn}': state.* is shared across threads without synchronization",
                                       f"pipelines.{pname}.stages[{i}]")
                    # FIX: ceil-division chunking so remainder rows are processed; ga_* locals avoid collisions.
                    func = f"""
static Result_{pname} stage_{sn}(const std::vector<Row_{pname}>& in,
                                 const std::unordered_map<std::string, {ct}>& p) {{
    (void)p;
    Result_{pname} ga_res; ga_res.success = true;
{state_decl}    const size_t ga_total = in.size();
    const size_t ga_nchunks = {chunks};
    const size_t ga_chunk = std::max<size_t>(1, (ga_total + ga_nchunks - 1) / ga_nchunks);
    ga_res.rows.resize(ga_total);
    std::mutex ga_err_mtx; std::string ga_err_msg;
    auto ga_work = [&](size_t ga_s, size_t ga_e) {{
        try {{
            for (size_t ga_i = ga_s; ga_i < ga_e; ++ga_i) {{
                const auto& in_row = in[ga_i]; auto& out_row = ga_res.rows[ga_i];
                (void)in_row; (void)out_row;
{body}
            }}
        }} catch (const std::exception& ex) {{
            std::lock_guard<std::mutex> lk(ga_err_mtx); if (ga_err_msg.empty()) ga_err_msg = ex.what();
        }} catch (...) {{
            std::lock_guard<std::mutex> lk(ga_err_mtx); if (ga_err_msg.empty()) ga_err_msg = "unknown exception";
        }}
    }};
    std::vector<std::thread> ga_ts;
    for (size_t ga_c = 0; ga_c < ga_nchunks; ++ga_c) {{
        size_t ga_s = ga_c * ga_chunk;
        if (ga_s >= ga_total) break;
        size_t ga_e = std::min(ga_s + ga_chunk, ga_total);
        ga_ts.emplace_back(ga_work, ga_s, ga_e);
    }}
    for (auto& ga_t : ga_ts) ga_t.join();
    if (!ga_err_msg.empty()) {{ ga_res.success = false; ga_res.message = ga_err_msg; }}
    return ga_res;
}}
"""
                else:
                    func = f"""
static Result_{pname} stage_{sn}(const std::vector<Row_{pname}>& in,
                                 const std::unordered_map<std::string, {ct}>& p) {{
    (void)p;
    Result_{pname} ga_res; ga_res.success = true; ga_res.rows.resize(in.size());
{state_decl}    for (size_t ga_i = 0; ga_i < in.size(); ++ga_i) {{
        const auto& in_row = in[ga_i]; auto& out_row = ga_res.rows[ga_i];
        (void)in_row; (void)out_row;
{body}
    }}
    return ga_res;
}}
"""
            elif st == "function":
                lib = cpp_escape(stage.get("library", "gencalc")); fn = cpp_escape(stage.get("function", "identity"))
                libs.add("dispatch")
                func = f"""
static Result_{pname} stage_{sn}(const std::vector<Row_{pname}>& in,
                                 const std::unordered_map<std::string, {ct}>& p) {{
    (void)p;
    Result_{pname} ga_res; ga_res.success = true;
    ga_res.rows = gencalc::dispatch("{lib}", "{fn}", in);
    return ga_res;
}}
"""
            elif st == "aggregate":
                agg = stage.get("function", "sum"); libs.add("stats")
                func = f"""
static Result_{pname} stage_{sn}(const std::vector<Row_{pname}>& in,
                                 const std::unordered_map<std::string, {ct}>& p) {{
    (void)p;
    Result_{pname} ga_res; ga_res.success = true;
    ga_res.scalars["result"] = gencalc::stats::{agg}(in);
    ga_res.rows = in; return ga_res;
}}
"""
            elif st == "ai_inference":
                ch = cpp_escape(stage.get("channel", "")); libs.add("ai")
                func = f"""
static Result_{pname} stage_{sn}(const std::vector<Row_{pname}>& in,
                                 const std::unordered_map<std::string, {ct}>& p) {{
    (void)p;
    Result_{pname} ga_res; ga_res.success = true;
    ga_res.rows = gencalc::ai::infer_batch("{ch}", in);
    return ga_res;
}}
"""
            else:
                func = f"""
static Result_{pname} stage_{sn}(const std::vector<Row_{pname}>& in,
                                 const std::unordered_map<std::string, {ct}>& p) {{
    (void)p;
    Result_{pname} ga_res; ga_res.success = true; ga_res.rows = in; return ga_res;
}}
"""
            stage_funcs.append(func)
            stage_calls.append(
                f"    auto r_{sn} = stage_{sn}(cur, params);\n"
                f"    if (!r_{sn}.success) {{ res.success=false; res.message=\"{sn}: \"+r_{sn}.message; return res; }}\n"
                f"    cur = r_{sn}.rows;\n"
                f"    for (const auto& kv : r_{sn}.scalars) res.scalars[kv.first]=kv.second;")
        filt = cpp_escape(inp.get("filter", ""))
        if src_name:
            load = f'    auto cur = gen_container::query_rows<Row_{pname}>("{cpp_escape(src_name)}", "{filt}");\n'
        else:
            # FIX: no input source used to iterate zero rows (silent no-op).
            load = f'    std::vector<Row_{pname}> cur(1);  // no input source: seed row for param-driven compute\n'
        out_tbl = out.get("table", ""); out_mode = out.get("mode", "append")
        write = (f'    gen_container::write_rows<Row_{pname}>("{cpp_escape(out_tbl)}", res.rows, "{cpp_escape(out_mode)}");\n'
                 if out_tbl else "")
        # FIX: no #include inside namespace; res.rows actually populated.
        source = "\n".join(stage_funcs) + f"""
Result_{pname} run_pipeline_{pname}(const std::unordered_map<std::string, {ct}>& params) {{
    Result_{pname} res; res.success = true;
{load}{''.join(stage_calls)}
    res.rows = cur;
{write}    return res;
}}
"""
        return source, libs, used, doxy, extra

    _CPP_HELPERS = r"""
static std::string json_escape(const std::string& s) {
    std::string o; o.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char buf[8]; std::snprintf(buf, sizeof buf, "\\u%04x", c); o += buf; }
                else o += static_cast<char>(c);
        }
    }
    return o;
}
template <class T>
bool parse_params_json(const char* json, std::unordered_map<std::string, T>& out, std::string& err) {
    if (!json || !*json) return true;
    const char* p = json;
    auto ws = [&]() { while (*p==' '||*p=='\t'||*p=='\n'||*p=='\r') ++p; };
    auto parse_string = [&](std::string& s) -> bool {
        if (*p != '"') { err = "expected string"; return false; }
        ++p; s.clear();
        while (*p && *p != '"') {
            if (*p == '\\') {
                ++p;
                switch (*p) {
                    case '"': s += '"'; break;  case '\\': s += '\\'; break;
                    case '/': s += '/'; break;  case 'b': s += '\b'; break;
                    case 'f': s += '\f'; break; case 'n': s += '\n'; break;
                    case 'r': s += '\r'; break; case 't': s += '\t'; break;
                    case 'u': {
                        unsigned cp = 0;
                        for (int k = 0; k < 4; ++k) {
                            ++p; char h = *p; cp <<= 4;
                            if (h>='0'&&h<='9') cp |= unsigned(h-'0');
                            else if (h>='a'&&h<='f') cp |= unsigned(h-'a'+10);
                            else if (h>='A'&&h<='F') cp |= unsigned(h-'A'+10);
                            else { err = "bad \\u escape"; return false; }
                        }
                        if (cp < 0x80) s += char(cp);
                        else if (cp < 0x800) { s += char(0xC0|(cp>>6)); s += char(0x80|(cp&0x3F)); }
                        else { s += char(0xE0|(cp>>12)); s += char(0x80|((cp>>6)&0x3F)); s += char(0x80|(cp&0x3F)); }
                        break;
                    }
                    default: err = "bad escape"; return false;
                }
                ++p;
            } else s += *p++;
        }
        if (*p != '"') { err = "unterminated string"; return false; }
        ++p; return true;
    };
    ws();
    if (!*p) return true;
    if (*p != '{') { err = "params must be a JSON object"; return false; }
    ++p; ws();
    if (*p == '}') { ++p; ws(); if (*p) { err = "trailing characters"; return false; } return true; }
    for (;;) {
        ws();
        std::string key;
        if (!parse_string(key)) return false;
        ws();
        if (*p != ':') { err = "expected ':'"; return false; }
        ++p; ws();
        std::string lex;
        if (*p == '"') { if (!parse_string(lex)) return false; }
        else {
            const char* s = p;
            if (*p=='-'||*p=='+') ++p;
            while ((*p>='0'&&*p<='9')||*p=='.'||*p=='e'||*p=='E'||*p=='-'||*p=='+') ++p;
            if (p == s) { err = "unsupported parameter value (use number or numeric string)"; return false; }
            lex.assign(s, p);
        }
        T v{};
        std::istringstream iss(lex);
        if (lex.size() > 2 && lex[0]=='0' && (lex[1]=='x'||lex[1]=='X')) iss >> std::hex;
        iss >> v;
        if (iss.fail()) { err = "cannot parse numeric value for '" + key + "'"; return false; }
        iss.clear(); iss >> std::ws;
        if (!iss.eof()) { err = "cannot parse numeric value for '" + key + "'"; return false; }
        out[key] = v;
        ws();
        if (*p == ',') { ++p; continue; }
        if (*p == '}') { ++p; ws(); if (*p) { err = "trailing characters"; return false; } return true; }
        err = "expected ',' or '}'"; return false;
    }
}
template <class T>
std::string numeric_lexeme(const T& v) {
    std::ostringstream oss;
    oss << std::setprecision(std::numeric_limits<T>::max_digits10);
    oss << v;
    std::string s = oss.str();
    bool plain = !s.empty();
    for (char c : s)
        if (!((c>='0'&&c<='9')||c=='-'||c=='+'||c=='.'||c=='e'||c=='E')) { plain = false; break; }
    if (plain) return s;
    return "\"" + json_escape(s) + "\"";
}
template <class R>
std::string result_to_json(const R& res) {
    std::ostringstream o;
    o << "{\"success\":" << (res.success ? "true" : "false")
      << ",\"message\":\"" << json_escape(res.message) << "\",\"scalars\":{";
    bool first = true;
    for (const auto& kv : res.scalars) {
        if (!first) o << ","; first = false;
        o << "\"" << json_escape(kv.first) << "\":" << numeric_lexeme(kv.second);
    }
    o << "},\"rows\":[";
    first = true;
    for (const auto& row : res.rows) {
        if (!first) o << ","; first = false;
        o << "{";
        bool f2 = true;
        for (const auto& kv : row.fields) {
            if (!f2) o << ","; f2 = false;
            o << "\"" << json_escape(kv.first) << "\":" << numeric_lexeme(kv.second);
        }
        o << "}";
    }
    o << "]}";
    return o.str();
}
"""
    _CPP_DISPATCH = r"""
static int copy_out(const std::string& s, char* out, size_t max) {
    if (!out || max == 0) return -1;              // FIX: max==0 used to underflow
    size_t n = s.size() < max - 1 ? s.size() : max - 1;
    std::memcpy(out, s.data(), n);
    out[n] = '\0';
    return s.size() >= max ? 1 : 0;
}
template <class T>
void merge_pending_bigint(AlgoInstance*, const char*, std::unordered_map<std::string, T>&) {}
template <class R>
void capture_bigint_hex(AlgoInstance*, const char*, const R&) {}
@BIGINT_OVERLOADS@
template <class T, class R, class Fn>
static int dispatch_run(AlgoInstance* inst, const char* pipeline, const char* params_json, Fn fn) {
    auto fail = [&](const std::string& msg) -> int {
        std::lock_guard<std::mutex> lk(inst->mtx);
        inst->last_status[pipeline] =
            std::string("{\"status\":\"error\",\"message\":\"") + gen_algo::json_escape(msg) + "\"}";
        return -1;
    };
    try {
        std::unordered_map<std::string, T> params;
        std::string err;
        if (!gen_algo::parse_params_json(params_json, params, err)) return fail("params: " + err);
        merge_pending_bigint(inst, pipeline, params);
        if (inst->cancel_flag.load()) {
            std::lock_guard<std::mutex> lk(inst->mtx);
            inst->last_status[pipeline] = "{\"status\":\"cancelled\"}";
            return -2;
        }
        R res = fn(params);
        std::string rj = gen_algo::result_to_json(res);
        {
            std::lock_guard<std::mutex> lk(inst->mtx);
            inst->last_result[pipeline] = rj;
            inst->last_status[pipeline] =
                std::string("{\"status\":\"") + (res.success ? "done" : "error") +
                "\",\"message\":\"" + gen_algo::json_escape(res.message) + "\"}";
        }
        capture_bigint_hex(inst, pipeline, res);
        return res.success ? 0 : -1;
    } catch (const std::exception& e) {   // FIX: exceptions must never cross extern "C"
        return fail(e.what());
    } catch (...) {
        return fail("unknown exception");
    }
}
"""
    _CPP_EXTERN_C = r"""
extern "C" {
algo_handle_t algo_create(const char* config_json) {
    (void)config_json;
    return new (std::nothrow) AlgoInstance();
}
void algo_destroy(algo_handle_t h) { delete static_cast<AlgoInstance*>(h); }
int algo_run(algo_handle_t h, const char* pipeline, const char* params_json) {
    if (!h || !pipeline) return -1;
    auto* inst = static_cast<AlgoInstance*>(h);
    {
        std::lock_guard<std::mutex> lk(inst->mtx);
        inst->cancel_flag.store(false);
        inst->last_status[pipeline] = "{\"status\":\"running\"}";
    }
@DISPATCH@
    {
        std::lock_guard<std::mutex> lk(inst->mtx);
        inst->last_status[pipeline] = "{\"status\":\"unknown_pipeline\"}";
    }
    return -1;
}
int algo_status(algo_handle_t h, char* out, size_t max) {
    if (!h) return -1;
    auto* inst = static_cast<AlgoInstance*>(h);
    std::string combined = "{";
    {
        std::lock_guard<std::mutex> lk(inst->mtx);
        bool first = true;
        for (const auto& kv : inst->last_status) {
            if (!first) combined += ",";
            combined += "\"" + gen_algo::json_escape(kv.first) + "\":" + kv.second;
            first = false;
        }
    }
    combined += "}";
    return copy_out(combined, out, max);
}
int algo_result(algo_handle_t h, const char* pipeline, char* out, size_t max) {
    if (!h || !pipeline) return -1;
    auto* inst = static_cast<AlgoInstance*>(h);
    std::lock_guard<std::mutex> lk(inst->mtx);
    auto it = inst->last_result.find(pipeline);
    if (it == inst->last_result.end()) return -1;
    return copy_out(it->second, out, max);
}
int algo_cancel(algo_handle_t h, const char* pipeline) {
    if (!h) return -1; (void)pipeline;
    static_cast<AlgoInstance*>(h)->cancel_flag.store(true);
    return 0;
}
int algo_list_pipelines(algo_handle_t h, char* out, size_t max) {
    (void)h;
    return copy_out(PIPELINES_JSON, out, max);
}
int algo_search_functions(algo_handle_t h, const char* query, char* out, size_t max) {
    (void)h;
    if (!query) return -1;
    auto lower = [](std::string s) {
        for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    std::vector<std::string> words;
    { std::istringstream qs(query); std::string w; while (qs >> w) words.push_back(lower(w)); }
    std::string js = "[";
    bool first = true;
    for (size_t i = 0; i < FUNCTION_CATALOG_SIZE; ++i) {
        const auto& e = FUNCTION_CATALOG[i];
        std::string text = lower(std::string(e.name) + " " + e.signature + " " + e.domain + " " + e.description);
        bool ok = true;
        for (const auto& w : words) if (text.find(w) == std::string::npos) { ok = false; break; }
        if (!ok) continue;
        if (!first) js += ","; first = false;
        js += "{\"name\":\"" + gen_algo::json_escape(e.name) +
              "\",\"signature\":\"" + gen_algo::json_escape(e.signature) +
              "\",\"domain\":\"" + gen_algo::json_escape(e.domain) +
              "\",\"description\":\"" + gen_algo::json_escape(e.description) + "\"}";
    }
    js += "]";
    return copy_out(js, out, max);
}
int algo_result_bigint(algo_handle_t h, const char* pipeline, const char* field, char* out_hex, size_t max_len) {
    if (!h || !pipeline || !field) return -1;
    auto* inst = static_cast<AlgoInstance*>(h);
    std::lock_guard<std::mutex> lk(inst->mtx);
    auto it = inst->last_hex.find(pipeline);
    if (it == inst->last_hex.end()) return -1;
    auto f = it->second.find(field);
    if (f == it->second.end()) return -1;
    return copy_out(f->second, out_hex, max_len);
}
int algo_set_param_bigint(algo_handle_t h, const char* pipeline, const char* param, const char* hex_value) {
    if (!h || !pipeline || !param || !hex_value) return -1;
    auto prec = PRECISION_MAP.find(pipeline);
    if (prec == PRECISION_MAP.end() || prec->second != "bigint") return -1;
    auto* inst = static_cast<AlgoInstance*>(h);
    std::lock_guard<std::mutex> lk(inst->mtx);
    inst->pending_bigint[pipeline][param] = hex_value;
    return 0;
}
const char* algo_version(void) { return "@VERSION@"; }
const char* algo_precision(algo_handle_t h, const char* pipeline) {
    (void)h; if (!pipeline) return nullptr;
    auto it = PRECISION_MAP.find(pipeline);
    return it != PRECISION_MAP.end() ? it->second.c_str() : nullptr;
}
} // extern "C"
"""
    def _plugin_source(self, pipeline_srcs, doxygen):
        doxy = "\n".join(doxygen.values()) if doxygen else ""
        plist = json.dumps(list(self.p.pipelines.keys()))
        pmap = ", ".join(f'{{"{n}","{p.get("precision","float64")}"}}' for n, p in self.p.pipelines.items())
        dispatch = "\n".join(
            f'    if (std::strcmp(pipeline, "{n}") == 0)\n'
            f'        return dispatch_run<gen_algo::numeric_t_{n}, gen_algo::Result_{n}>'
            f'(inst, pipeline, params_json, &gen_algo::run_pipeline_{n});'
            for n in self.p.pipelines)
        bigint_overloads = []
        for n, p in self.p.pipelines.items():
            if p.get("precision","float64") != "bigint": continue
            bigint_overloads.append(f"""
static void merge_pending_bigint(AlgoInstance* inst, const char* pipeline,
                                 std::unordered_map<std::string, gen_algo::numeric_t_{n}>& params) {{
    std::unordered_map<std::string, std::string> pending;
    {{
        std::lock_guard<std::mutex> lk(inst->mtx);
        auto it = inst->pending_bigint.find(pipeline);
        if (it == inst->pending_bigint.end()) return;
        pending = it->second;
    }}
    for (const auto& kv : pending) {{
        gen_algo::numeric_t_{n} v;
        std::istringstream iss(kv.second);
        iss >> std::hex >> v;
        if (iss.fail()) throw std::runtime_error("bad hex parameter '" + kv.first + "'");
        params[kv.first] = v;
    }}
}}
static void capture_bigint_hex(AlgoInstance* inst, const char* pipeline, const gen_algo::Result_{n}& res) {{
    std::lock_guard<std::mutex> lk(inst->mtx);
    auto& hx = inst->last_hex[pipeline];
    hx.clear();
    for (const auto& kv : res.scalars) {{ std::ostringstream o; o << std::hex << kv.second; hx[kv.first] = o.str(); }}
    if (!res.rows.empty())
        for (const auto& kv : res.rows.front().fields)
            if (!hx.count(kv.first)) {{ std::ostringstream o; o << std::hex << kv.second; hx[kv.first] = o.str(); }}
}}
""")
        catalog_entries = ",\n".join(
            '    {"%s", "%s", "%s", "%s"}' % (cpp_escape(n), cpp_escape(i.get("signature","")),
                cpp_escape(i.get("domain","")), cpp_escape(i.get("description","")))
            for n, i in FUNCTION_REGISTRY.items())
        dispatch_txt = self._CPP_DISPATCH.replace("@BIGINT_OVERLOADS@", "\n".join(bigint_overloads))
        extern_c = self._CPP_EXTERN_C.replace("@DISPATCH@", dispatch).replace("@VERSION@", VERSION)
        return f"""#include "{self.name}_plugin.hpp"
#include "{self.name}_abi.h"
#include "{self.name}_data_bridge.hpp"
#include <cstring>
#include <cstdio>
#include <cctype>
#include <new>
#include <sstream>
#include <iomanip>
#include <stdexcept>
#include <cmath>
#include <algorithm>
#include <type_traits>
#include <limits>
{doxy}
namespace gen_algo {{
{self._CPP_HELPERS}
{''.join(pipeline_srcs)}
}} // namespace gen_algo

struct AlgoInstance {{
    std::mutex mtx;
    std::unordered_map<std::string, std::string> last_status;
    std::unordered_map<std::string, std::string> last_result;
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> last_hex;
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> pending_bigint;
    std::atomic<bool> cancel_flag{{false}};
}};

static const char* PIPELINES_JSON = R"({plist})";
static const std::unordered_map<std::string, std::string> PRECISION_MAP = {{{pmap}}};

struct CatalogEntry {{ const char* name; const char* signature; const char* domain; const char* description; }};
static const CatalogEntry FUNCTION_CATALOG[] = {{
{catalog_entries}
}};
static const size_t FUNCTION_CATALOG_SIZE = sizeof(FUNCTION_CATALOG) / sizeof(FUNCTION_CATALOG[0]);
{dispatch_txt}
{extern_c}
"""
    def _lib_header(self, libs, extra):
        guard = f"{self.name.upper()}_LIB_HPP"
        includes = self._precision_and_lib_includes(libs, extra)
        return (f"#ifndef {guard}\n#define {guard}\n" + "\n".join(includes) + f"""

namespace gencalc {{
class PipelineBase {{
public:
    virtual ~PipelineBase() = default;
    virtual bool execute(const std::string& input_table, const std::string& output_table,
                         const std::string& filter, const std::string& output_mode) = 0;
    virtual std::string precision() const = 0;
}};
std::unique_ptr<PipelineBase> create_pipeline(const std::string& name, const std::string& precision);
}} // namespace gencalc
extern "C" {{
    void* gencalc_create(const char* pipeline_name, const char* precision);
    int   gencalc_execute(void* handle, const char* input_table,
                          const char* output_table, const char* filter, const char* output_mode);
    void  gencalc_destroy(void* handle);
    const char* gencalc_version(void);
}}
#endif /* {guard} */
""")
    def _lib_source(self):
        return f"""#include "{self.name}_lib.hpp"
namespace gencalc {{
std::unique_ptr<PipelineBase> create_pipeline(const std::string& name, const std::string& precision) {{
    (void)name; (void)precision;
    return nullptr;   // facade stub: pipelines run through the plugin C ABI
}}
}} // namespace gencalc
extern "C" {{
void* gencalc_create(const char* name, const char* precision) {{
    auto p = gencalc::create_pipeline(name?name:"", precision?precision:"float64");
    return p.release();
}}
int gencalc_execute(void* handle, const char* input, const char* output, const char* filter, const char* mode) {{
    if (!handle) return -1;
    auto* p = static_cast<gencalc::PipelineBase*>(handle);
    return p->execute(input?input:"", output?output:"", filter?filter:"", mode?mode:"append") ? 0 : -1;
}}
void gencalc_destroy(void* handle) {{ delete static_cast<gencalc::PipelineBase*>(handle); }}
const char* gencalc_version(void) {{ return "{VERSION}"; }}
}} // extern "C"
"""
    def _cmake(self, libs, needs_boost):
        bc = self.p.build_config
        compiler = _compiler_basename(bc.get("compiler") or detect_compiler() or "g++")
        flags = get_platform_flags(compiler, bc.get("optimize","O3"), bc.get("debug",False), bc.get("flags"))
        flags_str = " ".join(flags)
        def hint(var, key):
            v = bc.get(key, "")
            return f'set({var} "{str(v).replace(chr(92), "/")}")\n' if v else ""
        hints = (hint("BOOST_ROOT","boost_path") + hint("GENCALC_ROOT","gencalc_path")
                 + hint("CPPUX_ROOT","cppux_path") + hint("GENCONTAINER_ROOT","gencontainer_path"))
        link_type = "STATIC" if bc.get("static_link", False) else "SHARED"
        calc_libs = " ".join(sorted(libs))
        tpl = r"""# Generated by gen_algo @VERSION@
cmake_minimum_required(VERSION 3.20)
project(@NAME@_algo CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} @FLAGS@")
@HINTS@
# Boost.Multiprecision is header-only: no 'multiprecision' component / Boost::multiprecision target.
set(GENALGO_BOOST_TARGET "")
if(@NEEDS_BOOST@)
    find_package(Boost REQUIRED)
    set(GENALGO_BOOST_TARGET Boost::boost)
endif()
find_package(Threads REQUIRED)
set(GENALGO_CALC_LIBS @CALC_LIBS@)
set(GENCALC_LIBS "")
foreach(lib IN LISTS GENALGO_CALC_LIBS)
    string(TOUPPER ${lib} LIBU)
    find_library(GENCALC_${LIBU}_LIB NAMES gencalc_${lib} HINTS ${GENCALC_ROOT}/lib)
    if(GENCALC_${LIBU}_LIB)
        list(APPEND GENCALC_LIBS ${GENCALC_${LIBU}_LIB})
    else()
        message(WARNING "gencalc_${lib} not found; set GENCALC_ROOT or provide the library")
        list(APPEND GENCALC_LIBS gencalc_${lib})
    endif()
endforeach()
add_library(gencalc_@NAME@ @LINK_TYPE@ @NAME@_lib.cpp)
target_include_directories(gencalc_@NAME@ PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${Boost_INCLUDE_DIRS})
if(GENCALC_ROOT)
    target_include_directories(gencalc_@NAME@ PUBLIC ${GENCALC_ROOT}/include)
    target_link_directories(gencalc_@NAME@ PUBLIC ${GENCALC_ROOT}/lib)
endif()
target_link_libraries(gencalc_@NAME@ PUBLIC ${GENALGO_BOOST_TARGET} Threads::Threads ${GENCALC_LIBS})
add_library(@NAME@_plugin @LINK_TYPE@ @NAME@_plugin.cpp)
target_include_directories(@NAME@_plugin PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
if(CPPUX_ROOT)
    target_include_directories(@NAME@_plugin PRIVATE ${CPPUX_ROOT}/include)
    target_link_directories(@NAME@_plugin PRIVATE ${CPPUX_ROOT}/lib)
endif()
if(GENCONTAINER_ROOT)
    target_include_directories(@NAME@_plugin PRIVATE ${GENCONTAINER_ROOT}/include)
    target_link_directories(@NAME@_plugin PRIVATE ${GENCONTAINER_ROOT}/lib)
endif()
find_library(GENCONTAINER_COMPONENT_LIB NAMES gencontainer_@NAME@_data gencontainer
             HINTS ${GENCONTAINER_ROOT}/lib ${CMAKE_CURRENT_SOURCE_DIR}/build)
if(GENCONTAINER_COMPONENT_LIB)
    target_link_libraries(@NAME@_plugin PRIVATE ${GENCONTAINER_COMPONENT_LIB})
else()
    message(STATUS "gen_container bridge symbols must be provided by the data component library or the cppux host")
endif()
target_link_libraries(@NAME@_plugin PRIVATE gencalc_@NAME@ Threads::Threads ${CMAKE_DL_LIBS})
set_target_properties(gencalc_@NAME@ @NAME@_plugin PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
set_target_properties(@NAME@_plugin PROPERTIES PREFIX "" OUTPUT_NAME "@NAME@_plugin")
install(TARGETS gencalc_@NAME@ @NAME@_plugin LIBRARY DESTINATION lib ARCHIVE DESTINATION lib RUNTIME DESTINATION bin)
install(FILES @NAME@_abi.h @NAME@_plugin.hpp @NAME@_lib.hpp @NAME@_data_bridge.hpp DESTINATION include/@NAME@)
install(FILES function_catalog.json algo_manifest.json DESTINATION share/@NAME@)
"""
        return (tpl.replace("@VERSION@", VERSION).replace("@NAME@", self.name)
                .replace("@FLAGS@", flags_str).replace("@HINTS@", hints)
                .replace("@NEEDS_BOOST@", "ON" if needs_boost else "OFF")
                .replace("@CALC_LIBS@", calc_libs).replace("@LINK_TYPE@", link_type))
    def _manifest(self, libs, pipe_meta):
        bc = self.p.build_config
        compiler = _compiler_basename(bc.get("compiler") or detect_compiler() or "unknown")
        pipelines = {}
        for n, p in self.p.pipelines.items():
            meta = pipe_meta.get(n, {})
            pipelines[n] = {"precision": p.get("precision","float64"), "stages": len(p.get("stages") or []),
                "parallel": bool(p.get("parallel", False)), "functions_used": meta.get("functions", []),
                "libraries": meta.get("libraries", [])}
        return json.dumps({
            "generator": f"gen_algo {VERSION}", "schema": SCHEMA, "name": self.name,
            "artifact_type": "cppux_abi_plugin", "has_ui": False, "compiler": compiler,
            "build_flags": get_platform_flags(compiler, bc.get("optimize","O3"), bc.get("debug",False), bc.get("flags")),
            "pipelines": pipelines,
            "data_sources": list(self.p.data_sources.keys()), "forms": list(self.p.forms.keys()),
            "abi_functions": ["algo_create","algo_destroy","algo_run","algo_status","algo_result","algo_cancel",
                              "algo_list_pipelines","algo_search_functions","algo_result_bigint",
                              "algo_set_param_bigint","algo_version","algo_precision"],
            "library_abi": ["gencalc_create","gencalc_execute","gencalc_destroy","gencalc_version"],
            "spec_hash": hashlib.sha256(yaml.safe_dump(self.p.spec, sort_keys=True).encode()).hexdigest(),
        }, indent=2)

def emit_data_component(spec, out_dir, gdc_path, diag):
    data = normalize_data_sources(spec)
    if not data: return
    dc_spec = {"apiVersion":"gencontainer/v1","kind":"data_component",
               "metadata":{"name": spec.get("metadata",{}).get("name","algo") + "_data"}, "sources": data}
    out_dir.mkdir(parents=True, exist_ok=True)
    dc_path = out_dir / "data_component.yaml"
    dc_path.write_text(yaml.safe_dump(dc_spec, sort_keys=False), encoding="utf-8")
    diag.info("C200", f"data component spec -> {dc_path}")
    if gdc_path:
        # FIX: run .py generators through the current interpreter; catch OSError.
        cmd = ([sys.executable, gdc_path] if str(gdc_path).endswith(".py") else [gdc_path])
        cmd += ["build", str(dc_path), "-o", str(out_dir / "build")]
        try:
            rc = subprocess.run(cmd, capture_output=True, text=True)
        except OSError as e:
            diag.warn("C201", f"gen_data_component could not be launched: {e}"); return
        if rc.returncode != 0:
            diag.warn("C201", f"gen_data_component failed: {(rc.stderr or rc.stdout or '').strip()[:300]}")
        else:
            diag.info("C202", "data component built successfully")
    else:
        diag.warn("C203", "gen_data_component not found; data layer not compiled")

def run_build(out_dir, diag, jobs=None):
    cmake = detect_cmake()
    if not cmake:
        diag.error("C300", "cmake not found; cannot compile"); return False
    build_dir = out_dir / "build"; build_dir.mkdir(parents=True, exist_ok=True)
    nproc = max(1, int(jobs or os.cpu_count() or 2))
    diag.info("C301", f"cmake configure: {out_dir}")
    rc = subprocess.run([cmake, "-S", str(out_dir), "-B", str(build_dir)], capture_output=True, text=True)
    if rc.returncode != 0:
        detail = ((rc.stderr or "") + "\n" + (rc.stdout or "")).strip()
        diag.error("C302", f"cmake configure failed:\n{detail[:800]}"); return False
    diag.info("C303", f"cmake build ({nproc} jobs)")
    # --config is ignored by single-config generators, required by VS/Xcode.
    rc = subprocess.run([cmake, "--build", str(build_dir), "--config", "Release", "-j", str(nproc)],
                        capture_output=True, text=True)
    if rc.returncode != 0:
        detail = ((rc.stderr or "") + "\n" + (rc.stdout or "")).strip()
        diag.error("C304", f"cmake build failed:\n{detail[:800]}"); return False
    diag.info("C305", "compilation successful")
    return True

def load_spec(path, diag):
    p = Path(path)
    if not p.exists(): diag.error("C000", f"spec not found: {p}"); return None
    try: raw = p.read_text(encoding="utf-8")
    except OSError as e: diag.error("C000", f"cannot read spec: {e}"); return None
    try: spec = yaml.safe_load(raw)
    except yaml.YAMLError as e: diag.error("C000", f"YAML parse error: {e}"); return None
    return spec if spec is not None else {}

def cmd_build(args):
    diag = Diag(strict=args.strict)
    spec = load_spec(args.spec, diag)
    if spec is None: diag.report(args.report); return 1
    parser = AlgoSpecParser(spec, diag)
    if diag.has_errors: diag.report(args.report); return 1
    out = Path(args.out); out.mkdir(parents=True, exist_ok=True)
    emit_data_component(spec, out, args.gdc, diag)
    gen = PluginGenerator(parser, diag)
    files = gen.generate_all()
    for fname, content in files.items():
        dest = out / fname; dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_text(content, encoding="utf-8")
    diag.report(args.report)
    if diag.has_errors: return 1
    print(f"generated '{parser.spec['metadata']['name']}' -> {out} ({len(files)} files)")
    if args.compile:
        ok = run_build(out, diag, args.jobs)
        diag.report(args.report)
        if not ok: return 4
        print(f"compiled successfully -> {out}/build/")
    return 0

def cmd_validate(args):
    diag = Diag(strict=args.strict)
    spec = load_spec(args.spec, diag)
    if spec is None: diag.report(args.report); return 1
    AlgoSpecParser(spec, diag)
    diag.report(args.report)
    return 1 if diag.has_errors else 0

def cmd_search(args):
    query = " ".join(args.query).lower(); words = query.split(); results = []
    for name, info in FUNCTION_REGISTRY.items():
        text = f"{name} {info.get('description','')} {info.get('domain','')} {info.get('symbolic','')} {info.get('signature','')}".lower()
        score = sum(1 for w in words if w in text)
        if score > 0:
            results.append({"name": name, "relevance": round(score / max(len(words),1), 3), **info})
    results.sort(key=lambda x: -x["relevance"]); results = results[:max(1, args.top_k)]
    if args.format == "json":
        print(json.dumps(results, indent=2))
    else:
        for r in results:
            print(f"  [{r['relevance']:.2f}] {r['name']}  {r.get('symbolic',''):16s}  [{r.get('domain','')}]")
            print(f"         {r.get('signature','')}")
            print(f"         {r.get('description','')}")
            if r.get("example"): print(f"         ex: {r['example']}")
            print()
    return 0

def cmd_functions(args):
    cat = FUNCTION_REGISTRY
    if args.domain: cat = {k: v for k, v in cat.items() if v.get("domain") == args.domain}
    if args.format == "json": print(json.dumps(cat, indent=2))
    else:
        for n, i in sorted(cat.items()):
            print(f"  {n:28s} {i.get('symbolic',''):16s} [{i.get('domain',''):16s}] {i.get('description','')[:60]}")
    return 0

def cmd_schema(args):
    schema = {"apiVersion": SCHEMA, "kind": "algorithm",
              "metadata": {"name": "example", "version": "1.0.0"},
              "data": [{"name": "input_data", "backend": "mapdb", "path": "$STATE/ex/",
                         "columns": [{"name": "id", "type": "uuid", "primary_key": True},
                                     {"name": "value", "type": "decimal", "precision": 50}]}],
              "pipelines": [{"name": "example", "precision": "arbitrary", "parallel": True,
                             "input": {"source": "input_data"},
                             "stages": [{"name": "compute", "type": "script",
                                         "script": "result = inner_product(psi, H, psi)"}],
                             "output": {"table": "results", "mode": "append"}}],
              "build": {"compiler": "g++", "optimize": "O3"}}
    print(json.dumps(schema, indent=2) if args.format == "json" else yaml.safe_dump(schema, sort_keys=False))
    return 0

def main(argv=None):
    p = argparse.ArgumentParser(prog="gen_algo.py", description=f"Algorithm compiler -> cppux ABI plugin ({SCHEMA})")
    p.add_argument("--version", action="version", version=f"gen_algo {VERSION} ({SCHEMA})")
    sub = p.add_subparsers(dest="command", required=True)
    b = sub.add_parser("build", help="Validate, generate C++, optionally compile")
    b.add_argument("--spec", required=True); b.add_argument("--out", default="gen/algo")
    b.add_argument("--compile", action="store_true"); b.add_argument("--gdc")
    b.add_argument("--jobs", type=int, default=os.cpu_count() or 2)
    b.add_argument("--strict", action="store_true")
    b.add_argument("--report", choices=["text","json"], default="text"); b.set_defaults(fn=cmd_build)
    v = sub.add_parser("validate", help="Validate only")
    v.add_argument("--spec", required=True); v.add_argument("--strict", action="store_true")
    v.add_argument("--report", choices=["text","json"], default="text"); v.set_defaults(fn=cmd_validate)
    s = sub.add_parser("search", help="Search function catalog")
    s.add_argument("query", nargs="+"); s.add_argument("--top-k", type=int, default=5)
    s.add_argument("--format", choices=["text","json"], default="text"); s.set_defaults(fn=cmd_search)
    f = sub.add_parser("functions", help="List registered functions")
    f.add_argument("--domain"); f.add_argument("--format", choices=["text","json"], default="text"); f.set_defaults(fn=cmd_functions)
    sc = sub.add_parser("schema", help="Print annotated schema")
    sc.add_argument("--format", choices=["yaml","json"], default="yaml"); sc.set_defaults(fn=cmd_schema)
    args = p.parse_args(argv)
    try:
        return args.fn(args)
    except AlgoError as e:
        print(f"fatal: {e}", file=sys.stderr); return 1
    except (OSError, yaml.YAMLError) as e:
        print(f"fatal: {e}", file=sys.stderr); return 1
    except KeyboardInterrupt:
        return 130

if __name__ == "__main__":
    sys.exit(main())
