#pragma once
// =============================================================================
// gencalc/numerics.hpp — Integration, differentiation, ODE solvers,
//                        root finding, interpolation
// Part of libgencalc · gen_algo v1.4.0
// =============================================================================

#ifndef GENCALC_NUMERICS_HPP
#define GENCALC_NUMERICS_HPP

#include <gencalc/math.hpp>
#include <gencalc/linalg.hpp>
#include <functional>
#include <vector>
#include <cmath>

namespace gencalc::numerics {

// =============================================================================
// Numerical Integration
// =============================================================================

/** Adaptive Gauss-Kronrod G7/K15 quadrature */
template<typename T>
T integrate(std::function<T(T)> f, T a, T b,
            int max_evals = 10000, T tol = T(1e-12)) {
    // G7 nodes and weights
    static const double g7_nodes[] = {0.0, 0.405845151377397, 0.741531185599394, 0.949107912342759};
    static const double g7_weights[] = {0.417959183673469, 0.381830050505119, 0.279705391489277, 0.129484966168870};
    // K15 additional nodes
    static const double k15_nodes[] = {0.207784955007898, 0.586087235467691, 0.864864423359769, 0.991455371120813};
    static const double k15_weights[] = {0.203167426723066, 0.190350578064785, 0.169004726639268, 0.0325581623079647};

    auto gauss_kronrod = [&](T lo, T hi) -> std::pair<T, T> {
        T mid = (lo + hi) / T(2);
        T half = (hi - lo) / T(2);
        T g7_result(0), k15_result(0);

        for (int i = 0; i < 4; ++i) {
            T x1 = mid + T(g7_nodes[i]) * half;
            T x2 = mid - T(g7_nodes[i]) * half;
            T w = T(g7_weights[i]);
            g7_result += w * (f(x1) + (i > 0 ? f(x2) : T(0)));
        }
        g7_result *= half;

        k15_result = g7_result; // Start with G7 contribution
        for (int i = 0; i < 4; ++i) {
            T x1 = mid + T(k15_nodes[i]) * half;
            T x2 = mid - T(k15_nodes[i]) * half;
            T w = T(k15_weights[i]);
            k15_result += w * (f(x1) + f(x2)) * half;
        }
        // Add center point from K15
        k15_result += T(0.209482141084728) * f(mid) * half;

        return {k15_result, math::abs_val(k15_result - g7_result)};
    };

    // Adaptive subdivision
    struct Interval { T a, b, result, error; };
    std::vector<Interval> intervals;
    auto [r, e] = gauss_kronrod(a, b);
    intervals.push_back({a, b, r, e});

    T total = r, total_err = e;
    int evals = 15;

    while (total_err > tol && evals < max_evals && !intervals.empty()) {
        // Find interval with largest error
        size_t worst = 0;
        for (size_t i = 1; i < intervals.size(); ++i)
            if (intervals[i].error > intervals[worst].error) worst = i;

        Interval iv = intervals[worst];
        intervals.erase(intervals.begin() + worst);

        T mid = (iv.a + iv.b) / T(2);
        auto [r1, e1] = gauss_kronrod(iv.a, mid);
        auto [r2, e2] = gauss_kronrod(mid, iv.b);
        evals += 30;

        total -= iv.result;
        total += r1 + r2;
        total_err = T(0);

        intervals.push_back({iv.a, mid, r1, e1});
        intervals.push_back({mid, iv.b, r2, e2});
        for (const auto& i : intervals) total_err += i.error;
    }
    return total;
}

/** Composite Simpson's rule */
template<typename T>
T integrate_simpson(std::function<T(T)> f, T a, T b, int n = 1000) {
    if (n % 2 != 0) ++n;
    T h = (b - a) / T(n);
    T sum = f(a) + f(b);
    for (int i = 1; i < n; ++i) {
        T x = a + T(i) * h;
        sum += (i % 2 == 0 ? T(2) : T(4)) * f(x);
    }
    return sum * h / T(3);
}

/** Romberg extrapolation */
template<typename T>
T integrate_romberg(std::function<T(T)> f, T a, T b,
                    int max_order = 20, T tol = T(1e-14)) {
    std::vector<std::vector<T>> R(max_order, std::vector<T>(max_order, T(0)));
    T h = b - a;
    R[0][0] = h * (f(a) + f(b)) / T(2);

    for (int i = 1; i < max_order; ++i) {
        h /= T(2);
        T sum(0);
        int n = 1 << (i - 1);
        for (int k = 1; k <= n; ++k)
            sum += f(a + T(2 * k - 1) * h);
        R[i][0] = R[i-1][0] / T(2) + h * sum;

        for (int j = 1; j <= i; ++j) {
            T four_j = T(1) << (2 * j);
            R[i][j] = (four_j * R[i][j-1] - R[i-1][j-1]) / (four_j - T(1));
        }
        if (i > 1 && math::abs_val(R[i][i] - R[i-1][i-1]) < tol)
            return R[i][i];
    }
    return R[max_order-1][max_order-1];
}

// =============================================================================
// Differentiation
// =============================================================================

/** Central difference with Richardson extrapolation */
template<typename T>
T differentiate(std::function<T(T)> f, T x, T h = T(1e-6)) {
    // Richardson extrapolation: combine h and h/2 estimates
    T d1 = (f(x + h) - f(x - h)) / (T(2) * h);
    T h2 = h / T(2);
    T d2 = (f(x + h2) - f(x - h2)) / (T(2) * h2);
    return (T(4) * d2 - d1) / T(3);
}

template<typename T>
T partial_derivative(std::function<T(const std::vector<T>&)> f,
                     const std::vector<T>& point, size_t var_index,
                     T h = T(1e-6)) {
    std::vector<T> p_plus = point, p_minus = point;
    p_plus[var_index] += h;
    p_minus[var_index] -= h;
    return (f(p_plus) - f(p_minus)) / (T(2) * h);
}

template<typename T>
std::vector<T> gradient(std::function<T(const std::vector<T>&)> f,
                        const std::vector<T>& point, T h = T(1e-6)) {
    std::vector<T> grad(point.size());
    for (size_t i = 0; i < point.size(); ++i)
        grad[i] = partial_derivative(f, point, i, h);
    return grad;
}

template<typename T>
T laplacian(std::function<T(const std::vector<T>&)> f,
            const std::vector<T>& point, T h = T(1e-5)) {
    size_t n = point.size();
    T center = f(point);
    T sum(0);
    for (size_t i = 0; i < n; ++i) {
        std::vector<T> pp = point, pm = point;
        pp[i] += h; pm[i] -= h;
        sum += (f(pp) - T(2) * center + f(pm));
    }
    return sum / (h * h);
}

template<typename T>
T divergence(std::function<std::vector<T>(const std::vector<T>&)> F,
             const std::vector<T>& point, T h = T(1e-5)) {
    size_t n = point.size();
    T div(0);
    for (size_t i = 0; i < n; ++i) {
        std::vector<T> pp = point, pm = point;
        pp[i] += h; pm[i] -= h;
        auto fp = F(pp), fm = F(pm);
        div += (fp[i] - fm[i]) / (T(2) * h);
    }
    return div;
}

template<typename T>
std::vector<T> curl(std::function<std::vector<T>(const std::vector<T>&)> F,
                    const std::vector<T>& point, T h = T(1e-5)) {
    if (point.size() != 3) throw std::invalid_argument("curl requires 3D field");
    std::vector<T> pp_x = point, pm_x = point;
    std::vector<T> pp_y = point, pm_y = point;
    std::vector<T> pp_z = point, pm_z = point;
    pp_x[0] += h; pm_x[0] -= h;
    pp_y[1] += h; pm_y[1] -= h;
    pp_z[2] += h; pm_z[2] -= h;
    auto Fpx = F(pp_x), Fmx = F(pm_x);
    auto Fpy = F(pp_y), Fmy = F(pm_y);
    auto Fpz = F(pp_z), Fmz = F(pm_z);
    T two_h = T(2) * h;
    return {
        (Fpz[1] - Fmz[1] - Fpy[2] + Fmy[2]) / two_h,
        (Fpx[2] - Fmx[2] - Fpz[0] + Fmz[0]) / two_h,
        (Fpy[0] - Fmy[0] - Fpx[1] + Fmx[1]) / two_h
    };
}

// =============================================================================
// Root Finding
// =============================================================================

template<typename T>
T find_root_bisection(std::function<T(T)> f, T a, T b,
                      T tol = T(1e-15), int max_iter = 200) {
    T fa = f(a), fb = f(b);
    if (fa * fb > T(0)) throw std::runtime_error("bisection: no sign change");
    for (int i = 0; i < max_iter; ++i) {
        T mid = (a + b) / T(2);
        T fm = f(mid);
        if (math::abs_val(fm) < tol || (b - a) / T(2) < tol) return mid;
        if (fa * fm < T(0)) { b = mid; fb = fm; }
        else { a = mid; fa = fm; }
    }
    return (a + b) / T(2);
}

template<typename T>
T find_root_newton(std::function<T(T)> f, std::function<T(T)> df,
                   T x0, T tol = T(1e-15), int max_iter = 100) {
    T x = x0;
    for (int i = 0; i < max_iter; ++i) {
        T fx = f(x), dfx = df(x);
        if (dfx == T(0)) throw std::runtime_error("newton: zero derivative");
        T dx = fx / dfx;
        x -= dx;
        if (math::abs_val(dx) < tol) return x;
    }
    return x;
}

template<typename T>
T find_root_brent(std::function<T(T)> f, T a, T b,
                  T tol = T(1e-15), int max_iter = 200) {
    T fa = f(a), fb = f(b);
    if (fa * fb > T(0)) throw std::runtime_error("brent: no sign change");
    if (math::abs_val(fa) < math::abs_val(fb)) { std::swap(a, b); std::swap(fa, fb); }
    T c = a, fc = fa, d = b - a, e = d;
    for (int i = 0; i < max_iter; ++i) {
        if (math::abs_val(fb) < tol) return b;
        if (math::abs_val(b - a) < tol) return b;
        T s;
        if (fa != fc && fb != fc) {
            // Inverse quadratic interpolation
            s = a * fb * fc / ((fa - fb) * (fa - fc))
              + b * fa * fc / ((fb - fa) * (fb - fc))
              + c * fa * fb / ((fc - fa) * (fc - fb));
        } else {
            s = b - fb * (b - a) / (fb - fa);
        }
        bool cond1 = (s < (T(3)*a+b)/T(4) || s > b);
        bool cond2 = (math::abs_val(s-b) >= math::abs_val(b-c)/T(2));
        bool cond3 = (math::abs_val(b-c) < tol);
        bool cond4 = (math::abs_val(s-b) >= math::abs_val(c-d)/T(2));
        bool cond5 = (math::abs_val(c-d) < tol);
        if (cond1 || (cond2 && cond3) || (cond4 && cond5)) {
            s = (a + b) / T(2);
            e = d = b - a;
        } else {
            e = d;
            d = s - b;
        }
        T fs = f(s);
        c = b; fc = fb;
        if (fa * fs < T(0)) { b = s; fb = fs; }
        else { a = s; fa = fs; }
        if (math::abs_val(fa) < math::abs_val(fb)) { std::swap(a, b); std::swap(fa, fb); }
    }
    return b;
}

// =============================================================================
// ODE Solvers
// =============================================================================

template<typename T>
struct OdeResult {
    std::vector<T> t;
    std::vector<std::vector<T>> y;
    bool success;
    std::string message;
};

/** Classic fixed-step RK4 */
template<typename T>
OdeResult<T> ode_rk4(std::function<std::vector<T>(T, const std::vector<T>&)> f,
                     const std::vector<T>& y0, T t0, T t_end, T dt) {
    OdeResult<T> result;
    result.success = true;
    size_t n = y0.size();
    std::vector<T> y = y0;
    T t = t0;
    result.t.push_back(t);
    result.y.push_back(y);

    while (t < t_end) {
        T h = std::min(dt, t_end - t);
        std::vector<T> k1 = f(t, y);
        std::vector<T> y2(n);
        for (size_t i = 0; i < n; ++i) y2[i] = y[i] + h/T(2) * k1[i];
        std::vector<T> k2 = f(t + h/T(2), y2);
        std::vector<T> y3(n);
        for (size_t i = 0; i < n; ++i) y3[i] = y[i] + h/T(2) * k2[i];
        std::vector<T> k3 = f(t + h/T(2), y3);
        std::vector<T> y4(n);
        for (size_t i = 0; i < n; ++i) y4[i] = y[i] + h * k3[i];
        std::vector<T> k4 = f(t + h, y4);
        for (size_t i = 0; i < n; ++i)
            y[i] += h/T(6) * (k1[i] + T(2)*k2[i] + T(2)*k3[i] + k4[i]);
        t += h;
        result.t.push_back(t);
        result.y.push_back(y);
    }
    return result;
}

/** Dormand-Prince RK4(5) adaptive step */
template<typename T>
OdeResult<T> ode_rk45(std::function<std::vector<T>(T, const std::vector<T>&)> f,
                      const std::vector<T>& y0, T t0, T t_end,
                      T dt_initial = T(0.01), T atol = T(1e-10), T rtol = T(1e-8)) {
    // DP54 coefficients
    static const T a2=T(1)/T(5), a3=T(3)/T(10), a4=T(4)/T(5), a5=T(8)/T(9);
    static const T b21=T(1)/T(5);
    static const T b31=T(3)/T(40), b32=T(9)/T(40);
    static const T b41=T(44)/T(45), b42=T(-56)/T(15), b43=T(32)/T(9);
    static const T b51=T(19372)/T(6561), b52=T(-25360)/T(2187), b53=T(64448)/T(6561), b54=T(-212)/T(729);
    static const T b61=T(9017)/T(3168), b62=T(-355)/T(33), b63=T(46732)/T(5247), b64=T(49)/T(176), b65=T(-5103)/T(18656);
    static const T c1=T(35)/T(384), c3=T(500)/T(1113), c4=T(125)/T(192), c5=T(-2187)/T(6784), c6=T(11)/T(84);
    static const T e1=T(71)/T(57600), e3=T(-71)/T(16695), e4=T(71)/T(1920), e5=T(-17253)/T(339200), e6=T(22)/T(525), e7=T(-1)/T(40);

    OdeResult<T> result;
    result.success = true;
    size_t n = y0.size();
    std::vector<T> y = y0;
    T t = t0, dt = dt_initial;
    result.t.push_back(t);
    result.y.push_back(y);

    while (t < t_end) {
        dt = std::min(dt, t_end - t);
        auto k1 = f(t, y);
        std::vector<T> y2(n), y3(n), y4(n), y5(n), y6(n);
        for (size_t i=0;i<n;++i) y2[i]=y[i]+dt*b21*k1[i];
        auto k2=f(t+a2*dt,y2);
        for (size_t i=0;i<n;++i) y3[i]=y[i]+dt*(b31*k1[i]+b32*k2[i]);
        auto k3=f(t+a3*dt,y3);
        for (size_t i=0;i<n;++i) y4[i]=y[i]+dt*(b41*k1[i]+b42*k2[i]+b43*k3[i]);
        auto k4=f(t+a4*dt,y4);
        for (size_t i=0;i<n;++i) y5[i]=y[i]+dt*(b51*k1[i]+b52*k2[i]+b53*k3[i]+b54*k4[i]);
        auto k5=f(t+a5*dt,y5);
        for (size_t i=0;i<n;++i) y6[i]=y[i]+dt*(b61*k1[i]+b62*k2[i]+b63*k3[i]+b64*k4[i]+b65*k5[i]);
        auto k6=f(t+dt,y6);

        // 5th order solution
        std::vector<T> y_new(n);
        for (size_t i=0;i<n;++i)
            y_new[i]=y[i]+dt*(c1*k1[i]+c3*k3[i]+c4*k4[i]+c5*k5[i]+c6*k6[i]);

        // Error estimate
        auto k7=f(t+dt,y_new);
        T err(0);
        for (size_t i=0;i<n;++i) {
            T ei=dt*(e1*k1[i]+e3*k3[i]+e4*k4[i]+e5*k5[i]+e6*k6[i]+e7*k7[i]);
            T scale=atol+rtol*math::max_val(math::abs_val(y[i]),math::abs_val(y_new[i]));
            err+=ei*ei/(scale*scale);
        }
        err=math::sqrt(err/T(n));

        if (err<=T(1)||dt<=T(1e-16)) {
            t+=dt; y=y_new;
            result.t.push_back(t); result.y.push_back(y);
        }
        T factor=T("0.9")*math::pow(err,T(-1)/T(5));
        factor=math::clamp(factor,T("0.2"),T(5));
        dt*=factor;
    }
    return result;
}

// =============================================================================
// Interpolation
// =============================================================================

template<typename T>
T cubic_interp(T t, T y0, T y1, T y2, T y3) {
    // Catmull-Rom spline
    T t2=t*t, t3=t2*t;
    return T("0.5")*((T(2)*y1)+(-y0+y2)*t+(T(2)*y0-T(5)*y1+T(4)*y2-y3)*t2+(-y0+T(3)*y1-T(3)*y2+y3)*t3);
}

template<typename T>
class CubicSpline {
    std::vector<T> x_, y_, a_, b_, c_, d_;
public:
    CubicSpline(const std::vector<T>& x, const std::vector<T>& y) : x_(x), y_(y) {
        size_t n=x.size();
        a_=y; b_.resize(n-1); c_.resize(n); d_.resize(n-1);
        std::vector<T> h(n-1), alpha(n-1), l(n), mu(n), z(n);
        for(size_t i=0;i<n-1;++i) h[i]=x[i+1]-x[i];
        for(size_t i=1;i<n-1;++i)
            alpha[i]=T(3)*(a_[i+1]-a_[i])/h[i]-T(3)*(a_[i]-a_[i-1])/h[i-1];
        l[0]=T(1); mu[0]=T(0); z[0]=T(0);
        for(size_t i=1;i<n-1;++i){
            l[i]=T(2)*(x[i+1]-x[i-1])-h[i-1]*mu[i-1];
            mu[i]=h[i]/l[i];
            z[i]=(alpha[i]-h[i-1]*z[i-1])/l[i];
        }
        l[n-1]=T(1); z[n-1]=T(0); c_[n-1]=T(0);
        for(int j=int(n)-2;j>=0;--j){
            c_[j]=z[j]-mu[j]*c_[j+1];
            b_[j]=(a_[j+1]-a_[j])/h[j]-h[j]*(c_[j+1]+T(2)*c_[j])/T(3);
            d_[j]=(c_[j+1]-c_[j])/(T(3)*h[j]);
        }
    }
    T operator()(T xv) const {
        size_t n=x_.size();
        size_t i=n-2;
        for(size_t j=0;j<n-1;++j) if(xv<x_[j+1]){i=j;break;}
        T dx=xv-x_[i];
        return a_[i]+b_[i]*dx+c_[i]*dx*dx+d_[i]*dx*dx*dx;
    }
};

} // namespace gencalc::numerics
#endif // GENCALC_NUMERICS_HPP
