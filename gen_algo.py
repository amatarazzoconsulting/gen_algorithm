#!/usr/bin/env python3
# =============================================================================
# gen_algo.py v1.3.0 — Algorithm compiler → cppux ABI plugin
#
# Complete build tool: parses genalgo/v1 YAML, validates, generates C++ plugin
# + math library + CMake build system, and optionally compiles everything.
#
# Usage:
#   python gen_algo.py build --spec algo.yaml --out gen/algo [--compile] [--gdc path]
#   python gen_algo.py validate --spec algo.yaml
#   python gen_algo.py search "quantum expectation value"
#   python gen_algo.py functions [--domain quantum]
#   python gen_algo.py schema
#
# Part of the GenContainer family · (c) 2026 Anthony Matarazzo · MIT
# =============================================================================
from __future__ import annotations

import argparse
import hashlib
import json
import os
import platform
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional, Set, Tuple

try:
    import yaml
except ImportError:
    print("gen_algo: PyYAML required (pip install pyyaml)", file=sys.stderr)
    sys.exit(10)

VERSION = "1.3.0"
SCHEMA = "genalgo/v1"

# ---------------------------------------------------------------------------
# Constants
# ---------------------------------------------------------------------------

PRECISION_TYPES = {"float64", "float128", "decimal128", "arbitrary", "bigint"}
STAGE_TYPES = {"script", "function", "visitor", "aggregate", "ai_inference", "geometry", "probability"}
OUTPUT_MODES = {"append", "replace", "upsert"}
BACKENDS = {"mapdb", "memory", "sqlite", "postgresql", "mysql", "csv", "json"}
COLUMN_TYPES = {
    "uuid", "text", "memo", "blob", "int", "real", "bool", "date", "time",
    "datetime", "json", "enum", "ref", "decimal", "money",
    "bigint128", "bigint256", "bigint512", "bigint1024", "bigint_arbitrary",
}
BIGINT_TYPES = {"bigint128", "bigint256", "bigint512", "bigint1024", "bigint_arbitrary"}
FIELD_TYPES = {
    "text", "memo", "int", "decimal", "money", "measure", "date", "time",
    "datetime", "bool", "radio", "combo", "check_group", "slider",
    "signature", "photo", "file", "blob", "barcode", "computed", "ref",
}

PRECISION_CPP = {
    "float64": "double",
    "float128": "boost::multiprecision::float128",
    "decimal128": "boost::multiprecision::cpp_dec_float_50",
    "arbitrary": "boost::multiprecision::cpp_dec_float_100",
    "bigint": "boost::multiprecision::cpp_int",
}

PRECISION_INCLUDES = {
    "float64": [],
    "float128": ["#include <boost/multiprecision/float128.hpp>"],
    "decimal128": ["#include <boost/multiprecision/cpp_dec_float.hpp>"],
    "arbitrary": [
        "#include <boost/multiprecision/cpp_dec_float.hpp>",
        "#include <immintrin.h>",
    ],
    "bigint": [
        "#include <boost/multiprecision/cpp_int.hpp>",
        "#include <boost/multiprecision/integer.hpp>",
        "#include <boost/multiprecision/modular_arithmetic.hpp>",
    ],
}

COLUMN_CPP_FLOAT = {
    "uuid": "std::string", "text": "std::string", "memo": "std::string",
    "blob": "std::vector<uint8_t>", "int": "int64_t", "real": "double",
    "bool": "bool", "date": "std::string", "time": "std::string",
    "datetime": "std::string", "json": "std::string", "enum": "std::string",
    "ref": "std::string", "decimal": "boost::multiprecision::cpp_dec_float_50",
    "money": "boost::multiprecision::cpp_dec_float_50",
}

COLUMN_CPP_BIGINT = dict(COLUMN_CPP_FLOAT)
COLUMN_CPP_BIGINT.update({
    "int": "boost::multiprecision::cpp_int",
    "bigint128": "boost::multiprecision::int128_t",
    "bigint256": "boost::multiprecision::int256_t",
    "bigint512": "boost::multiprecision::int512_t",
    "bigint1024": "boost::multiprecision::int1024_t",
    "bigint_arbitrary": "boost::multiprecision::cpp_int",
})

LIB_INCLUDES = {
    "math": "#include <gencalc/math.hpp>",
    "numerics": "#include <gencalc/numerics.hpp>",
    "linalg": "#include <gencalc/linalg.hpp>",
    "signal": "#include <gencalc/signal.hpp>",
    "geometry": "#include <gencalc/geometry.hpp>",
    "probability": "#include <gencalc/probability.hpp>",
    "stats": "#include <gencalc/stats.hpp>",
    "quantum": "#include <gencalc/quantum.hpp>",
    "ai": "#include <gencalc/ai.hpp>",
    "parallel": "#include <gencalc/parallel.hpp>",
    "bigint": "#include <gencalc/bigint.hpp>",
    "crypto": "#include <gencalc/crypto.hpp>",
}

# ---------------------------------------------------------------------------
# Function registry (dual syntax + descriptions)
# ---------------------------------------------------------------------------

FUNCTION_REGISTRY: Dict[str, dict] = {
    "sqrt": {"symbolic": "√x", "signature": "sqrt(x)", "returns": "numeric_t",
             "description": "Square root of x.", "domain": "math",
             "params": {"x": "radicand"}, "example": "r = sqrt(a*a + b*b)",
             "cpp": "boost::multiprecision::sqrt", "lib": "math"},
    "abs": {"symbolic": "|x|", "signature": "abs(x)", "returns": "numeric_t",
            "description": "Absolute value / magnitude.", "domain": "math",
            "params": {"x": "value"}, "example": "m = abs(v)",
            "cpp": "boost::multiprecision::abs", "lib": "math"},
    "pow": {"symbolic": "x^n", "signature": "pow(x, n)", "returns": "numeric_t",
            "description": "Raise x to power n.", "domain": "math",
            "params": {"x": "base", "n": "exponent"}, "example": "e = pow(f, 2) * hbar",
            "cpp": "boost::multiprecision::pow", "lib": "math"},
    "exp": {"symbolic": "e^x", "signature": "exp(x)", "returns": "numeric_t",
            "description": "Exponential function eˣ.", "domain": "math",
            "params": {"x": "exponent"}, "example": "d = exp(-lam * t)",
            "cpp": "boost::multiprecision::exp", "lib": "math"},
    "log": {"symbolic": "ln(x)", "signature": "log(x)", "returns": "numeric_t",
            "description": "Natural logarithm.", "domain": "math",
            "params": {"x": "argument"}, "example": "H = -sum(p * log(p))",
            "cpp": "boost::multiprecision::log", "lib": "math"},
    "sin": {"symbolic": "sin(θ)", "signature": "sin(x)", "returns": "numeric_t",
            "description": "Trigonometric sine.", "domain": "math",
            "params": {"x": "radians"}, "example": "y = A * sin(w*t)",
            "cpp": "boost::multiprecision::sin", "lib": "math"},
    "cos": {"symbolic": "cos(θ)", "signature": "cos(x)", "returns": "numeric_t",
            "description": "Trigonometric cosine.", "domain": "math",
            "params": {"x": "radians"}, "example": "x = r * cos(th)",
            "cpp": "boost::multiprecision::cos", "lib": "math"},
    "tan": {"symbolic": "tan(θ)", "signature": "tan(x)", "returns": "numeric_t",
            "description": "Trigonometric tangent.", "domain": "math",
            "params": {"x": "radians"}, "example": "slope = tan(angle)",
            "cpp": "boost::multiprecision::tan", "lib": "math"},
    "integrate": {"symbolic": "∫ f dx", "signature": "integrate(f, domain)", "returns": "numeric_t",
                  "description": "Numerical quadrature. Adaptive Gauss-Kronrod.", "domain": "calculus",
                  "params": {"f": "integrand", "domain": "bounds"},
                  "example": "norm = integrate(|ψ|², [0,L])",
                  "cpp": "gencalc::numerics::integrate", "lib": "numerics"},
    "differentiate": {"symbolic": "df/dx", "signature": "differentiate(f, x)", "returns": "numeric_t",
                      "description": "Numerical differentiation.", "domain": "calculus",
                      "params": {"f": "function", "x": "variable"},
                      "example": "v = differentiate(pos, t)",
                      "cpp": "gencalc::numerics::differentiate", "lib": "numerics"},
    "partial": {"symbolic": "∂f/∂x", "signature": "partial(f, x)", "returns": "numeric_t",
                "description": "Partial derivative.", "domain": "calculus",
                "params": {"f": "function", "x": "variable"},
                "example": "gx = partial(V, x)",
                "cpp": "gencalc::numerics::partial_derivative", "lib": "numerics"},
    "laplacian": {"symbolic": "∇²f", "signature": "laplacian(f)", "returns": "numeric_t",
                  "description": "Laplacian operator ∇²f.", "domain": "pde",
                  "params": {"f": "scalar field"},
                  "example": "T = -ℏ²/(2m) * laplacian(ψ)",
                  "cpp": "gencalc::numerics::laplacian", "lib": "numerics"},
    "divergence": {"symbolic": "∇·F", "signature": "divergence(F)", "returns": "numeric_t",
                   "description": "Divergence of vector field.", "domain": "vector_calculus",
                   "params": {"F": "vector field"}, "example": "src = div(E)",
                   "cpp": "gencalc::numerics::divergence", "lib": "numerics"},
    "curl": {"symbolic": "∇×F", "signature": "curl(F)", "returns": "vector_t",
             "description": "Curl of vector field.", "domain": "vector_calculus",
             "params": {"F": "vector field"}, "example": "B = curl(A)",
             "cpp": "gencalc::numerics::curl", "lib": "numerics"},
    "solve": {"symbolic": "Ax=b", "signature": "solve(A, b)", "returns": "vector_t",
              "description": "Solve linear system Ax=b.", "domain": "linear_algebra",
              "params": {"A": "matrix", "b": "vector"}, "example": "x = solve(K, f)",
              "cpp": "gencalc::linalg::solve", "lib": "linalg"},
    "eigenvalues": {"symbolic": "λᵢ(M)", "signature": "eigenvalues(M)", "returns": "vector_t",
                    "description": "Eigenvalues of square matrix.", "domain": "linear_algebra",
                    "params": {"M": "matrix"}, "example": "E = eigenvalues(H)",
                    "cpp": "gencalc::linalg::eigenvalues", "lib": "linalg"},
    "eigenvectors": {"symbolic": "vᵢ(M)", "signature": "eigenvectors(M)", "returns": "matrix_t",
                     "description": "Eigenvectors as matrix columns.", "domain": "linear_algebra",
                     "params": {"M": "matrix"}, "example": "ψ = eigenvectors(H)",
                     "cpp": "gencalc::linalg::eigenvectors", "lib": "linalg"},
    "determinant": {"symbolic": "det(A)", "signature": "determinant(A)", "returns": "numeric_t",
                    "description": "Matrix determinant.", "domain": "linear_algebra",
                    "params": {"A": "matrix"}, "example": "J = det(Jac)",
                    "cpp": "gencalc::linalg::determinant", "lib": "linalg"},
    "inverse": {"symbolic": "A⁻¹", "signature": "inverse(A)", "returns": "matrix_t",
                "description": "Matrix inverse.", "domain": "linear_algebra",
                "params": {"A": "matrix"}, "example": "G = inv(H - E*I)",
                "cpp": "gencalc::linalg::inverse", "lib": "linalg"},
    "transpose": {"symbolic": "Aᵀ", "signature": "transpose(A)", "returns": "matrix_t",
                  "description": "Matrix transpose.", "domain": "linear_algebra",
                  "params": {"A": "matrix"}, "example": "At = transpose(A)",
                  "cpp": "gencalc::linalg::transpose", "lib": "linalg"},
    "trace": {"symbolic": "Tr(A)", "signature": "trace(A)", "returns": "numeric_t",
              "description": "Sum of diagonal elements.", "domain": "linear_algebra",
              "params": {"A": "matrix"}, "example": "Z = trace(exp(-β*H))",
              "cpp": "gencalc::linalg::trace", "lib": "linalg"},
    "dot": {"symbolic": "A·B", "signature": "dot(A, B)", "returns": "numeric_t",
            "description": "Dot product.", "domain": "linear_algebra",
            "params": {"A": "vector", "B": "vector"}, "example": "w = dot(F, d)",
            "cpp": "gencalc::geometry::dot_product", "lib": "geometry"},
    "cross": {"symbolic": "A×B", "signature": "cross(A, B)", "returns": "vector_t",
              "description": "Cross product (3D).", "domain": "linear_algebra",
              "params": {"A": "3-vector", "B": "3-vector"}, "example": "τ = cross(r, F)",
              "cpp": "gencalc::geometry::cross_product", "lib": "geometry"},
    "norm_squared": {"symbolic": "|ψ|²", "signature": "norm_squared(v)", "returns": "numeric_t",
                     "description": "Squared L2 norm.", "domain": "math",
                     "params": {"v": "vector"}, "example": "ρ = norm_squared(ψ)",
                     "cpp": "gencalc::linalg::norm_squared", "lib": "linalg"},
    "inner_product": {"symbolic": "⟨a|O|b⟩", "signature": "inner_product(bra, op, ket)",
                      "returns": "numeric_t",
                      "description": "Quantum matrix element ⟨a|O|b⟩.", "domain": "quantum",
                      "params": {"bra": "⟨a|", "op": "operator", "ket": "|b⟩"},
                      "example": "E = inner_product(ψ, H, ψ)",
                      "cpp": "gencalc::quantum::inner_product", "lib": "quantum"},
    "expectation_value": {"symbolic": "⟨ψ|O|ψ⟩", "signature": "expectation_value(ψ, O)",
                          "returns": "numeric_t",
                          "description": "Quantum expectation value.", "domain": "quantum",
                          "params": {"ψ": "state", "O": "observable"},
                          "example": "⟨x⟩ = expectation_value(ψ, x_op)",
                          "cpp": "gencalc::quantum::expectation_value", "lib": "quantum"},
    "commutator": {"symbolic": "[A,B]", "signature": "commutator(A, B)", "returns": "matrix_t",
                   "description": "Commutator AB−BA.", "domain": "quantum",
                   "params": {"A": "operator", "B": "operator"},
                   "example": "[x,p] = commutator(x_op, p_op)",
                   "cpp": "gencalc::quantum::commutator", "lib": "quantum"},
    "tensor_product": {"symbolic": "A⊗B", "signature": "tensor_product(A, B)", "returns": "matrix_t",
                       "description": "Kronecker/tensor product.", "domain": "quantum",
                       "params": {"A": "matrix", "B": "matrix"},
                       "example": "H = tensor_product(H1, I2)",
                       "cpp": "gencalc::quantum::tensor_product", "lib": "quantum"},
    "fft": {"symbolic": "𝓕{f}", "signature": "fft(signal)", "returns": "complex_vector_t",
            "description": "Fast Fourier Transform.", "domain": "signal",
            "params": {"signal": "input array"}, "example": "spec = fft(ts)",
            "cpp": "gencalc::signal::fft", "lib": "signal"},
    "ifft": {"symbolic": "𝓕⁻¹{F}", "signature": "ifft(spectrum)", "returns": "complex_vector_t",
             "description": "Inverse FFT.", "domain": "signal",
             "params": {"spectrum": "frequency array"}, "example": "sig = ifft(spec)",
             "cpp": "gencalc::signal::ifft", "lib": "signal"},
    "convolve": {"symbolic": "f*g", "signature": "convolve(f, g)", "returns": "vector_t",
                 "description": "Convolution of two signals.", "domain": "signal",
                 "params": {"f": "signal", "g": "kernel"}, "example": "out = convolve(s, k)",
                 "cpp": "gencalc::signal::convolve", "lib": "signal"},
    "distance": {"symbolic": "d(a,b)", "signature": "distance(a, b, metric)", "returns": "numeric_t",
                 "description": "Point distance.", "domain": "geometry",
                 "params": {"a": "point", "b": "point", "metric": "name"},
                 "example": "r = distance(a, b, 'euclidean')",
                 "cpp": "gencalc::geometry::distance", "lib": "geometry"},
    "area": {"symbolic": "A", "signature": "area(vertices)", "returns": "numeric_t",
             "description": "Polygon area.", "domain": "geometry",
             "params": {"vertices": "points"}, "example": "A = area(poly)",
             "cpp": "gencalc::geometry::area", "lib": "geometry"},
    "volume": {"symbolic": "V", "signature": "volume(mesh)", "returns": "numeric_t",
               "description": "3D volume.", "domain": "geometry",
               "params": {"mesh": "3D points"}, "example": "V = volume(cell)",
               "cpp": "gencalc::geometry::volume", "lib": "geometry"},
    "normalize": {"symbolic": "v̂", "signature": "normalize(v)", "returns": "vector_t",
                  "description": "Unit vector.", "domain": "geometry",
                  "params": {"v": "vector"}, "example": "n = normalize(g)",
                  "cpp": "gencalc::geometry::normalize", "lib": "geometry"},
    "sample": {"symbolic": "X~𝒟", "signature": "sample(dist, params, n)", "returns": "vector_t",
               "description": "Random samples from distribution.", "domain": "probability",
               "params": {"dist": "name", "params": "dist params", "n": "count"},
               "example": "noise = sample('normal', {mean:0,std:1}, 10000)",
               "cpp": "gencalc::probability::sample", "lib": "probability"},
    "pdf": {"symbolic": "f(x)", "signature": "pdf(dist, x, params)", "returns": "numeric_t",
            "description": "Probability density at x.", "domain": "probability",
            "params": {"dist": "name", "x": "point", "params": "params"},
            "example": "L = pdf('normal', x, {mean:μ, std:σ})",
            "cpp": "gencalc::probability::pdf", "lib": "probability"},
    "cdf": {"symbolic": "F(x)", "signature": "cdf(dist, x, params)", "returns": "numeric_t",
            "description": "Cumulative distribution P(X≤x).", "domain": "probability",
            "params": {"dist": "name", "x": "point", "params": "params"},
            "example": "p = 1 - cdf('chi2', stat, {df:k})",
            "cpp": "gencalc::probability::cdf", "lib": "probability"},
    "mean": {"symbolic": "μ", "signature": "mean(data)", "returns": "numeric_t",
             "description": "Arithmetic mean.", "domain": "stats",
             "params": {"data": "dataset"}, "example": "μ = mean(E)",
             "cpp": "gencalc::stats::mean", "lib": "stats"},
    "variance": {"symbolic": "σ²", "signature": "variance(data)", "returns": "numeric_t",
                 "description": "Sample variance.", "domain": "stats",
                 "params": {"data": "dataset"}, "example": "σ² = var(m)",
                 "cpp": "gencalc::stats::variance", "lib": "stats"},
    "stddev": {"symbolic": "σ", "signature": "stddev(data)", "returns": "numeric_t",
               "description": "Standard deviation.", "domain": "stats",
               "params": {"data": "dataset"}, "example": "σ = stddev(d)",
               "cpp": "gencalc::stats::stddev", "lib": "stats"},
    "correlation": {"symbolic": "ρ", "signature": "correlation(X, Y)", "returns": "numeric_t",
                    "description": "Pearson correlation.", "domain": "stats",
                    "params": {"X": "dataset", "Y": "dataset"}, "example": "r = corr(T,P)",
                    "cpp": "gencalc::stats::correlation", "lib": "stats"},
    "t_test": {"symbolic": "t-test", "signature": "t_test(a, b)", "returns": "test_result_t",
               "description": "Student's t-test.", "domain": "stats",
               "params": {"a": "group A", "b": "group B"}, "example": "r = t_test(tr,ctrl)",
               "cpp": "gencalc::stats::t_test", "lib": "stats"},
    "sum": {"symbolic": "Σ", "signature": "sum(var, start, end, expr)", "returns": "numeric_t",
            "description": "Parallel summation.", "domain": "discrete",
            "params": {"var": "index", "start": "lower", "end": "upper", "expr": "summand"},
            "example": "S = sum(i, 0, N, E[i])",
            "cpp": "gencalc::parallel::parallel_sum", "lib": "parallel"},
    "product": {"symbolic": "Π", "signature": "product(var, start, end, expr)", "returns": "numeric_t",
                "description": "Parallel product.", "domain": "discrete",
                "params": {"var": "index", "start": "lower", "end": "upper", "expr": "factor"},
                "example": "P = product(i, 0, N, λ[i])",
                "cpp": "gencalc::parallel::parallel_product", "lib": "parallel"},
    "reduce": {"symbolic": "⊕", "signature": "reduce(op, values)", "returns": "numeric_t",
               "description": "Parallel reduction.", "domain": "parallel",
               "params": {"op": "operator", "values": "dataset"},
               "example": "total = reduce('sum', vals)",
               "cpp": "gencalc::parallel::reduce", "lib": "parallel"},
    "infer": {"symbolic": "AI(m,x)", "signature": "infer(channel, input)", "returns": "tensor_t",
              "description": "AI model inference.", "domain": "ai",
              "params": {"channel": "model", "input": "data"},
              "example": "y = infer('pot_v2', desc)",
              "cpp": "gencalc::ai::infer", "lib": "ai"},
    "optimize": {"symbolic": "argmin", "signature": "optimize(obj, bounds, method)",
                 "returns": "opt_result_t",
                 "description": "Numerical optimization.", "domain": "ai",
                 "params": {"obj": "objective", "bounds": "bounds", "method": "optimizer"},
                 "example": "r = optimize(loss, bounds, 'bayesian')",
                 "cpp": "gencalc::ai::optimize", "lib": "ai"},
    "embed": {"symbolic": "E(x)", "signature": "embed(data, model)", "returns": "vector_t",
              "description": "Generate embedding vector.", "domain": "ai",
              "params": {"data": "input", "model": "model"},
              "example": "v = embed(smiles, 'chem_v2')",
              "cpp": "gencalc::ai::embed", "lib": "ai"},
    # ── Big integer operations ────────────────────────────────────────
    "bigint": {"symbolic": "ℤ(n)", "signature": "bigint(value)", "returns": "bigint_t",
               "description": "Construct arbitrary-precision integer.", "domain": "bigint",
               "params": {"value": "numeric or string"}, "example": "n = bigint('0xDEAD')",
               "cpp": "boost::multiprecision::cpp_int", "lib": "bigint"},
    "bigint_mod": {"symbolic": "a mod n", "signature": "bigint_mod(a, n)", "returns": "bigint_t",
                   "description": "Modular reduction. Constant-time.", "domain": "bigint",
                   "params": {"a": "dividend", "n": "modulus"},
                   "example": "r = bigint_mod(exp_val, mod)",
                   "cpp": "gencalc::bigint::mod", "lib": "bigint"},
    "bigint_powm": {"symbolic": "aᵉ mod n", "signature": "bigint_powm(base, exp, mod)",
                    "returns": "bigint_t",
                    "description": "Modular exponentiation. Montgomery multiplication.",
                    "domain": "bigint",
                    "params": {"base": "base", "exp": "exponent", "mod": "modulus"},
                    "example": "c = bigint_powm(m, e, n)",
                    "cpp": "gencalc::bigint::powm", "lib": "bigint"},
    "bigint_gcd": {"symbolic": "gcd(a,b)", "signature": "bigint_gcd(a, b)", "returns": "bigint_t",
                   "description": "Greatest common divisor. Lehmer's algorithm.",
                   "domain": "bigint",
                   "params": {"a": "integer", "b": "integer"},
                   "example": "g = bigint_gcd(n, phi)",
                   "cpp": "gencalc::bigint::gcd", "lib": "bigint"},
    "bigint_inv_mod": {"symbolic": "a⁻¹ mod n", "signature": "bigint_inv_mod(a, n)",
                       "returns": "bigint_t",
                       "description": "Modular multiplicative inverse.",
                       "domain": "bigint",
                       "params": {"a": "value", "n": "modulus"},
                       "example": "d = bigint_inv_mod(e, phi)",
                       "cpp": "gencalc::bigint::inv_mod", "lib": "bigint"},
    "bigint_is_prime": {"symbolic": "prime?(n)", "signature": "bigint_is_prime(n, rounds)",
                        "returns": "bool",
                        "description": "Miller-Rabin primality test.",
                        "domain": "bigint",
                        "params": {"n": "candidate", "rounds": "test rounds"},
                        "example": "if bigint_is_prime(c, 40): use(c)",
                        "cpp": "gencalc::bigint::is_prime", "lib": "bigint"},
    "sha256_bigint": {"symbolic": "SHA256ₙ(d)", "signature": "sha256_bigint(data)",
                      "returns": "bigint256_t",
                      "description": "SHA-256 hash as 256-bit big integer.",
                      "domain": "crypto",
                      "params": {"data": "input"}, "example": "h = sha256_bigint(prev||val)",
                      "cpp": "gencalc::crypto::sha256_bigint", "lib": "crypto"},
    "hmac_sha512_bigint": {"symbolic": "HMAC₅₁₂(k,m)", "signature": "hmac_sha512_bigint(key, msg)",
                           "returns": "bigint512_t",
                           "description": "HMAC-SHA-512 as 512-bit big integer.",
                           "domain": "crypto",
                           "params": {"key": "key", "msg": "message"},
                           "example": "chain = hmac_sha512_bigint(prev, hash)",
                           "cpp": "gencalc::crypto::hmac_sha512_bigint", "lib": "crypto"},
    "merkle_root_bigint": {"symbolic": "Merkle(d)", "signature": "merkle_root_bigint(leaves)",
                           "returns": "bigint256_t",
                           "description": "Merkle tree root over bigint leaves.",
                           "domain": "crypto",
                           "params": {"leaves": "list"}, "example": "root = merkle_root_bigint(hashes)",
                           "cpp": "gencalc::crypto::merkle_root_bigint", "lib": "crypto"},
    "ecdsa_sign_bigint": {"symbolic": "Sign(m,k)", "signature": "ecdsa_sign_bigint(msg, key)",
                          "returns": "ecdsa_sig_t",
                          "description": "ECDSA signature. Returns .r and .s bigint fields.",
                          "domain": "crypto",
                          "params": {"msg": "hash", "key": "private key"},
                          "example": "sig = ecdsa_sign_bigint(hash, priv)",
                          "cpp": "gencalc::crypto::ecdsa_sign_bigint", "lib": "crypto"},
    "ecdsa_verify_bigint": {"symbolic": "Verify(m,r,s,Q)", "signature": "ecdsa_verify_bigint(msg,r,s,pub)",
                            "returns": "bool",
                            "description": "ECDSA verification.",
                            "domain": "crypto",
                            "params": {"msg": "hash", "r": "r", "s": "s", "pub": "public key"},
                            "example": "ok = ecdsa_verify_bigint(h, r, s, pub)",
                            "cpp": "gencalc::crypto::ecdsa_verify_bigint", "lib": "crypto"},
    "bigint_to_hex": {"symbolic": "hex(n)", "signature": "bigint_to_hex(n)", "returns": "string",
                      "description": "Big integer to hex string.", "domain": "bigint",
                      "params": {"n": "bigint"}, "example": "s = bigint_to_hex(n)",
                      "cpp": "gencalc::bigint::to_hex", "lib": "bigint"},
    "bigint_from_hex": {"symbolic": "ℤ(hex)", "signature": "bigint_from_hex(s)", "returns": "bigint_t",
                        "description": "Hex string to big integer.", "domain": "bigint",
                        "params": {"s": "hex string"}, "example": "n = bigint_from_hex('DEAD')",
                        "cpp": "gencalc::bigint::from_hex", "lib": "bigint"},
    "bigint_bit_length": {"symbolic": "bits(n)", "signature": "bigint_bit_length(n)", "returns": "size_t",
                          "description": "Number of significant bits.", "domain": "bigint",
                          "params": {"n": "bigint"}, "example": "if bigint_bit_length(n)<2048: reject()",
                          "cpp": "gencalc::bigint::bit_length", "lib": "bigint"},
}

SYMBOLIC_PATTERNS = [
    (re.compile(r"⟨\s*(\w+)\s*\|\s*(\w+)\s*\|\s*(\w+)\s*⟩"), r"inner_product(\1, \2, \3)"),
    (re.compile(r"\|(\w+)\|²"), r"norm_squared(\1)"),
    (re.compile(r"\|(\w+)\|(?!²)"), r"abs(\1)"),
    (re.compile(r"(\w+)²"), r"pow(\1, 2)"),
    (re.compile(r"(\w+)³"), r"pow(\1, 3)"),
    (re.compile(r"(\w+)\s+mod\s+(\w+)"), r"bigint_mod(\1, \2)"),
    (re.compile(r"(\w+)\s*\^\s*(\w+)\s+mod\s+(\w+)"), r"bigint_powm(\1, \2, \3)"),
    (re.compile(r"ℏ"), "hbar"), (re.compile(r"∇²"), "laplacian"),
    (re.compile(r"∇·"), "divergence"), (re.compile(r"∇×"), "curl"),
    (re.compile(r"∇"), "nabla"), (re.compile(r"∂"), "partial"),
    (re.compile(r"∫"), "integrate"), (re.compile(r"Σ"), "sum"),
    (re.compile(r"Π"), "product"), (re.compile(r"√"), "sqrt"),
    (re.compile(r"⊗"), "tensor_product"), (re.compile(r"·"), "dot"),
    (re.compile(r"×"), "cross"), (re.compile(r"≤"), "<="),
    (re.compile(r"≥"), ">="), (re.compile(r"≠"), "!="),
    (re.compile(r"π"), "pi"), (re.compile(r"∞"), "INFINITY"),
    (re.compile(r"ψ"), "psi"), (re.compile(r"Ψ"), "Psi"),
    (re.compile(r"φ"), "phi"), (re.compile(r"Φ"), "Phi"),
    (re.compile(r"α"), "alpha"), (re.compile(r"β"), "beta"),
    (re.compile(r"γ"), "gamma"), (re.compile(r"δ"), "delta"),
    (re.compile(r"ε"), "epsilon"), (re.compile(r"λ"), "lambda"),
    (re.compile(r"μ"), "mu"), (re.compile(r"σ"), "sigma"),
    (re.compile(r"ω"), "omega"), (re.compile(r"Ω"), "Omega"),
    (re.compile(r"θ"), "theta"), (re.compile(r"ρ"), "rho"),
    (re.compile(r"τ"), "tau"), (re.compile(r"χ"), "chi"),
    (re.compile(r"ξ"), "xi"),
]

# ---------------------------------------------------------------------------
# Diagnostics
# ---------------------------------------------------------------------------

class AlgoError(Exception):
    def __init__(self, code, msg):
        super().__init__(f"{code}: {msg}")
        self.code = code

class Diag:
    def __init__(self, strict=False):
        self.strict = strict
        self.items: List[Dict[str, str]] = []
    def error(self, code, msg, path=""):
        self.items.append({"level": "error", "code": code, "message": msg, "path": path})
    def warn(self, code, msg, path=""):
        self.items.append({"level": "error" if self.strict else "warning",
                           "code": code, "message": msg, "path": path})
    def info(self, code, msg, path=""):
        self.items.append({"level": "info", "code": code, "message": msg, "path": path})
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

# ---------------------------------------------------------------------------
# Script compiler
# ---------------------------------------------------------------------------

class ScriptCompiler:
    def __init__(self, cpp_type, diag, path):
        self.cpp_type = cpp_type
        self.diag = diag
        self.path = path
        self.required_libs: Set[str] = set()
        self.used_functions: Set[str] = set()

    def normalize(self, script):
        result = script
        for pat, repl in SYMBOLIC_PATTERNS:
            result = pat.sub(repl, result)
        return result

    def compile(self, script):
        normalized = self.normalize(script)
        lines = []
        for lineno, raw in enumerate(normalized.strip().split("\n"), 1):
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            try:
                lines.append(f"        {self._compile_line(line)}")
            except Exception as e:
                self.diag.error("C100", f"line {lineno}: {e}", f"{self.path}:{lineno}")
                lines.append(f"        // ERROR: {e}")
        return "\n".join(lines)

    def _compile_line(self, line):
        # Function registry replacement
        for fname, info in FUNCTION_REGISTRY.items():
            pat = re.compile(rf"\b{re.escape(fname)}\s*\(")
            if pat.search(line):
                line = pat.sub(f"{info['cpp']}(", line)
                self.required_libs.add(info["lib"])
                self.used_functions.add(fname)

        # bigint() constructor
        line = re.sub(r"bigint\(\s*'([^']+)'\s*\)",
                       r'boost::multiprecision::cpp_int("\1")', line)
        line = re.sub(r'bigint\(\s*"([^"]+)"\s*\)',
                       r'boost::multiprecision::cpp_int("\1")', line)
        line = re.sub(r"bigint\(\s*(\d+)\s*\)",
                       r"boost::multiprecision::cpp_int(\1)", line)

        # Field access
        def fld(m):
            p, f = m.group(1), m.group(2)
            if p == "input": return f"in_row.{f}"
            if p == "output": return f"out_row.{f}"
            if p == "params": return f'p.at("{f}")'
            return m.group(0)
        line = re.sub(r"(input|output|params)\.(\w+)", fld, line)

        # for loop
        m = re.match(r"for\s+(\w+)\s+in\s+range\((\w+)\)", line)
        if m:
            return f"for (size_t {m.group(1)} = 0; {m.group(1)} < static_cast<size_t>({m.group(2)}); ++{m.group(1)}) {{"

        # Assignment
        m = re.match(r"^(\w+)\s*=\s*(.+)$", line)
        if m:
            return f"{self.cpp_type} {m.group(1)} = {m.group(2)};"

        if not line.endswith((";", "{")):
            line += ";"
        return line

    def doxygen(self):
        out = {}
        for fn in self.used_functions:
            info = FUNCTION_REGISTRY.get(fn)
            if info:
                out[fn] = (
                    f"/** @brief {info['description']}\n"
                    f" *  @signature {info['signature']}\n"
                    f" *  @domain {info['domain']}\n"
                    f" *  @example {info['example']}\n */")
        return out

# ---------------------------------------------------------------------------
# Spec parser + validator
# ---------------------------------------------------------------------------

class AlgoSpecParser:
    def __init__(self, spec, diag):
        self.spec = spec
        self.diag = diag
        self.pipelines: Dict[str, dict] = {}
        self.data_sources: Dict[str, dict] = {}
        self.forms: Dict[str, dict] = {}
        self.build_config: dict = {}
        self._parse()

    def _parse(self):
        if self.spec.get("apiVersion") != SCHEMA:
            self.diag.error("C001", f"apiVersion must be {SCHEMA}", "apiVersion")
        if self.spec.get("kind") != "algorithm":
            self.diag.error("C002", "kind must be 'algorithm'", "kind")
        meta = self.spec.get("metadata", {})
        if not meta.get("name"):
            self.diag.error("C003", "metadata.name required", "metadata")
        if not re.match(r"^[a-z][a-z0-9_]{0,63}$", str(meta.get("name", ""))):
            self.diag.error("C004", "metadata.name must match [a-z][a-z0-9_]{0,63}", "metadata.name")

        # Data sources
        for src in self.spec.get("data", []) or []:
            n = src.get("name")
            if not n:
                self.diag.error("C030", "data source missing name", "data"); continue
            if src.get("backend") not in BACKENDS:
                self.diag.error("C031", f"invalid backend '{src.get('backend')}'", f"data.{n}")
            cols = {}
            for c in src.get("columns", []):
                cn = c.get("name")
                ct = c.get("type")
                if ct not in COLUMN_TYPES:
                    self.diag.error("C032", f"column '{cn}' invalid type '{ct}'", f"data.{n}")
                cols[cn] = c
            self.data_sources[n] = {"spec": src, "columns": cols}

        # Forms
        for f in self.spec.get("forms", []) or []:
            fn = f.get("name")
            if fn:
                self.forms[fn] = f

        # Pipelines
        for i, p in enumerate(self.spec.get("pipelines", []) or []):
            pn = p.get("name")
            path = f"pipelines[{i}]"
            if not pn:
                self.diag.error("C010", "pipeline missing name", path); continue
            if pn in self.pipelines:
                self.diag.error("C011", f"duplicate pipeline '{pn}'", path); continue
            self._validate_pipeline(pn, p, path)
            self.pipelines[pn] = p

        # Build config
        self.build_config = self.spec.get("build", {})

    def _validate_pipeline(self, name, pipe, path):
        prec = pipe.get("precision", "float64")
        if prec not in PRECISION_TYPES:
            self.diag.error("C020", f"invalid precision '{prec}'", f"{path}.precision")
        inp = pipe.get("input", {})
        if inp.get("source") and inp["source"] not in self.data_sources:
            self.diag.error("C021", f"unknown input source '{inp['source']}'", f"{path}.input")
        stages = pipe.get("stages", [])
        if not stages:
            self.diag.error("C022", "pipeline has no stages", path)
        names_seen = set()
        for j, s in enumerate(stages):
            sp = f"{path}.stages[{j}]"
            sn = s.get("name")
            if not sn:
                self.diag.error("C023", "stage missing name", sp); continue
            if sn in names_seen:
                self.diag.error("C024", f"duplicate stage name '{sn}'", sp)
            names_seen.add(sn)
            st = s.get("type", "script")
            if st not in STAGE_TYPES:
                self.diag.error("C025", f"invalid stage type '{st}'", f"{sp}.type")
            if st == "script" and not s.get("script"):
                self.diag.error("C026", "script stage missing body", sp)
            if st == "function" and not s.get("function"):
                self.diag.error("C027", "function stage missing function", sp)
            if st == "visitor" and not s.get("visitor"):
                self.diag.error("C028", "visitor stage missing visitor", sp)
        out = pipe.get("output", {})
        if out.get("mode") and out["mode"] not in OUTPUT_MODES:
            self.diag.error("C029", f"invalid output mode '{out['mode']}'", f"{path}.output")

# ---------------------------------------------------------------------------
# Build tool detection
# ---------------------------------------------------------------------------

def detect_compiler(preferred=None):
    if preferred:
        if shutil.which(preferred):
            return preferred
    for c in ["g++", "clang++", "cl"]:
        if shutil.which(c):
            return c
    return None

def detect_cmake():
    return shutil.which("cmake")

def get_platform_flags(compiler, optimize="O3", debug=False, extra_flags=None):
    flags = []
    system = platform.system()
    if compiler in ("g++", "clang++"):
        flags.extend(["-std=c++20", "-Wall", "-Wextra", "-fPIC"])
        flags.append(f"-{optimize}" if not debug else "-O0 -g -DDEBUG")
        if system == "Linux":
            flags.extend(["-mavx2", "-mfma", "-pthread"])
        elif system == "Darwin":
            flags.extend(["-mavx2", "-mfma"])  # Apple Silicon uses NEON but x86 Rosetta supports AVX2
    elif compiler == "cl":
        flags.extend(["/std:c++20", "/EHsc", "/W3"])
        flags.append(f"/{optimize}" if not debug else "/Od /Zi /DDEBUG")
        flags.extend(["/arch:AVX2"])
    if extra_flags:
        flags.extend(extra_flags)
    return flags

# ---------------------------------------------------------------------------
# C++ code generator
# ---------------------------------------------------------------------------

class PluginGenerator:
    def __init__(self, parser: AlgoSpecParser, diag: Diag):
        self.p = parser
        self.diag = diag
        self.name = parser.spec.get("metadata", {}).get("name", "algo")

    def generate_all(self) -> Dict[str, str]:
        files = {}
        all_libs: Set[str] = set()
        all_doxy: Dict[str, str] = {}
        pipeline_srcs = []

        for pname, pipe in self.p.pipelines.items():
            src, libs, doxy = self._gen_pipeline(pname, pipe)
            pipeline_srcs.append(src)
            all_libs.update(libs)
            all_doxy.update(doxy)

        files[f"{self.name}_abi.h"] = self._abi_header()
        files[f"{self.name}_plugin.hpp"] = self._plugin_header(all_libs)
        files[f"{self.name}_plugin.cpp"] = self._plugin_source(pipeline_srcs, all_doxy)
        files[f"{self.name}_lib.hpp"] = self._lib_header(all_libs)
        files[f"{self.name}_lib.cpp"] = self._lib_source()
        files["CMakeLists.txt"] = self._cmake(all_libs)
        files["function_catalog.json"] = json.dumps(
            {n: {k: v for k, v in info.items() if k != "cpp"}
             for n, info in FUNCTION_REGISTRY.items()}, indent=2)
        files["algo_manifest.json"] = self._manifest(all_libs, all_doxy)
        return files

    def _abi_header(self):
        guard = f"{self.name.upper()}_ABI_H"
        return f"""/**
 * {self.name} — Stable C ABI for cppux plugin host
 * Generated by gen_algo {VERSION}
 */
#ifndef {guard}
#define {guard}
#ifdef __cplusplus
extern "C" {{
#endif
#include <stddef.h>
#include <stdint.h>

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

    def _plugin_header(self, libs):
        includes = ["#pragma once", "#include <string>", "#include <vector>",
                     "#include <unordered_map>", "#include <memory>", "#include <mutex>",
                     "#include <atomic>", "#include <thread>"]
        precs = {p.get("precision", "float64") for p in self.p.pipelines.values()}
        for pr in precs:
            includes.extend(PRECISION_INCLUDES.get(pr, []))
        for lib in sorted(libs):
            if lib in LIB_INCLUDES:
                includes.append(LIB_INCLUDES[lib])
        decls = []
        for pn, pipe in self.p.pipelines.items():
            ct = PRECISION_CPP[pipe.get("precision", "float64")]
            decls.append(f"""
using numeric_t_{pn} = {ct};
struct Row_{pn} {{ std::unordered_map<std::string, numeric_t_{pn}> fields; }};
struct Result_{pn} {{
    bool success; std::string message;
    std::vector<Row_{pn}> rows;
    std::unordered_map<std::string, numeric_t_{pn}> scalars;
}};
Result_{pn} run_pipeline_{pn}(const std::unordered_map<std::string, numeric_t_{pn}>& params);
""")
        guard = f"{self.name.upper()}_PLUGIN_HPP"
        return "\n".join(includes) + f"\n\n#ifndef {guard}\n#define {guard}\nnamespace gen_algo {{\n" + \
               "\n".join(decls) + f"\n}} // namespace gen_algo\n#endif\n"

    def _gen_pipeline(self, pname, pipe):
        ct = PRECISION_CPP[pipe.get("precision", "float64")]
        parallel = pipe.get("parallel", False)
        stages = pipe.get("stages", [])
        inp = pipe.get("input", {})
        out = pipe.get("output", {})
        compiler = ScriptCompiler(ct, self.diag, f"pipelines.{pname}")

        stage_funcs, stage_calls = [], []
        for i, stage in enumerate(stages):
            sn = stage.get("name", f"stage_{i}")
            st = stage.get("type", "script")
            if st == "script":
                body = compiler.compile(stage.get("script", ""))
                chunks = stage.get("parallel_chunks")
                if parallel and chunks and int(chunks) > 1:
                    func = f"""
static Result_{pname} stage_{sn}(const std::vector<Row_{pname}>& in,
                                  const std::unordered_map<std::string,{ct}>& p) {{
    Result_{pname} r; r.success = true;
    size_t total = in.size(), chunk = std::max(size_t(1), total/{chunks});
    r.rows.resize(total);
    auto work = [&](size_t s, size_t e) {{
        for (size_t i=s; i<e && i<total; ++i) {{
            const auto& in_row = in[i]; auto& out_row = r.rows[i];
{body}
        }}
    }};
    std::vector<std::thread> ts;
    for (size_t c=0; c<{chunks}; ++c) {{
        size_t s=c*chunk, e=std::min(s+chunk,total);
        if (s>=total) break;
        ts.emplace_back(work, s, e);
    }}
    for (auto& t : ts) t.join();
    return r;
}}"""
                else:
                    func = f"""
static Result_{pname} stage_{sn}(const std::vector<Row_{pname}>& in,
                                  const std::unordered_map<std::string,{ct}>& p) {{
    Result_{pname} r; r.success = true; r.rows.resize(in.size());
    for (size_t i=0; i<in.size(); ++i) {{
        const auto& in_row = in[i]; auto& out_row = r.rows[i];
{body}
    }}
    return r;
}}"""
            elif st == "function":
                lib = stage.get("library", "gencalc")
                fn = stage.get("function", "identity")
                func = f"""
static Result_{pname} stage_{sn}(const std::vector<Row_{pname}>& in,
                                  const std::unordered_map<std::string,{ct}>& p) {{
    Result_{pname} r; r.success = true;
    r.rows = gencalc::dispatch("{lib}", "{fn}", in);
    return r;
}}"""
            elif st == "aggregate":
                agg = stage.get("function", "sum")
                func = f"""
static Result_{pname} stage_{sn}(const std::vector<Row_{pname}>& in,
                                  const std::unordered_map<std::string,{ct}>& p) {{
    Result_{pname} r; r.success = true;
    r.scalars["result"] = gencalc::stats::{agg}(in);
    r.rows = in; return r;
}}"""
            elif st == "ai_inference":
                ch = stage.get("channel", "")
                func = f"""
static Result_{pname} stage_{sn}(const std::vector<Row_{pname}>& in,
                                  const std::unordered_map<std::string,{ct}>& p) {{
    Result_{pname} r; r.success = true;
    r.rows = gencalc::ai::infer_batch("{ch}", in);
    return r;
}}"""
            else:
                func = f"""
static Result_{pname} stage_{sn}(const std::vector<Row_{pname}>& in,
                                  const std::unordered_map<std::string,{ct}>& p) {{
    Result_{pname} r; r.success = true; r.rows = in; return r;
}}"""
            stage_funcs.append(func)
            stage_calls.append(
                f"    auto r_{sn} = stage_{sn}(cur, params);\n"
                f"    if (!r_{sn}.success) {{ res.success=false; res.message=\"{sn}: \"+r_{sn}.message; return res; }}\n"
                f"    cur = r_{sn}.rows;\n"
                f"    for (auto& [k,v]:r_{sn}.scalars) res.scalars[k]=v;")

        src_tbl = inp.get("source", "")
        filt = inp.get("filter", "")
        load = f'    auto cur = gen_container::query_rows_{pname}("{src_tbl}"{f\', "{filt}"\' if filt else ""});\n'
        out_tbl = out.get("table", "")
        out_mode = out.get("mode", "append")
        write = f'    gen_container::write_rows("{out_tbl}", res.rows, "{out_mode}");\n' if out_tbl else ""
        par_inc = "#include <thread>\n#include <mutex>" if parallel else ""

        source = par_inc + "\n" + "\n".join(stage_funcs) + f"""
Result_{pname} run_pipeline_{pname}(const std::unordered_map<std::string, {ct}>& params) {{
    Result_{pname} res; res.success = true;
{load}{''.join(stage_calls)}
{write}
    return res;
}}"""
        return source, compiler.required_libs, compiler.doxygen()

    def _plugin_source(self, pipeline_srcs, doxygen):
        doxy = "\n".join(doxygen.values()) if doxygen else ""
        plist = json.dumps(list(self.p.pipelines.keys()))
        pmap = ", ".join(f'{{"{n}","{p.get("precision","float64")}"}}' for n, p in self.p.pipelines.items())
        dispatch = "\n".join(
            f'    if (strcmp(pipeline,"{n}")==0) {{ /* dispatch run_pipeline_{n} */ return 0; }}'
            for n in self.p.pipelines)
        return f"""#include "{self.name}_plugin.hpp"
#include "{self.name}_abi.h"
#include <cstring>
#include <stdexcept>
#include <cmath>
#include <algorithm>

{doxy}

namespace gen_algo {{
{''.join(pipeline_srcs)}
}} // namespace gen_algo

struct AlgoInstance {{
    std::mutex mtx;
    std::unordered_map<std::string, std::string> last_status;
    std::unordered_map<std::string, std::string> last_result;
    std::atomic<bool> cancel_flag{{false}};
}};

static const char* PIPELINES_JSON = R"({plist})";
static const std::unordered_map<std::string,std::string> PRECISION_MAP = {{{pmap}}};

extern "C" {{

algo_handle_t algo_create(const char* config_json) {{
    (void)config_json;
    return new (std::nothrow) AlgoInstance();
}}
void algo_destroy(algo_handle_t h) {{ delete static_cast<AlgoInstance*>(h); }}

int algo_run(algo_handle_t h, const char* pipeline, const char* params_json) {{
    if (!h || !pipeline) return -1;
    auto* inst = static_cast<AlgoInstance*>(h);
    std::lock_guard<std::mutex> lock(inst->mtx);
    inst->cancel_flag = false;
    inst->last_status[pipeline] = R"({{"status":"running"}})";
{dispatch}
    inst->last_status[pipeline] = R"({{"status":"unknown_pipeline"}})";
    return -1;
}}

int algo_status(algo_handle_t h, char* out, size_t max) {{
    if (!h || !out) return -1;
    auto* inst = static_cast<AlgoInstance*>(h);
    std::lock_guard<std::mutex> lock(inst->mtx);
    std::string combined = "{{";
    bool first = true;
    for (auto& [k,v] : inst->last_status) {{
        if (!first) combined += ",";
        combined += "\\"" + k + "\\":" + v; first = false;
    }}
    combined += "}}";
    strncpy(out, combined.c_str(), max-1); out[max-1]='\\0';
    return 0;
}}

int algo_result(algo_handle_t h, const char* pipeline, char* out, size_t max) {{
    if (!h || !pipeline || !out) return -1;
    auto* inst = static_cast<AlgoInstance*>(h);
    std::lock_guard<std::mutex> lock(inst->mtx);
    auto it = inst->last_result.find(pipeline);
    const char* val = (it != inst->last_result.end()) ? it->second.c_str() : "{{}}";
    strncpy(out, val, max-1); out[max-1]='\\0';
    return 0;
}}

int algo_cancel(algo_handle_t h, const char* pipeline) {{
    if (!h) return -1; (void)pipeline;
    static_cast<AlgoInstance*>(h)->cancel_flag = true;
    return 0;
}}

int algo_list_pipelines(algo_handle_t h, char* out, size_t max) {{
    (void)h; if (!out) return -1;
    strncpy(out, PIPELINES_JSON, max-1); out[max-1]='\\0';
    return 0;
}}

int algo_search_functions(algo_handle_t h, const char* query, char* out, size_t max) {{
    (void)h; if (!query || !out) return -1;
    strncpy(out, "[]", max-1); out[max-1]='\\0';
    return 0;
}}

int algo_result_bigint(algo_handle_t h, const char* pipeline, const char* field,
                       char* out_hex, size_t max_len) {{
    (void)h; (void)pipeline; (void)field;
    if (!out_hex) return -1;
    strncpy(out_hex, "0", max_len-1); out_hex[max_len-1]='\\0';
    return 0;
}}

int algo_set_param_bigint(algo_handle_t h, const char* pipeline,
                          const char* param, const char* hex_value) {{
    (void)h; (void)pipeline; (void)param; (void)hex_value;
    return 0;
}}

const char* algo_version(void) {{ return "{VERSION}"; }}

const char* algo_precision(algo_handle_t h, const char* pipeline) {{
    (void)h; if (!pipeline) return nullptr;
    auto it = PRECISION_MAP.find(pipeline);
    return it != PRECISION_MAP.end() ? it->second.c_str() : nullptr;
}}

}} // extern "C"
"""

    def _lib_header(self, libs):
        includes = ["#pragma once", "#include <string>", "#include <vector>",
                     "#include <unordered_map>", "#include <memory>"]
        precs = {p.get("precision", "float64") for p in self.p.pipelines.values()}
        for pr in precs:
            includes.extend(PRECISION_INCLUDES.get(pr, []))
        for lib in sorted(libs):
            if lib in LIB_INCLUDES:
                includes.append(LIB_INCLUDES[lib])
        guard = f"{self.name.upper()}_LIB_HPP"
        return "\n".join(includes) + f"""

#ifndef {guard}
#define {guard}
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
#endif
"""

    def _lib_source(self):
        return f"""#include "{self.name}_lib.hpp"
namespace gencalc {{
std::unique_ptr<PipelineBase> create_pipeline(const std::string& name, const std::string& precision) {{
    (void)name; (void)precision;
    return nullptr;
}}
}} // namespace gencalc

extern "C" {{
void* gencalc_create(const char* name, const char* precision) {{
    auto p = gencalc::create_pipeline(name?name:"", precision?precision:"float64");
    return p.release();
}}
int gencalc_execute(void* handle, const char* input, const char* output,
                    const char* filter, const char* mode) {{
    if (!handle) return -1;
    auto* p = static_cast<gencalc::PipelineBase*>(handle);
    return p->execute(input?input:"", output?output:"", filter?filter:"", mode?mode:"append") ? 0 : -1;
}}
void gencalc_destroy(void* handle) {{ delete static_cast<gencalc::PipelineBase*>(handle); }}
const char* gencalc_version(void) {{ return "{VERSION}"; }}
}} // extern "C"
"""

    def _cmake(self, libs):
        bc = self.p.build_config
        compiler = bc.get("compiler") or detect_compiler() or "g++"
        optimize = bc.get("optimize", "O3")
        debug = bc.get("debug", False)
        extra = bc.get("flags", [])
        static_link = bc.get("static_link", False)
        boost_path = bc.get("boost_path", "")
        gencalc_path = bc.get("gencalc_path", "")
        cppux_path = bc.get("cppux_path", "")
        gc_path = bc.get("gencontainer_path", "")

        flags = get_platform_flags(compiler, optimize, debug, extra)
        flags_str = " ".join(flags)

        boost_hint = f'set(BOOST_ROOT "{boost_path}")\n' if boost_path else ""
        gencalc_hint = f'set(GENCALC_ROOT "{gencalc_path}")\n' if gencalc_path else ""
        cppux_hint = f'set(CPPUX_ROOT "{cppux_path}")\n' if cppux_path else ""
        gc_hint = f'set(GENCONTAINER_ROOT "{gc_path}")\n' if gc_path else ""

        lib_targets = " ".join(f"gencalc_{l}" for l in sorted(libs))
        link_type = "STATIC" if static_link else "SHARED"

        return f"""# Generated by gen_algo {VERSION}
cmake_minimum_required(VERSION 3.20)
project({self.name}_algo CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Compiler flags
set(CMAKE_CXX_FLAGS "${{CMAKE_CXX_FLAGS}} {flags_str}")

# Dependency hints
{boost_hint}{gencalc_hint}{cppux_hint}{gc_hint}

# Find Boost
find_package(Boost REQUIRED COMPONENTS multiprecision)

# Find Threads
find_package(Threads REQUIRED)

# ── Math library (multi-precision, ABI-exported) ──
add_library(gencalc_{self.name} {link_type}
    {self.name}_lib.cpp
)
target_include_directories(gencalc_{self.name} PUBLIC
    ${{CMAKE_CURRENT_SOURCE_DIR}}
    ${{Boost_INCLUDE_DIRS}}
)
if(GENCALC_ROOT)
    target_include_directories(gencalc_{self.name} PUBLIC ${{GENCALC_ROOT}}/include)
    target_link_directories(gencalc_{self.name} PUBLIC ${{GENCALC_ROOT}}/lib)
endif()
target_link_libraries(gencalc_{self.name} PUBLIC
    Boost::multiprecision
    Threads::Threads
    {lib_targets}
)
set_target_properties(gencalc_{self.name} PROPERTIES
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)

# ── cppux ABI plugin (headless, no UI) ──
add_library({self.name}_plugin {link_type}
    {self.name}_plugin.cpp
)
target_include_directories({self.name}_plugin PRIVATE
    ${{CMAKE_CURRENT_SOURCE_DIR}}
)
if(CPPUX_ROOT)
    target_include_directories({self.name}_plugin PRIVATE ${{CPPUX_ROOT}}/include)
    target_link_directories({self.name}_plugin PRIVATE ${{CPPUX_ROOT}}/lib)
endif()
if(GENCONTAINER_ROOT)
    target_include_directories({self.name}_plugin PRIVATE ${{GENCONTAINER_ROOT}}/include)
    target_link_directories({self.name}_plugin PRIVATE ${{GENCONTAINER_ROOT}}/lib)
endif()
target_link_libraries({self.name}_plugin PRIVATE
    gencalc_{self.name}
    Threads::Threads
)
if(NOT WIN32)
    target_link_libraries({self.name}_plugin PRIVATE dl)
endif()
set_target_properties({self.name}_plugin PROPERTIES
    PREFIX ""
    OUTPUT_NAME "{self.name}_plugin"
)

# ── Install ──
install(TARGETS gencalc_{self.name} {self.name}_plugin
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)
install(FILES
    {self.name}_abi.h
    {self.name}_plugin.hpp
    {self.name}_lib.hpp
    function_catalog.json
    algo_manifest.json
    DESTINATION include/{self.name}
)
"""

    def _manifest(self, libs, doxygen):
        bc = self.p.build_config
        compiler = bc.get("compiler") or detect_compiler() or "unknown"
        return json.dumps({
            "generator": f"gen_algo {VERSION}",
            "schema": SCHEMA,
            "name": self.name,
            "artifact_type": "cppux_abi_plugin",
            "has_ui": False,
            "compiler": compiler,
            "build_flags": get_platform_flags(compiler, bc.get("optimize", "O3"), bc.get("debug", False), bc.get("flags")),
            "pipelines": {n: {
                "precision": p.get("precision", "float64"),
                "stages": len(p.get("stages", [])),
                "parallel": p.get("parallel", False),
                "functions_used": sorted(doxy.keys()),
                "libraries": sorted(libs),
            } for n, p in self.p.pipelines.items()},
            "data_sources": list(self.p.data_sources.keys()),
            "forms": list(self.p.forms.keys()),
            "abi_functions": [
                "algo_create", "algo_destroy", "algo_run", "algo_status",
                "algo_result", "algo_cancel", "algo_list_pipelines",
                "algo_search_functions", "algo_result_bigint", "algo_set_param_bigint",
                "algo_version", "algo_precision",
            ],
            "library_abi": ["gencalc_create", "gencalc_execute", "gencalc_destroy", "gencalc_version"],
            "spec_hash": hashlib.sha256(
                yaml.safe_dump(self.p.spec, sort_keys=True).encode()).hexdigest(),
        }, indent=2)

# ---------------------------------------------------------------------------
# Data component emission + compilation
# ---------------------------------------------------------------------------

def emit_data_component(spec, out_dir, gdc_path, diag):
    data = spec.get("data", [])
    if not data:
        return
    dc_spec = {
        "apiVersion": "gencontainer/v1", "kind": "data_component",
        "metadata": {"name": spec.get("metadata", {}).get("name", "algo") + "_data"},
        "sources": data if isinstance(data, list) else data.get("sources", []),
    }
    out_dir.mkdir(parents=True, exist_ok=True)
    dc_path = out_dir / "data_component.yaml"
    dc_path.write_text(yaml.safe_dump(dc_spec, sort_keys=False), encoding="utf-8")
    diag.info("C200", f"data component spec -> {dc_path}")
    if gdc_path:
        rc = subprocess.run([gdc_path, "build", str(dc_path), "-o", str(out_dir / "build")],
                            capture_output=True, text=True)
        if rc.returncode != 0:
            diag.warn("C201", f"gen_data_component failed: {rc.stderr.strip()[:300]}")
        else:
            diag.info("C202", "data component built successfully")
    else:
        diag.warn("C203", "gen_data_component not found; data layer not compiled")


def run_build(out_dir, diag, jobs=None):
    """Run cmake configure + build."""
    cmake = detect_cmake()
    if not cmake:
        diag.error("C300", "cmake not found; cannot compile")
        return False
    build_dir = out_dir / "build"
    build_dir.mkdir(parents=True, exist_ok=True)
    nproc = jobs or os.cpu_count() or 2

    diag.info("C301", f"cmake configure: {out_dir}")
    rc = subprocess.run([cmake, "-S", str(out_dir), "-B", str(build_dir)],
                        capture_output=True, text=True)
    if rc.returncode != 0:
        diag.error("C302", f"cmake configure failed:\n{rc.stderr.strip()[:500]}")
        return False

    diag.info("C303", f"cmake build ({nproc} jobs)")
    rc = subprocess.run([cmake, "--build", str(build_dir), "-j", str(nproc)],
                        capture_output=True, text=True)
    if rc.returncode != 0:
        diag.error("C304", f"cmake build failed:\n{rc.stderr.strip()[:500]}")
        return False

    diag.info("C305", "compilation successful")
    return True

# ---------------------------------------------------------------------------
# CLI commands
# ---------------------------------------------------------------------------

def cmd_build(args):
    diag = Diag(strict=args.strict)
    spec_path = Path(args.spec)
    if not spec_path.exists():
        print(f"error: {spec_path} not found", file=sys.stderr)
        return 1
    spec = yaml.safe_load(spec_path.read_text(encoding="utf-8")) or {}
    parser = AlgoSpecParser(spec, diag)
    diag.raise_if_errors()

    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)

    # 1. Build data component
    emit_data_component(spec, out, args.gdc, diag)

    # 2. Generate C++ code
    gen = PluginGenerator(parser, diag)
    files = gen.generate_all()
    for fname, content in files.items():
        dest = out / fname
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_text(content, encoding="utf-8")

    diag.report(args.report)
    if diag.has_errors:
        return 1

    print(f"generated '{parser.spec['metadata']['name']}' -> {out} ({len(files)} files)")

    # 3. Compile if requested
    if args.compile:
        ok = run_build(out, diag, args.jobs)
        diag.report(args.report)
        if not ok:
            return 4
        print(f"compiled successfully -> {out}/build/")

    return 0


def cmd_validate(args):
    diag = Diag(strict=args.strict)
    spec = yaml.safe_load(Path(args.spec).read_text(encoding="utf-8")) or {}
    AlgoSpecParser(spec, diag)
    diag.report(args.report)
    return 1 if diag.has_errors else 0


def cmd_search(args):
    query = " ".join(args.query).lower()
    words = query.split()
    results = []
    for name, info in FUNCTION_REGISTRY.items():
        text = f"{name} {info.get('description','')} {info.get('domain','')} " \
               f"{info.get('symbolic','')} {info.get('signature','')}".lower()
        score = sum(1 for w in words if w in text)
        if score > 0:
            results.append({"name": name, "relevance": round(score / max(len(words), 1), 3), **info})
    results.sort(key=lambda x: -x["relevance"])
    results = results[:args.top_k]
    if args.format == "json":
        print(json.dumps(results, indent=2))
    else:
        for r in results:
            print(f"  [{r['relevance']:.2f}] {r['name']}  {r.get('symbolic',''):16s}  [{r.get('domain','')}]")
            print(f"         {r.get('signature','')}")
            print(f"         {r.get('description','')}")
            if r.get("example"):
                print(f"         ex: {r['example']}")
            print()
    return 0


def cmd_functions(args):
    cat = FUNCTION_REGISTRY
    if args.domain:
        cat = {k: v for k, v in cat.items() if v.get("domain") == args.domain}
    if args.format == "json":
        print(json.dumps(cat, indent=2))
    else:
        for n, i in sorted(cat.items()):
            sym = i.get("symbolic", "")
            desc = i.get("description", "")[:70]
            dom = i.get("domain", "")
            print(f"  {n:24s} {sym:16s} [{dom:16s}] {desc}")
    return 0


def cmd_schema(args):
    schema = {
        "apiVersion": SCHEMA, "kind": "algorithm",
        "metadata": {"name": "example", "version": "1.0.0"},
        "data": [{"name": "input_data", "backend": "mapdb", "path": "$STATE/example/",
                   "columns": [{"name": "id", "type": "uuid", "primary_key": True},
                               {"name": "value", "type": "decimal", "precision": 50}]}],
        "forms": [{"name": "params", "table": "run_params",
                    "fields": {"iterations": {"type": "int", "required": True, "default": 1000}}}],
        "pipelines": [{
            "name": "example", "precision": "arbitrary", "parallel": True,
            "input": {"source": "input_data"},
            "stages": [
                {"name": "compute", "type": "script",
                 "script": "# Symbolic: ⟨ψ|H|ψ⟩  or  alphanumeric: inner_product(psi, H, psi)\nresult = inner_product(psi, H, psi)"},
            ],
            "output": {"table": "results", "mode": "append"},
        }],
        "build": {"compiler": "g++", "optimize": "O3", "flags": []},
    }
    if args.format == "json":
        print(json.dumps(schema, indent=2))
    else:
        print(yaml.safe_dump(schema, sort_keys=False))
    return 0


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def main(argv=None):
    p = argparse.ArgumentParser(
        prog="gen_algo.py",
        description=f"Algorithm compiler → cppux ABI plugin ({SCHEMA}). "
                    f"Parses YAML, generates C++, builds with cmake.")
    p.add_argument("--version", action="version", version=f"gen_algo {VERSION} ({SCHEMA})")
    sub = p.add_subparsers(dest="command", required=True)

    # build
    b = sub.add_parser("build", help="Validate, generate C++, optionally compile")
    b.add_argument("--spec", required=True, help="Input algo.yaml")
    b.add_argument("--out", default="gen/algo", help="Output directory")
    b.add_argument("--compile", action="store_true", help="Run cmake configure+build")
    b.add_argument("--gdc", help="Path to gen_data_component.py")
    b.add_argument("--jobs", type=int, default=os.cpu_count() or 2, help="Parallel build jobs")
    b.add_argument("--strict", action="store_true")
    b.add_argument("--report", choices=["text", "json"], default="text")
    b.set_defaults(fn=cmd_build)

    # validate
    v = sub.add_parser("validate", help="Validate only")
    v.add_argument("--spec", required=True)
    v.add_argument("--strict", action="store_true")
    v.add_argument("--report", choices=["text", "json"], default="text")
    v.set_defaults(fn=cmd_validate)

    # search
    s = sub.add_parser("search", help="Search function catalog")
    s.add_argument("query", nargs="+")
    s.add_argument("--top-k", type=int, default=5)
    s.add_argument("--format", choices=["text", "json"], default="text")
    s.set_defaults(fn=cmd_search)

    # functions
    f = sub.add_parser("functions", help="List registered functions")
    f.add_argument("--domain", help="Filter by domain")
    f.add_argument("--format", choices=["text", "json"], default="text")
    f.set_defaults(fn=cmd_functions)

    # schema
    sc = sub.add_parser("schema", help="Print annotated schema example")
    sc.add_argument("--format", choices=["yaml", "json"], default="yaml")
    sc.set_defaults(fn=cmd_schema)

    args = p.parse_args(argv)
    try:
        return args.fn(args)
    except AlgoError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 130


if __name__ == "__main__":
    sys.exit(main())
