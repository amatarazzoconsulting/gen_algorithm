## Complete `libgencalc` Header Catalog

### Core Infrastructure

| Header | Purpose |
|---|---|
| `<gencalc/types.hpp>` | Numeric type traits, precision selection, SIMD detection, common typedefs |
| `<gencalc/constants.hpp>` | Mathematical and physical constants to arbitrary precision |
| `<gencalc/error.hpp>` | Error handling, NaN/Inf detection, domain error reporting |
| `<gencalc/memory.hpp>` | RT-safe allocators, aligned memory, pool allocators for audio |
| `<gencalc/parallel.hpp>` | Thread pool, parallel_for, parallel_reduce, chunked iteration |
| `<gencalc/dispatch.hpp>` | Runtime dispatch table for ABI function routing |
| `<gencalc/serialize.hpp>` | Hex serialization for bigint ABI transport, JSON helpers |

### Math (`<gencalc/math.hpp>`)

```cpp
#pragma once
// gencalc/math.hpp — Elementary math functions
// All functions templated on T for float64/float128/decimal/arbitrary/bigint

#include <gencalc/types.hpp>
#include <gencalc/constants.hpp>

namespace gencalc::math {

// ── Basic arithmetic (type-promoting) ────────────────────────
template<typename T> T add(const T& a, const T& b);
template<typename T> T sub(const T& a, const T& b);
template<typename T> T mul(const T& a, const T& b);
template<typename T> T div(const T& a, const T& b);
template<typename T> T fma(const T& a, const T& b, const T& c);  // a*b+c fused

// ── Powers and roots ─────────────────────────────────────────
template<typename T> T sqrt(const T& x);
template<typename T> T cbrt(const T& x);
template<typename T> T pow(const T& base, const T& exp);
template<typename T> T pow_int(const T& base, int64_t exp);      // Integer exponent fast path
template<typename T> T hypot(const T& x, const T& y);            // sqrt(x²+y²) overflow-safe

// ── Exponential and logarithmic ──────────────────────────────
template<typename T> T exp(const T& x);
template<typename T> T exp2(const T& x);                         // 2^x
template<typename T> T expm1(const T& x);                        // exp(x)-1 accurate near 0
template<typename T> T log(const T& x);                          // Natural log
template<typename T> T log2(const T& x);
template<typename T> T log10(const T& x);
template<typename T> T log1p(const T& x);                        // log(1+x) accurate near 0

// ── Trigonometric ────────────────────────────────────────────
template<typename T> T sin(const T& x);
template<typename T> T cos(const T& x);
template<typename T> T tan(const T& x);
template<typename T> T asin(const T& x);
template<typename T> T acos(const T& x);
template<typename T> T atan(const T& x);
template<typename T> T atan2(const T& y, const T& x);
template<typename T> void sincos(const T& x, T& s, T& c);       // Simultaneous sin+cos

// ── Hyperbolic ───────────────────────────────────────────────
template<typename T> T sinh(const T& x);
template<typename T> T cosh(const T& x);
template<typename T> T tanh(const T& x);
template<typename T> T asinh(const T& x);
template<typename T> T acosh(const T& x);
template<typename T> T atanh(const T& x);

// ── Rounding and classification ──────────────────────────────
template<typename T> T floor(const T& x);
template<typename T> T ceil(const T& x);
template<typename T> T round(const T& x);
template<typename T> T trunc(const T& x);
template<typename T> T frac(const T& x);                         // Fractional part
template<typename T> T fmod(const T& x, const T& y);
template<typename T> T clamp(const T& x, const T& lo, const T& hi);
template<typename T> T lerp(const T& a, const T& b, const T& t); // Linear interpolation
template<typename T> bool is_nan(const T& x);
template<typename T> bool is_inf(const T& x);
template<typename T> bool is_finite(const T& x);

// ── Special functions ────────────────────────────────────────
template<typename T> T gamma(const T& x);                        // Gamma function Γ(x)
template<typename T> T lgamma(const T& x);                       // Log-gamma
template<typename T> T beta(const T& a, const T& b);             // Beta function B(a,b)
template<typename T> T erf(const T& x);                          // Error function
template<typename T> T erfc(const T& x);                         // Complementary error
template<typename T> T bessel_j(int n, const T& x);              // Bessel Jₙ(x)
template<typename T> T bessel_y(int n, const T& x);              // Bessel Yₙ(x)
template<typename T> T legendre_p(int l, int m, const T& x);     // Associated Legendre Pₗᵐ(x)

} // namespace gencalc::math
```

**Continue?** Next section: Numerics (integration, differentiation, ODE solvers, root finding).

---

### Numerics (`<gencalc/numerics.hpp>`)

```cpp
#pragma once
// gencalc/numerics.hpp — Numerical analysis: integration, differentiation,
// root finding, ODE solvers, interpolation

#include <gencalc/types.hpp>
#include <gencalc/math.hpp>
#include <functional>
#include <vector>

namespace gencalc::numerics {

// ── Numerical integration (quadrature) ───────────────────────
template<typename T>
T integrate(std::function<T(T)> f, T a, T b,
            int max_evals = 10000, T tol = T(1e-12));
// Adaptive Gauss-Kronrod G7/K15

template<typename T>
T integrate_simpson(std::function<T(T)> f, T a, T b, int n = 1000);
// Composite Simpson's rule (fixed order)

template<typename T>
T integrate_romberg(std::function<T(T)> f, T a, T b,
                    int max_order = 20, T tol = T(1e-14));
// Romberg extrapolation

template<typename T>
T integrate_gauss_legendre(std::function<T(T)> f, T a, T b, int order = 64);
// Fixed-order Gauss-Legendre quadrature

// Multi-dimensional integration
template<typename T>
T integrate_nd(std::function<T(const std::vector<T>&)> f,
               const std::vector<T>& lower, const std::vector<T>& upper,
               int max_evals = 100000, T tol = T(1e-8));
// Adaptive cubature (Genz-Malik)

// ── Differentiation ──────────────────────────────────────────
template<typename T>
T differentiate(std::function<T(T)> f, T x, T h = T(1e-6));
// Central difference with Richardson extrapolation

template<typename T>
T partial_derivative(std::function<T(const std::vector<T>&)> f,
                     const std::vector<T>& point, size_t var_index,
                     T h = T(1e-6));

template<typename T>
std::vector<T> gradient(std::function<T(const std::vector<T>&)> f,
                        const std::vector<T>& point, T h = T(1e-6));

template<typename T>
std::vector<std::vector<T>> jacobian(
    std::function<std::vector<T>(const std::vector<T>&)> f,
    const std::vector<T>& point, T h = T(1e-6));

template<typename T>
T laplacian(std::function<T(const std::vector<T>&)> f,
            const std::vector<T>& point, T h = T(1e-5));

template<typename T>
T divergence(std::function<std::vector<T>(const std::vector<T>&)> f,
             const std::vector<T>& point, T h = T(1e-5));

template<typename T>
std::vector<T> curl(std::function<std::vector<T>(const std::vector<T>&)> f,
                    const std::vector<T>& point, T h = T(1e-5));

// ── Root finding ─────────────────────────────────────────────
template<typename T>
T find_root_bisection(std::function<T(T)> f, T a, T b,
                      T tol = T(1e-15), int max_iter = 200);

template<typename T>
T find_root_newton(std::function<T(T)> f, std::function<T(T)> df,
                   T x0, T tol = T(1e-15), int max_iter = 100);

template<typename T>
T find_root_brent(std::function<T(T)> f, T a, T b,
                  T tol = T(1e-15), int max_iter = 200);
// Brent-Dekker method (guaranteed convergence)

// ── ODE solvers ──────────────────────────────────────────────
template<typename T>
struct OdeResult {
    std::vector<T> t;
    std::vector<std::vector<T>> y;
    bool success;
    std::string message;
};

template<typename T>
OdeResult<T> ode_rk45(std::function<std::vector<T>(T, const std::vector<T>&)> f,
                      const std::vector<T>& y0, T t0, T t_end,
                      T dt_initial = T(0.01), T atol = T(1e-10), T rtol = T(1e-8));
// Dormand-Prince RK4(5) adaptive step

template<typename T>
OdeResult<T> ode_rk4(std::function<std::vector<T>(T, const std::vector<T>&)> f,
                     const std::vector<T>& y0, T t0, T t_end, T dt);
// Classic fixed-step RK4

template<typename T>
OdeResult<T> ode_implicit_euler(
    std::function<std::vector<T>(T, const std::vector<T>&)> f,
    std::function<std::vector<std::vector<T>>(T, const std::vector<T>&)> jac,
    const std::vector<T>& y0, T t0, T t_end, T dt);
// Implicit Euler for stiff systems

// ── Interpolation ────────────────────────────────────────────
template<typename T>
T lerp(T a, T b, T t);

template<typename T>
T cubic_interp(T t, T y0, T y1, T y2, T y3);
// Hermite cubic interpolation

template<typename T>
class CubicSpline {
public:
    CubicSpline(const std::vector<T>& x, const std::vector<T>& y);
    T operator()(T x) const;
    T derivative(T x) const;
    T integral(T a, T b) const;
};

template<typename T>
class LagrangeInterpolator {
public:
    LagrangeInterpolator(const std::vector<T>& x, const std::vector<T>& y);
    T operator()(T x) const;
};

} // namespace gencalc::numerics
```

**Continue?** Next: Linear Algebra.

---

### Linear Algebra (`<gencalc/linalg.hpp>`)

```cpp
#pragma once
// gencalc/linalg.hpp — Dense and sparse linear algebra
// Templated on numeric type T; supports float64 through arbitrary precision

#include <gencalc/types.hpp>
#include <gencalc/math.hpp>
#include <vector>
#include <cstddef>

namespace gencalc::linalg {

// ── Matrix/Vector types ──────────────────────────────────────
template<typename T>
using Vector = std::vector<T>;

template<typename T>
struct Matrix {
    size_t rows, cols;
    std::vector<T> data;       // Row-major storage

    T& operator()(size_t r, size_t c);
    const T& operator()(size_t r, size_t c) const;
    static Matrix identity(size_t n);
    static Matrix zeros(size_t rows, size_t cols);
};

// ── Basic operations ─────────────────────────────────────────
template<typename T> Vector<T> add(const Vector<T>& a, const Vector<T>& b);
template<typename T> Vector<T> sub(const Vector<T>& a, const Vector<T>& b);
template<typename T> Vector<T> scale(const Vector<T>& v, const T& s);
template<typename T> T dot(const Vector<T>& a, const Vector<T>& b);
template<typename T> T norm(const Vector<T>& v);
template<typename T> T norm_squared(const Vector<T>& v);
template<typename T> Vector<T> normalize(const Vector<T>& v);

template<typename T> Matrix<T> mat_add(const Matrix<T>& A, const Matrix<T>& B);
template<typename T> Matrix<T> mat_sub(const Matrix<T>& A, const Matrix<T>& B);
template<typename T> Matrix<T> mat_mul(const Matrix<T>& A, const Matrix<T>& B);
template<typename T> Vector<T> mat_vec_mul(const Matrix<T>& A, const Vector<T>& x);
template<typename T> Matrix<T> mat_scale(const Matrix<T>& A, const T& s);
template<typename T> Matrix<T> transpose(const Matrix<T>& A);
template<typename T> T trace(const Matrix<T>& A);

// ── Decompositions ───────────────────────────────────────────
template<typename T>
struct LUDecomp { Matrix<T> L, U; std::vector<size_t> pivot; int sign; };
template<typename T> LUDecomp<T> lu_decompose(const Matrix<T>& A);

template<typename T>
struct QRDecomp { Matrix<T> Q, R; };
template<typename T> QRDecomp<T> qr_decompose(const Matrix<T>& A);

template<typename T>
struct CholeskyDecomp { Matrix<T> L; bool positive_definite; };
template<typename T> CholeskyDecomp<T> cholesky(const Matrix<T>& A);

template<typename T>
struct SVDDecomp { Matrix<T> U; Vector<T> S; Matrix<T> Vt; };
template<typename T> SVDDecomp<T> svd(const Matrix<T>& A);

// ── Solvers ──────────────────────────────────────────────────
template<typename T>
Vector<T> solve(const Matrix<T>& A, const Vector<T>& b);
// LU-based dense solver

template<typename T>
Vector<T> solve_least_squares(const Matrix<T>& A, const Vector<T>& b);
// QR-based least squares

template<typename T>
Vector<T> solve_cg(const Matrix<T>& A, const Vector<T>& b,
                   T tol = T(1e-10), int max_iter = 10000);
// Conjugate gradient (symmetric positive definite)

template<typename T>
Vector<T> solve_gmres(const Matrix<T>& A, const Vector<T>& b,
                      int restart = 30, T tol = T(1e-10), int max_iter = 1000);
// GMRES for general non-symmetric systems

// ── Eigenvalue problems ──────────────────────────────────────
template<typename T>
Vector<T> eigenvalues(const Matrix<T>& A, int max_iter = 1000, T tol = T(1e-12));
// QR algorithm for dense symmetric matrices

template<typename T>
struct EigenResult { Vector<T> values; Matrix<T> vectors; };
template<typename T>
EigenResult<T> eigensystem(const Matrix<T>& A, int max_iter = 1000, T tol = T(1e-12));

template<typename T>
Vector<T> eigenvalues_sparse(size_t n,
    std::function<T(size_t, size_t)> element_at,
    int num_eigenvalues = 6, int max_iter = 5000, T tol = T(1e-10));
// Lanczos iteration for large sparse symmetric matrices

// ── Determinant and inverse ──────────────────────────────────
template<typename T> T determinant(const Matrix<T>& A);
template<typename T> Matrix<T> inverse(const Matrix<T>& A);
template<typename T> T condition_number(const Matrix<T>& A);

// ── Sparse matrix support ────────────────────────────────────
template<typename T>
struct SparseMatrix {
    size_t rows, cols;
    std::vector<size_t> row_ptr;     // CSR format
    std::vector<size_t> col_idx;
    std::vector<T> values;

    T operator()(size_t r, size_t c) const;
    size_t nnz() const;
};

template<typename T>
SparseMatrix<T> dense_to_sparse(const Matrix<T>& A, T threshold = T(1e-15));

template<typename T>
Vector<T> sparse_mat_vec_mul(const SparseMatrix<T>& A, const Vector<T>& x);

} // namespace gencalc::linalg
```

**Continue?** Next: Signal Processing, Geometry, Probability, Statistics, Quantum, Big Integer, Crypto, AI, DSP.

---

### Signal Processing (`<gencalc/signal.hpp>`)

```cpp
#pragma once
#include <gencalc/types.hpp>
#include <vector>
#include <complex>

namespace gencalc::signal {

template<typename T> using Complex = std::complex<T>;

// ── FFT ──────────────────────────────────────────────────────
template<typename T>
std::vector<Complex<T>> fft(const std::vector<T>& real_input);
// Radix-2 Cooley-Tukey, zero-padded to next power of 2

template<typename T>
std::vector<Complex<T>> fft(const std::vector<Complex<T>>& input);

template<typename T>
std::vector<T> ifft(const std::vector<Complex<T>>& spectrum);

template<typename T>
std::vector<T> rfft(const std::vector<T>& real_input);
// Real-input optimized FFT (half-complex output)

template<typename T>
std::vector<T> irfft(const std::vector<T>& half_spectrum, size_t output_length);

// ── Convolution ──────────────────────────────────────────────
template<typename T>
std::vector<T> convolve(const std::vector<T>& signal, const std::vector<T>& kernel);
// Direct convolution O(N*M)

template<typename T>
std::vector<T> convolve_fft(const std::vector<T>& signal, const std::vector<T>& kernel);
// FFT-based convolution O(N log N)

template<typename T>
std::vector<T> cross_correlate(const std::vector<T>& a, const std::vector<T>& b);

// ── Windowing ────────────────────────────────────────────────
template<typename T> std::vector<T> window_hann(size_t n);
template<typename T> std::vector<T> window_hamming(size_t n);
template<typename T> std::vector<T> window_blackman(size_t n);
template<typename T> std::vector<T> window_kaiser(size_t n, T beta);
template<typename T> std::vector<T> window_rectangular(size_t n);

// ── Filtering ────────────────────────────────────────────────
template<typename T>
std::vector<T> fir_filter(const std::vector<T>& signal, const std::vector<T>& coeffs);

template<typename T>
class IIRFilter {
public:
    IIRFilter(const std::vector<T>& b, const std::vector<T>& a);
    T process(T sample);
    std::vector<T> process_block(const std::vector<T>& block);
    void reset();
};

template<typename T>
IIRFilter<T> butterworth_lowpass(int order, T cutoff_hz, T sample_rate);
template<typename T>
IIRFilter<T> butterworth_highpass(int order, T cutoff_hz, T sample_rate);
template<typename T>
IIRFilter<T> butterworth_bandpass(int order, T low_hz, T high_hz, T sample_rate);

// ── Spectral analysis ────────────────────────────────────────
template<typename T>
std::vector<T> power_spectrum(const std::vector<T>& signal, const std::vector<T>& window);

template<typename T>
struct SpectralPeaks { std::vector<T> frequencies; std::vector<T> magnitudes; };
template<typename T>
SpectralPeaks<T> find_peaks(const std::vector<T>& spectrum, T sample_rate,
                            size_t max_peaks = 10, T min_magnitude = T(0));

} // namespace gencalc::signal
```

### Geometry (`<gencalc/geometry.hpp>`)

```cpp
#pragma once
#include <gencalc/types.hpp>
#include <gencalc/math.hpp>
#include <vector>

namespace gencalc::geometry {

template<typename T> struct Vec2 { T x, y; };
template<typename T> struct Vec3 { T x, y, z; };
template<typename T> struct Vec4 { T x, y, z, w; };
template<typename T> struct Mat3 { T m[3][3]; };
template<typename T> struct Mat4 { T m[4][4]; };

// ── Vector operations ────────────────────────────────────────
template<typename T> T dot(const Vec2<T>& a, const Vec2<T>& b);
template<typename T> T dot(const Vec3<T>& a, const Vec3<T>& b);
template<typename T> Vec3<T> cross(const Vec3<T>& a, const Vec3<T>& b);
template<typename T> T length(const Vec2<T>& v);
template<typename T> T length(const Vec3<T>& v);
template<typename T> T length_squared(const Vec3<T>& v);
template<typename T> Vec3<T> normalize(const Vec3<T>& v);
template<typename T> Vec3<T> lerp(const Vec3<T>& a, const Vec3<T>& b, T t);

// ── Distance ─────────────────────────────────────────────────
template<typename T> T distance_euclidean(const Vec3<T>& a, const Vec3<T>& b);
template<typename T> T distance_manhattan(const Vec3<T>& a, const Vec3<T>& b);
template<typename T> T distance_minkowski(const Vec3<T>& a, const Vec3<T>& b, T p);
template<typename T> T distance_mahalanobis(const Vec3<T>& a, const Vec3<T>& b,
                                             const Mat3<T>& cov_inv);

// ── Areas and volumes ────────────────────────────────────────
template<typename T> T triangle_area(const Vec3<T>& a, const Vec3<T>& b, const Vec3<T>& c);
template<typename T> T polygon_area(const std::vector<Vec2<T>>& vertices);  // Shoelace
template<typename T> T tetrahedron_volume(const Vec3<T>& a, const Vec3<T>& b,
                                           const Vec3<T>& c, const Vec3<T>& d);
template<typename T> T convex_hull_volume(const std::vector<Vec3<T>>& points);

// ── Transforms ───────────────────────────────────────────────
template<typename T> Mat4<T> translate(T x, T y, T z);
template<typename T> Mat4<T> rotate_x(T radians);
template<typename T> Mat4<T> rotate_y(T radians);
template<typename T> Mat4<T> rotate_z(T radians);
template<typename T> Mat4<T> scale(T sx, T sy, T sz);
template<typename T> Mat4<T> look_at(const Vec3<T>& eye, const Vec3<T>& target, const Vec3<T>& up);
template<typename T> Mat4<T> perspective(T fov_y, T aspect, T near_plane, T far_plane);
template<typename T> Mat4<T> mat4_mul(const Mat4<T>& a, const Mat4<T>& b);
template<typename T> Vec4<T> mat4_vec4_mul(const Mat4<T>& m, const Vec4<T>& v);
template<typename T> Mat4<T> mat4_inverse(const Mat4<T>& m);

// ── Intersection tests ───────────────────────────────────────
template<typename T> struct Ray { Vec3<T> origin, direction; };
template<typename T> struct Sphere { Vec3<T> center; T radius; };
template<typename T> struct AABB { Vec3<T> min_pt, max_pt; };
template<typename T> struct Plane { Vec3<T> normal; T d; };

template<typename T> bool ray_sphere_intersect(const Ray<T>& ray, const Sphere<T>& sphere, T& t_hit);
template<typename T> bool ray_aabb_intersect(const Ray<T>& ray, const AABB<T>& box, T& t_near, T& t_far);
template<typename T> bool ray_plane_intersect(const Ray<T>& ray, const Plane<T>& plane, T& t_hit);
template<typename T> bool sphere_sphere_intersect(const Sphere<T>& a, const Sphere<T>& b);
template<typename T> bool aabb_aabb_intersect(const AABB<T>& a, const AABB<T>& b);

// ── Coordinate transforms ────────────────────────────────────
template<typename T> Vec3<T> cartesian_to_spherical(const Vec3<T>& cart);
template<typename T> Vec3<T> spherical_to_cartesian(const Vec3<T>& sph);
template<typename T> Vec3<T> cartesian_to_cylindrical(const Vec3<T>& cart);
template<typename T> Vec3<T> cylindrical_to_cartesian(const Vec3<T>& cyl);

} // namespace gencalc::geometry
```

### Probability (`<gencalc/probability.hpp>`)

```cpp
#pragma once
#include <gencalc/types.hpp>
#include <gencalc/math.hpp>
#include <vector>
#include <random>

namespace gencalc::probability {

// ── Distribution PDF/CDF ─────────────────────────────────────
template<typename T> T normal_pdf(T x, T mu, T sigma);
template<typename T> T normal_cdf(T x, T mu, T sigma);
template<typename T> T normal_quantile(T p, T mu, T sigma);  // Inverse CDF

template<typename T> T uniform_pdf(T x, T a, T b);
template<typename T> T uniform_cdf(T x, T a, T b);

template<typename T> T exponential_pdf(T x, T lambda);
template<typename T> T exponential_cdf(T x, T lambda);

template<typename T> T poisson_pmf(int k, T lambda);
template<typename T> T poisson_cdf(int k, T lambda);

template<typename T> T binomial_pmf(int k, int n, T p);
template<typename T> T binomial_cdf(int k, int n, T p);

template<typename T> T chi_squared_pdf(T x, int df);
template<typename T> T chi_squared_cdf(T x, int df);

template<typename T> T student_t_pdf(T x, int df);
template<typename T> T student_t_cdf(T x, int df);

template<typename T> T f_pdf(T x, int df1, int df2);
template<typename T> T f_cdf(T x, int df1, int df2);

template<typename T> T beta_pdf(T x, T alpha, T beta_param);
template<typename T> T beta_cdf(T x, T alpha, T beta_param);

template<typename T> T gamma_pdf(T x, T shape, T rate);
template<typename T> T gamma_cdf(T x, T shape, T rate);

// ── Sampling ─────────────────────────────────────────────────
template<typename T> std::vector<T> sample_normal(T mu, T sigma, size_t n, uint64_t seed = 0);
template<typename T> std::vector<T> sample_uniform(T a, T b, size_t n, uint64_t seed = 0);
template<typename T> std::vector<T> sample_exponential(T lambda, size_t n, uint64_t seed = 0);
template<typename T> std::vector<int> sample_poisson(T lambda, size_t n, uint64_t seed = 0);
template<typename T> std::vector<int> sample_binomial(int n_trials, T p, size_t n, uint64_t seed = 0);

// MCMC
template<typename T>
struct MCMCResult { std::vector<std::vector<T>> samples; T acceptance_rate; };
template<typename T>
MCMCResult<T> metropolis_hastings(
    std::function<T(const std::vector<T>&)> log_target,
    const std::vector<T>& initial, size_t n_samples,
    T proposal_stddev, size_t burn_in = 1000, uint64_t seed = 0);

// ── Hypothesis testing ───────────────────────────────────────
template<typename T>
struct TestResult { T statistic; T p_value; bool reject_null; };

template<typename T>
TestResult<T> t_test_one_sample(const std::vector<T>& data, T mu0);
template<typename T>
TestResult<T> t_test_two_sample(const std::vector<T>& a, const std::vector<T>& b,
                                 bool equal_variance = true);
template<typename T>
TestResult<T> chi_squared_test(const std::vector<T>& observed, const std::vector<T>& expected);
template<typename T>
TestResult<T> ks_test(const std::vector<T>& data, std::function<T(T)> cdf);
template<typename T>
TestResult<T> mann_whitney_u(const std::vector<T>& a, const std::vector<T>& b);

} // namespace gencalc::probability
```

### Statistics (`<gencalc/stats.hpp>`)

```cpp
#pragma once
#include <gencalc/types.hpp>
#include <vector>

namespace gencalc::stats {

template<typename T> T mean(const std::vector<T>& data);
template<typename T> T weighted_mean(const std::vector<T>& data, const std::vector<T>& weights);
template<typename T> T median(std::vector<T> data);  // Copies, sorts
template<typename T> T variance(const std::vector<T>& data);
template<typename T> T stddev(const std::vector<T>& data);
template<typename T> T skewness(const std::vector<T>& data);
template<typename T> T kurtosis(const std::vector<T>& data);
template<typename T> T percentile(std::vector<T> data, T p);
template<typename T> T iqr(std::vector<T> data);
template<typename T> T correlation(const std::vector<T>& x, const std::vector<T>& y);
template<typename T> T covariance(const std::vector<T>& x, const std::vector<T>& y);

// Regression
template<typename T>
struct LinearRegression { T slope; T intercept; T r_squared; T std_error; };
template<typename T>
LinearRegression<T> linear_fit(const std::vector<T>& x, const std::vector<T>& y);

template<typename T>
struct PolyFit { std::vector<T> coefficients; T r_squared; };
template<typename T>
PolyFit<T> polynomial_fit(const std::vector<T>& x, const std::vector<T>& y, int degree);

// Running / online statistics
template<typename T>
class RunningStats {
public:
    void update(T value);
    T mean() const;
    T variance() const;
    T stddev() const;
    size_t count() const;
    void reset();
private:
    size_t n_ = 0;
    T mean_ = T(0);
    T m2_ = T(0);
};

} // namespace gencalc::stats
```

### Quantum Mechanics (`<gencalc/quantum.hpp>`)

```cpp
#pragma once
#include <gencalc/types.hpp>
#include <gencalc/linalg.hpp>
#include <gencalc/math.hpp>

namespace gencalc::quantum {

// ── State vectors and operators ──────────────────────────────
template<typename T>
using StateVector = linalg::Vector<Complex<T>>;
template<typename T>
using Operator = linalg::Matrix<Complex<T>>;

// ── Inner products and expectations ──────────────────────────
template<typename T>
Complex<T> inner_product(const StateVector<T>& bra, const StateVector<T>& ket);

template<typename T>
Complex<T> matrix_element(const StateVector<T>& bra, const Operator<T>& op,
                          const StateVector<T>& ket);
// ⟨bra|op|ket⟩

template<typename T>
T expectation_value(const StateVector<T>& state, const Operator<T>& observable);
// ⟨ψ|O|ψ⟩ — returns real part

template<typename T>
T variance(const StateVector<T>& state, const Operator<T>& observable);
// ⟨O²⟩ - ⟨O⟩²

// ── Commutators and algebra ──────────────────────────────────
template<typename T>
Operator<T> commutator(const Operator<T>& A, const Operator<T>& B);
// [A,B] = AB - BA

template<typename T>
Operator<T> anticommutator(const Operator<T>& A, const Operator<T>& B);
// {A,B} = AB + BA

template<typename T>
Operator<T> tensor_product(const Operator<T>& A, const Operator<T>& B);

// ── Time evolution ───────────────────────────────────────────
template<typename T>
StateVector<T> evolve_explicit(const StateVector<T>& psi0, const Operator<T>& H,
                                T dt, int steps);
// ψ(t+dt) = exp(-iHdt/ℏ) ψ(t) via Krylov or exact diagonalization

template<typename T>
Operator<T> time_evolution_operator(const Operator<T>& H, T dt);
// U = exp(-iHdt/ℏ) via Padé approximation or eigendecomposition

template<typename T>
StateVector<T> evolve_rk4(const StateVector<T>& psi0,
                           std::function<StateVector<T>(T, const StateVector<T>&)> H_psi,
                           T t0, T t_end, T dt);
// RK4 integration of Schrödinger equation

// ── Common operators ─────────────────────────────────────────
template<typename T> Operator<T> position_operator(size_t dim, T dx);
template<typename T> Operator<T> momentum_operator(size_t dim, T dx);
template<typename T> Operator<T> kinetic_energy_operator(size_t dim, T mass, T dx);
template<typename T> Operator<T> harmonic_potential(size_t dim, T omega, T dx);
template<typename T> Operator<T> spin_x();   // Pauli σx
template<typename T> Operator<T> spin_y();   // Pauli σy
template<typename T> Operator<T> spin_z();   // Pauli σz
template<typename T> Operator<T> identity_op(size_t dim);

// ── Measurement ──────────────────────────────────────────────
template<typename T>
struct MeasurementResult {
    int outcome;
    T probability;
    StateVector<T> collapsed_state;
};
template<typename T>
MeasurementResult<T> measure(const StateVector<T>& state, const Operator<T>& observable,
                              uint64_t seed = 0);

template<typename T>
std::vector<T> measurement_probabilities(const StateVector<T>& state,
                                          const Operator<T>& observable);

} // namespace gencalc::quantum
```

### Big Integer (`<gencalc/bigint.hpp>`)

```cpp
#pragma once
#include <boost/multiprecision/cpp_int.hpp>
#include <boost/multiprecision/integer.hpp>
#include <boost/multiprecision/modular_arithmetic.hpp>
#include <string>
#include <vector>

namespace gencalc::bigint {

using int128_t  = boost::multiprecision::int128_t;
using uint128_t = boost::multiprecision::uint128_t;
using int256_t  = boost::multiprecision::int256_t;
using uint256_t = boost::multiprecision::uint256_t;
using int512_t  = boost::multiprecision::int512_t;
using uint512_t = boost::multiprecision::uint512_t;
using int1024_t = boost::multiprecision::int1024_t;
using cpp_int   = boost::multiprecision::cpp_int;

// ── Construction ─────────────────────────────────────────────
cpp_int from_decimal(const std::string& s);
cpp_int from_hex(const std::string& hex);
cpp_int from_binary(const std::string& bin);
cpp_int from_bytes(const std::vector<uint8_t>& bytes);
std::string to_hex(const cpp_int& n);
std::string to_decimal(const cpp_int& n);
std::vector<uint8_t> to_bytes(const cpp_int& n);

// ── Modular arithmetic ───────────────────────────────────────
cpp_int mod(const cpp_int& a, const cpp_int& n);
cpp_int powm(const cpp_int& base, const cpp_int& exp, const cpp_int& mod);
// Montgomery multiplication internally
cpp_int inv_mod(const cpp_int& a, const cpp_int& n);
// Extended Euclidean; returns 0 if no inverse
cpp_int gcd(const cpp_int& a, const cpp_int& b);
cpp_int lcm(const cpp_int& a, const cpp_int& b);

// ── Primality ────────────────────────────────────────────────
bool is_prime(const cpp_int& n, unsigned rounds = 25);
// Miller-Rabin probabilistic test
cpp_int next_prime(const cpp_int& n);
cpp_int random_prime(int bit_length, uint64_t seed = 0);
cpp_int generate_safe_prime(int bit_length, uint64_t seed = 0);
// p where (p-1)/2 is also prime

// ── Bit manipulation ─────────────────────────────────────────
size_t bit_length(const cpp_int& n);
bool test_bit(const cpp_int& n, size_t pos);
cpp_int set_bit(const cpp_int& n, size_t pos);
cpp_int clear_bit(const cpp_int& n, size_t pos);
cpp_int shift_left(const cpp_int& n, size_t bits);
cpp_int shift_right(const cpp_int& n, size_t bits);

// ── Number theory ────────────────────────────────────────────
cpp_int euler_totient(const cpp_int& n);
std::vector<cpp_int> factorize(const cpp_int& n);
// Trial division + Pollard rho for large factors
cpp_int crt(const std::vector<cpp_int>& remainders,
            const std::vector<cpp_int>& moduli);
// Chinese Remainder Theorem
bool is_quadratic_residue(const cpp_int& a, const cpp_int& p);
cpp_int tonelli_shanks(const cpp_int& n, const cpp_int& p);
// Square root mod prime

// ── Serialization for ABI ────────────────────────────────────
std::string serialize_hex(const cpp_int& n);
cpp_int deserialize_hex(const std::string& hex);

} // namespace gencalc::bigint
```

### Cryptography (`<gencalc/crypto.hpp>`)

```cpp
#pragma once
#include <gencalc/bigint.hpp>
#include <vector>
#include <string>

namespace gencalc::crypto {

// ── Hash functions (return big integers) ─────────────────────
bigint::uint256_t sha256_bigint(const std::vector<uint8_t>& data);
bigint::uint256_t sha256_bigint(const std::string& data);
bigint::uint256_t sha256_bigint(const bigint::cpp_int& n);
bigint::uint512_t sha512_bigint(const std::vector<uint8_t>& data);

// ── HMAC ─────────────────────────────────────────────────────
bigint::uint256_t hmac_sha256(const std::vector<uint8_t>& key,
                               const std::vector<uint8_t>& message);
bigint::uint512_t hmac_sha512_bigint(const bigint::cpp_int& key,
                                      const bigint::cpp_int& message);

// ── Merkle trees ─────────────────────────────────────────────
bigint::uint256_t merkle_root(const std::vector<bigint::uint256_t>& leaves);
bigint::uint256_t merkle_root_bigint(const std::vector<bigint::cpp_int>& leaves);
std::vector<bigint::uint256_t> merkle_proof(const std::vector<bigint::uint256_t>& leaves,
                                              size_t leaf_index);
bool merkle_verify(const bigint::uint256_t& root,
                   const bigint::uint256_t& leaf,
                   const std::vector<bigint::uint256_t>& proof);

// ── ECDSA (P-256, P-384) ────────────────────────────────────
struct ECDSASignature {
    bigint::uint256_t r;
    bigint::uint256_t s;
};

ECDSASignature ecdsa_sign_bigint(const bigint::uint256_t& message_hash,
                                  const bigint::uint256_t& private_key);
bool ecdsa_verify_bigint(const bigint::uint256_t& message_hash,
                          const bigint::uint256_t& r,
                          const bigint::uint256_t& s,
                          const std::pair<bigint::uint256_t, bigint::uint256_t>& public_key);

// Key generation
std::pair<bigint::uint256_t, std::pair<bigint::uint256_t, bigint::uint256_t>>
ecdsa_keygen(uint64_t seed = 0);
// Returns {private_key, {pub_x, pub_y}}

// ── RSA ──────────────────────────────────────────────────────
struct RSAKeyPair {
    bigint::cpp_int n, e, d;
    bigint::cpp_int p, q;
};

RSAKeyPair rsa_keygen(int bit_length, uint64_t seed = 0);
bigint::cpp_int rsa_encrypt(const bigint::cpp_int& plaintext,
                             const bigint::cpp_int& e, const bigint::cpp_int& n);
bigint::cpp_int rsa_decrypt(const bigint::cpp_int& ciphertext,
                             const bigint::cpp_int& d, const bigint::cpp_int& n);

// ── Random number generation ─────────────────────────────────
std::vector<uint8_t> random_bytes(size_t count);
bigint::cpp_int random_bigint(int bit_length);

} // namespace gencalc::crypto
```

### AI Integration (`<gencalc/ai.hpp>`)

```cpp
#pragma once
#include <gencalc/types.hpp>
#include <vector>
#include <string>
#include <unordered_map>

namespace gencalc::ai {

// ── Inference ────────────────────────────────────────────────
template<typename T>
std::vector<T> infer(const std::string& channel, const std::vector<T>& input);

template<typename T>
struct BatchResult { std::vector<std::vector<T>> outputs; bool success; std::string error; };
template<typename T>
BatchResult<T> infer_batch(const std::string& channel,
                            const std::vector<std::vector<T>>& inputs);

// ── Optimization ─────────────────────────────────────────────
template<typename T>
struct OptResult {
    std::vector<T> optimal_params;
    T objective_value;
    int iterations;
    bool converged;
};

template<typename T>
OptResult<T> optimize(std::function<T(const std::vector<T>&)> objective,
                      const std::vector<std::pair<T,T>>& bounds,
                      const std::string& method = "lbfgs",
                      int max_iter = 1000, T tol = T(1e-8));
// Methods: gradient_descent, lbfgs, nelder_mead, bayesian, cma_es

// ── Embeddings ───────────────────────────────────────────────
template<typename T>
std::vector<T> embed(const std::string& model, const std::vector<T>& input);

template<typename T>
std::vector<size_t> search_similar(const std::vector<T>& query_embedding,
                                    const std::vector<std::vector<T>>& database,
                                    size_t top_k = 10);

// ── Model management ─────────────────────────────────────────
bool load_model(const std::string& channel, const std::string& path);
void unload_model(const std::string& channel);
std::vector<std::string> list_models();

} // namespace gencalc::ai
```

### DSP (`<gencalc/dsp.hpp>`)

```cpp
#pragma once
#include <gencalc/types.hpp>
#include <gencalc/math.hpp>
#include <gencalc/signal.hpp>
#include <vector>

namespace gencalc::dsp {

// ── Oscillators (block-processing, RT-safe) ──────────────────
template<typename T>
std::vector<T> polyblep_saw(T& phase, T freq, T sample_rate, size_t block_size);

template<typename T>
std::vector<T> polyblep_square(T& phase, T freq, T sample_rate, T pw, size_t block_size);

template<typename T>
std::vector<T> polyblep_triangle(T& phase, T freq, T sample_rate, size_t block_size);

template<typename T>
std::vector<T> sine_osc(T& phase, T freq, T sample_rate, size_t block_size);

template<typename T>
std::vector<T> wavetable_osc(T& phase, T freq, T sample_rate,
                              const std::vector<std::vector<T>>& wavetable,
                              T morph_index, size_t block_size);

template<typename T>
std::vector<T> white_noise(size_t block_size, uint64_t& state);
// xorshift128+, RT-safe, no allocation

// ── Filters (stateful, RT-safe) ─────────────────────────────
template<typename T>
struct SVFState { T ic1eq = T(0), ic2eq = T(0); };

template<typename T>
struct SVFResult { std::vector<T> lp, bp, hp; };

template<typename T>
SVFResult<T> svf_process(const std::vector<T>& input, T cutoff_hz, T resonance,
                          T sample_rate, SVFState<T>& state);
// Trapezoidal integrator, 2× oversampled, resonance-safe

template<typename T>
std::vector<T> allpass_process(const std::vector<T>& input, T delay_samples,
                                T coefficient, std::vector<T>& buffer, size_t& write_pos);

template<typename T>
std::vector<T> comb_filter(const std::vector<T>& input, size_t delay_samples,
                            T feedback, T damping, std::vector<T>& buffer, size_t& write_pos);

// ── Envelopes ────────────────────────────────────────────────
enum class EnvStage { Idle, Attack, Decay, Sustain, Release };

template<typename T>
struct ADSRState { EnvStage stage = EnvStage::Idle; T level = T(0); };

template<typename T>
struct ADSRResult { std::vector<T> output; EnvStage stage; T level; };

template<typename T>
ADSRResult<T> adsr_process(ADSRState<T>& state, bool gate,
                            T attack_s, T decay_s, T sustain_level, T release_s,
                            T sample_rate, size_t block_size);

// ── Dynamics ─────────────────────────────────────────────────
template<typename T>
struct LimiterState { T envelope = T(1); };

template<typename T>
void brickwall_limiter(std::vector<T>& left, std::vector<T>& right,
                        T ceiling_db, T release_ms, T sample_rate,
                        LimiterState<T>& state);

template<typename T>
struct CompressorState { T envelope = T(0); };

template<typename T>
std::vector<T> compressor(const std::vector<T>& input, T threshold_db, T ratio,
                           T attack_ms, T release_ms, T knee_db, T sample_rate,
                           CompressorState<T>& state);

// ── Delay lines (lock-free, RT-safe) ─────────────────────────
template<typename T>
class DelayLine {
public:
    DelayLine(size_t max_delay_samples);
    void write(T sample);
    void write_block(const std::vector<T>& block);
    T read(T delay_samples) const;           // Linear interpolated
    T read_cubic(T delay_samples) const;    // Cubic interpolated
    void clear();
private:
    std::vector<T> buffer_;
    size_t write_pos_ = 0;
    size_t size_;
};

// ── Utilities ────────────────────────────────────────────────
template<typename T> T midi_to_freq(int note);
template<typename T> int freq_to_midi(T freq);
template<typename T> T db_to_linear(T db);
template<typename T> T linear_to_db(T linear);
template<typename T> T cents_to_ratio(T cents);
template<typename T> std::vector<T> fade_in(size_t samples, T curve = T(1));
template<typename T> std::vector<T> fade_out(size_t samples, T curve = T(1));
template<typename T> std::vector<T> crossfade(const std::vector<T>& a,
                                               const std::vector<T>& b, T mix);

} // namespace gencalc::dsp
```

### Parallel Execution (`<gencalc/parallel.hpp>`)

```cpp
#pragma once
#include <gencalc/types.hpp>
#include <vector>
#include <functional>
#include <future>

namespace gencalc::parallel {

// ── Parallel primitives ──────────────────────────────────────
template<typename T>
void parallel_for(size_t begin, size_t end, size_t num_chunks,
                  std::function<void(size_t, size_t)> body);

template<typename T, typename Acc>
Acc parallel_reduce(const std::vector<T>& data, size_t num_chunks,
                    Acc init, std::function<Acc(Acc, T)> combine);

template<typename T, typename Out>
std::vector<Out> parallel_map(const std::vector<T>& input, size_t num_chunks,
                               std::function<Out(const T&)> transform);

// ── Named reductions ─────────────────────────────────────────
template<typename T> T parallel_sum(const std::vector<T>& data, size_t chunks = 0);
template<typename T> T parallel_product(const std::vector<T>& data, size_t chunks = 0);
template<typename T> T parallel_min(const std::vector<T>& data, size_t chunks = 0);
template<typename T> T parallel_max(const std::vector<T>& data, size_t chunks = 0);

// ── Thread pool ──────────────────────────────────────────────
class ThreadPool {
public:
    explicit ThreadPool(size_t num_threads = 0);  // 0 = hardware_concurrency
    ~ThreadPool();
    template<typename F, typename... Args>
    std::future<decltype(std::declval<F>()(std::declval<Args>()...))>
    submit(F&& f, Args&&... args);
    size_t thread_count() const;
};

} // namespace gencalc::parallel
```

### Dispatch (`<gencalc/dispatch.hpp>`)

```cpp
#pragma once
#include <string>
#include <unordered_map>
#include <functional>
#include <any>

namespace gencalc {

// Runtime dispatch for ABI function routing
// Maps (library, function_name) → callable
using DispatchFn = std::function<std::any(const std::vector<std::any>&)>;

void register_dispatch(const std::string& lib, const std::string& func, DispatchFn fn);
std::any dispatch(const std::string& lib, const std::string& func,
                  const std::vector<std::any>& args);
bool has_dispatch(const std::string& lib, const std::string& func);
std::vector<std::string> list_dispatch_functions(const std::string& lib);

} // namespace gencalc
```

---

## Summary

| Domain | Header | Functions | Key Types |
|---|---|---|---|
| Core | `types.hpp`, `constants.hpp`, `error.hpp`, `memory.hpp` | Type traits, constants, allocators | `numeric_t`, alignment |
| Parallel | `parallel.hpp`, `dispatch.hpp` | parallel_for/reduce/map, thread pool, ABI dispatch | `ThreadPool` |
| Math | `math.hpp` | 40+ elementary + special functions | Templated `T` |
| Numerics | `numerics.hpp` | Integration, differentiation, ODE, interpolation, root finding | `OdeResult`, `CubicSpline` |
| Linear Algebra | `linalg.hpp` | Solve, decompose, eigen, sparse | `Matrix<T>`, `SparseMatrix<T>` |
| Signal | `signal.hpp` | FFT, convolution, filtering, windows, spectral analysis | `Complex<T>`, `IIRFilter` |
| Geometry | `geometry.hpp` | Vectors, distances, areas, transforms, intersections | `Vec3<T>`, `Mat4<T>`, `Ray`, `AABB` |
| Probability | `probability.hpp` | 10 distributions, sampling, MCMC, hypothesis tests | `TestResult`, `MCMCResult` |
| Statistics | `stats.hpp` | Descriptive stats, regression, running stats | `LinearRegression`, `RunningStats` |
| Quantum | `quantum.hpp` | Inner products, evolution, operators, measurement | `StateVector<T>`, `Operator<T>` |
| Big Integer | `bigint.hpp` | Modular arith, primality, factoring, CRT, serialization | `cpp_int`, `int256_t`, `uint512_t` |
| Crypto | `crypto.hpp` | SHA-256/512, HMAC, Merkle, ECDSA, RSA | `ECDSASignature`, `RSAKeyPair` |
| AI | `ai.hpp` | Inference, optimization, embeddings, model mgmt | `OptResult`, `BatchResult` |
| DSP | `dsp.hpp` | Oscillators, filters, envelopes, dynamics, delay lines | `SVFState`, `ADSRState`, `DelayLine` |
| Serialize | `serialize.hpp` | Hex/JSON for ABI transport | — |

**Total: 17 headers, 200+ functions, 12 domains, fully templated on numeric type.**
