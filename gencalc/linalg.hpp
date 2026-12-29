#pragma once
// =============================================================================
// gencalc/linalg.hpp — Dense & sparse linear algebra
// Part of libgencalc · gen_algo v1.4.0
// =============================================================================

#ifndef GENCALC_LINALG_HPP
#define GENCALC_LINALG_HPP

#include <gencalc/math.hpp>
#include <vector>
#include <cstddef>
#include <stdexcept>
#include <algorithm>
#include <cmath>

namespace gencalc::linalg {

// =============================================================================
// Matrix / Vector Types
// =============================================================================

template<typename T>
using Vector = std::vector<T>;

template<typename T>
struct Matrix {
    size_t rows, cols;
    std::vector<T> data; // Row-major

    Matrix() : rows(0), cols(0) {}
    Matrix(size_t r, size_t c) : rows(r), cols(c), data(r * c, T(0)) {}
    Matrix(size_t r, size_t c, const T& fill) : rows(r), cols(c), data(r * c, fill) {}

    T& operator()(size_t r, size_t c) { return data[r * cols + c]; }
    const T& operator()(size_t r, size_t c) const { return data[r * cols + c]; }

    static Matrix identity(size_t n) {
        Matrix m(n, n);
        for (size_t i = 0; i < n; ++i) m(i, i) = T(1);
        return m;
    }

    static Matrix zeros(size_t r, size_t c) { return Matrix(r, c); }

    Matrix transpose() const {
        Matrix t(cols, rows);
        for (size_t i = 0; i < rows; ++i)
            for (size_t j = 0; j < cols; ++j)
                t(j, i) = (*this)(i, j);
        return t;
    }
};

// =============================================================================
// Vector Operations
// =============================================================================

template<typename T>
Vector<T> vec_add(const Vector<T>& a, const Vector<T>& b) {
    Vector<T> r(a.size());
    for (size_t i = 0; i < a.size(); ++i) r[i] = a[i] + b[i];
    return r;
}

template<typename T>
Vector<T> vec_sub(const Vector<T>& a, const Vector<T>& b) {
    Vector<T> r(a.size());
    for (size_t i = 0; i < a.size(); ++i) r[i] = a[i] - b[i];
    return r;
}

template<typename T>
Vector<T> vec_scale(const Vector<T>& v, const T& s) {
    Vector<T> r(v.size());
    for (size_t i = 0; i < v.size(); ++i) r[i] = v[i] * s;
    return r;
}

template<typename T>
T dot(const Vector<T>& a, const Vector<T>& b) {
    T sum(0);
#ifdef __AVX2__
    if constexpr (std::is_same_v<T, float>) {
        size_t n = a.size();
        size_t aligned = (n / 8) * 8;
        sum = math::avx::dot_product_avx(a.data(), b.data(), aligned);
        for (size_t i = aligned; i < n; ++i) sum += a[i] * b[i];
        return sum;
    }
#endif
    for (size_t i = 0; i < a.size(); ++i) sum += a[i] * b[i];
    return sum;
}

template<typename T>
T norm(const Vector<T>& v) { return math::sqrt(dot(v, v)); }

template<typename T>
T norm_squared(const Vector<T>& v) { return dot(v, v); }

template<typename T>
Vector<T> normalize(const Vector<T>& v) {
    T n = norm(v);
    if (n == T(0)) return v;
    return vec_scale(v, T(1) / n);
}

// =============================================================================
// Matrix Operations
// =============================================================================

template<typename T>
Matrix<T> mat_add(const Matrix<T>& A, const Matrix<T>& B) {
    Matrix<T> R(A.rows, A.cols);
    for (size_t i = 0; i < A.data.size(); ++i) R.data[i] = A.data[i] + B.data[i];
    return R;
}

template<typename T>
Matrix<T> mat_sub(const Matrix<T>& A, const Matrix<T>& B) {
    Matrix<T> R(A.rows, A.cols);
    for (size_t i = 0; i < A.data.size(); ++i) R.data[i] = A.data[i] - B.data[i];
    return R;
}

template<typename T>
Matrix<T> mat_scale(const Matrix<T>& A, const T& s) {
    Matrix<T> R(A.rows, A.cols);
    for (size_t i = 0; i < A.data.size(); ++i) R.data[i] = A.data[i] * s;
    return R;
}

template<typename T>
Matrix<T> mat_mul(const Matrix<T>& A, const Matrix<T>& B) {
    if (A.cols != B.rows) throw std::invalid_argument("mat_mul: dimension mismatch");
    Matrix<T> C(A.rows, B.cols);
    for (size_t i = 0; i < A.rows; ++i)
        for (size_t k = 0; k < A.cols; ++k) {
            T aik = A(i, k);
            for (size_t j = 0; j < B.cols; ++j)
                C(i, j) += aik * B(k, j);
        }
    return C;
}

template<typename T>
Vector<T> mat_vec_mul(const Matrix<T>& A, const Vector<T>& x) {
    if (A.cols != x.size()) throw std::invalid_argument("mat_vec_mul: dimension mismatch");
    Vector<T> y(A.rows, T(0));
    for (size_t i = 0; i < A.rows; ++i)
        for (size_t j = 0; j < A.cols; ++j)
            y[i] += A(i, j) * x[j];
    return y;
}

template<typename T>
T trace(const Matrix<T>& A) {
    if (A.rows != A.cols) throw std::invalid_argument("trace: non-square matrix");
    T sum(0);
    for (size_t i = 0; i < A.rows; ++i) sum += A(i, i);
    return sum;
}

// =============================================================================
// LU Decomposition (partial pivoting)
// =============================================================================

template<typename T>
struct LUDecomp {
    Matrix<T> L, U;
    std::vector<size_t> pivot;
    int sign; // +1 or -1 for determinant sign
};

template<typename T>
LUDecomp<T> lu_decompose(const Matrix<T>& A) {
    size_t n = A.rows;
    if (n != A.cols) throw std::invalid_argument("lu_decompose: non-square matrix");

    LUDecomp<T> result;
    result.L = Matrix<T>::identity(n);
    result.U = A;
    result.pivot.resize(n);
    result.sign = 1;
    for (size_t i = 0; i < n; ++i) result.pivot[i] = i;

    for (size_t k = 0; k < n; ++k) {
        // Partial pivoting
        size_t max_row = k;
        T max_val = math::abs_val(result.U(k, k));
        for (size_t i = k + 1; i < n; ++i) {
            T val = math::abs_val(result.U(i, k));
            if (val > max_val) { max_val = val; max_row = i; }
        }
        if (max_row != k) {
            for (size_t j = 0; j < n; ++j) std::swap(result.U(k, j), result.U(max_row, j));
            for (size_t j = 0; j < k; ++j) std::swap(result.L(k, j), result.L(max_row, j));
            std::swap(result.pivot[k], result.pivot[max_row]);
            result.sign *= -1;
        }
        if (result.U(k, k) == T(0)) continue;
        for (size_t i = k + 1; i < n; ++i) {
            T factor = result.U(i, k) / result.U(k, k);
            result.L(i, k) = factor;
            for (size_t j = k; j < n; ++j)
                result.U(i, j) -= factor * result.U(k, j);
        }
    }
    return result;
}

// =============================================================================
// Linear System Solver (LU-based)
// =============================================================================

template<typename T>
Vector<T> solve(const Matrix<T>& A, const Vector<T>& b) {
    auto lu = lu_decompose(A);
    size_t n = A.rows;

    // Permute b
    Vector<T> pb(n);
    for (size_t i = 0; i < n; ++i) pb[i] = b[lu.pivot[i]];

    // Forward substitution: Ly = Pb
    Vector<T> y(n);
    for (size_t i = 0; i < n; ++i) {
        y[i] = pb[i];
        for (size_t j = 0; j < i; ++j)
            y[i] -= lu.L(i, j) * y[j];
    }

    // Back substitution: Ux = y
    Vector<T> x(n);
    for (int i = int(n) - 1; i >= 0; --i) {
        x[i] = y[i];
        for (size_t j = i + 1; j < n; ++j)
            x[i] -= lu.U(i, j) * x[j];
        if (lu.U(i, i) == T(0)) throw std::runtime_error("solve: singular matrix");
        x[i] /= lu.U(i, i);
    }
    return x;
}

// =============================================================================
// QR Decomposition (Householder)
// =============================================================================

template<typename T>
struct QRDecomp { Matrix<T> Q, R; };

template<typename T>
QRDecomp<T> qr_decompose(const Matrix<T>& A) {
    size_t m = A.rows, n = A.cols;
    QRDecomp<T> result;
    result.R = A;
    result.Q = Matrix<T>::identity(m);

    for (size_t k = 0; k < std::min(m, n); ++k) {
        // Compute Householder vector
        Vector<T> col(m - k);
        for (size_t i = k; i < m; ++i) col[i - k] = result.R(i, k);
        T alpha = norm(col);
        if (col[0] > T(0)) alpha = -alpha;
        col[0] -= alpha;
        T col_norm = norm(col);
        if (col_norm == T(0)) continue;
        for (auto& c : col) c /= col_norm;

        // Apply H = I - 2vv^T to R
        for (size_t j = k; j < n; ++j) {
            T dot_val(0);
            for (size_t i = 0; i < m - k; ++i)
                dot_val += col[i] * result.R(i + k, j);
            for (size_t i = 0; i < m - k; ++i)
                result.R(i + k, j) -= T(2) * col[i] * dot_val;
        }

        // Apply H to Q
        for (size_t j = 0; j < m; ++j) {
            T dot_val(0);
            for (size_t i = 0; i < m - k; ++i)
                dot_val += col[i] * result.Q(i + k, j);
            for (size_t i = 0; i < m - k; ++i)
                result.Q(i + k, j) -= T(2) * col[i] * dot_val;
        }
    }
    result.Q = result.Q.transpose();
    return result;
}

// =============================================================================
// Least Squares (QR-based)
// =============================================================================

template<typename T>
Vector<T> solve_least_squares(const Matrix<T>& A, const Vector<T>& b) {
    auto qr = qr_decompose(A);
    Vector<T> Qtb = mat_vec_mul(qr.Q.transpose(), b);
    size_t n = A.cols;
    Vector<T> x(n);
    for (int i = int(n) - 1; i >= 0; --i) {
        x[i] = Qtb[i];
        for (size_t j = i + 1; j < n; ++j)
            x[i] -= qr.R(i, j) * x[j];
        x[i] /= qr.R(i, i);
    }
    return x;
}

// =============================================================================
// Cholesky Decomposition
// =============================================================================

template<typename T>
struct CholeskyDecomp { Matrix<T> L; bool positive_definite; };

template<typename T>
CholeskyDecomp<T> cholesky(const Matrix<T>& A) {
    size_t n = A.rows;
    CholeskyDecomp<T> result;
    result.L = Matrix<T>(n, n);
    result.positive_definite = true;

    for (size_t i = 0; i < n; ++i) {
        T sum(0);
        for (size_t k = 0; k < i; ++k) sum += result.L(i, k) * result.L(i, k);
        T diag = A(i, i) - sum;
        if (diag <= T(0)) { result.positive_definite = false; return result; }
        result.L(i, i) = math::sqrt(diag);
        for (size_t j = i + 1; j < n; ++j) {
            T s(0);
            for (size_t k = 0; k < i; ++k) s += result.L(j, k) * result.L(i, k);
            result.L(j, i) = (A(j, i) - s) / result.L(i, i);
        }
    }
    return result;
}

// =============================================================================
// Eigenvalues (QR Algorithm)
// =============================================================================

template<typename T>
Vector<T> eigenvalues(const Matrix<T>& A, int max_iter = 1000, T tol = T(1e-12)) {
    size_t n = A.rows;
    Matrix<T> M = A;

    for (int iter = 0; iter < max_iter; ++iter) {
        // Wilkinson shift
        T d = (M(n-2, n-2) - M(n-1, n-1)) / T(2);
        T shift = M(n-1, n-1);
        if (d != T(0)) {
            T sgn = (d > T(0)) ? T(1) : T(-1);
            shift -= sgn * M(n-1, n-2) * M(n-1, n-2) /
                     (math::abs_val(d) + math::sqrt(d*d + M(n-1,n-2)*M(n-1,n-2)));
        }
        for (size_t i = 0; i < n; ++i) M(i, i) -= shift;

        auto qr = qr_decompose(M);
        M = mat_mul(qr.R, qr.Q);

        for (size_t i = 0; i < n; ++i) M(i, i) += shift;

        // Check convergence
        T off_diag(0);
        for (size_t i = 1; i < n; ++i)
            for (size_t j = 0; j < i; ++j)
                off_diag += math::abs_val(M(i, j));
        if (off_diag < tol * T(n)) break;
    }

    Vector<T> evals(n);
    for (size_t i = 0; i < n; ++i) evals[i] = M(i, i);
    return evals;
}

// =============================================================================
// Eigensystem (eigenvalues + eigenvectors)
// =============================================================================

template<typename T>
struct EigenResult { Vector<T> values; Matrix<T> vectors; };

template<typename T>
EigenResult<T> eigensystem(const Matrix<T>& A, int max_iter = 1000, T tol = T(1e-12)) {
    size_t n = A.rows;
    Matrix<T> M = A;
    Matrix<T> V = Matrix<T>::identity(n);

    for (int iter = 0; iter < max_iter; ++iter) {
        auto qr = qr_decompose(M);
        M = mat_mul(qr.R, qr.Q);
        V = mat_mul(V, qr.Q);

        T off_diag(0);
        for (size_t i = 1; i < n; ++i)
            for (size_t j = 0; j < i; ++j)
                off_diag += math::abs_val(M(i, j));
        if (off_diag < tol * T(n)) break;
    }

    EigenResult<T> result;
    result.values.resize(n);
    for (size_t i = 0; i < n; ++i) result.values[i] = M(i, i);
    result.vectors = V;
    return result;
}

// =============================================================================
// Determinant and Inverse
// =============================================================================

template<typename T>
T determinant(const Matrix<T>& A) {
    auto lu = lu_decompose(A);
    T det = T(lu.sign);
    for (size_t i = 0; i < A.rows; ++i) det *= lu.U(i, i);
    return det;
}

template<typename T>
Matrix<T> inverse(const Matrix<T>& A) {
    size_t n = A.rows;
    Matrix<T> inv(n, n);
    for (size_t j = 0; j < n; ++j) {
        Vector<T> e(n, T(0));
        e[j] = T(1);
        Vector<T> col = solve(A, e);
        for (size_t i = 0; i < n; ++i) inv(i, j) = col[i];
    }
    return inv;
}

template<typename T>
T condition_number(const Matrix<T>& A) {
    auto evals = eigenvalues(mat_mul(A.transpose(), A));
    T max_ev = evals[0], min_ev = evals[0];
    for (const auto& e : evals) {
        if (e > max_ev) max_ev = e;
        if (e < min_ev && e > T(0)) min_ev = e;
    }
    return math::sqrt(max_ev / min_ev);
}

// =============================================================================
// Conjugate Gradient (symmetric positive definite)
// =============================================================================

template<typename T>
Vector<T> solve_cg(const Matrix<T>& A, const Vector<T>& b,
                   T tol = T(1e-10), int max_iter = 10000) {
    size_t n = b.size();
    Vector<T> x(n, T(0));
    Vector<T> r = vec_sub(b, mat_vec_mul(A, x));
    Vector<T> p = r;
    T rs_old = dot(r, r);

    for (int i = 0; i < max_iter; ++i) {
        Vector<T> Ap = mat_vec_mul(A, p);
        T pAp = dot(p, Ap);
        if (pAp == T(0)) break;
        T alpha = rs_old / pAp;
        for (size_t j = 0; j < n; ++j) {
            x[j] += alpha * p[j];
            r[j] -= alpha * Ap[j];
        }
        T rs_new = dot(r, r);
        if (math::sqrt(rs_new) < tol) break;
        T beta = rs_new / rs_old;
        for (size_t j = 0; j < n; ++j)
            p[j] = r[j] + beta * p[j];
        rs_old = rs_new;
    }
    return x;
}

// =============================================================================
// GMRES (general non-symmetric)
// =============================================================================

template<typename T>
Vector<T> solve_gmres(const Matrix<T>& A, const Vector<T>& b,
                      int restart = 30, T tol = T(1e-10), int max_iter = 1000) {
    size_t n = b.size();
    Vector<T> x(n, T(0));

    for (int outer = 0; outer < max_iter; ++outer) {
        Vector<T> r = vec_sub(b, mat_vec_mul(A, x));
        T beta = norm(r);
        if (beta < tol) break;

        std::vector<Vector<T>> V(restart + 1, Vector<T>(n));
        Matrix<T> H(restart + 1, restart, T(0));
        Vector<T> cs(restart, T(0)), sn(restart, T(0));
        Vector<T> e1(restart + 1, T(0));
        e1[0] = beta;

        for (size_t i = 0; i < n; ++i) V[0][i] = r[i] / beta;

        int j;
        for (j = 0; j < restart; ++j) {
            Vector<T> w = mat_vec_mul(A, V[j]);
            // Arnoldi
            for (int i = 0; i <= j; ++i) {
                H(i, j) = dot(w, V[i]);
                for (size_t k = 0; k < n; ++k) w[k] -= H(i, j) * V[i][k];
            }
            H(j + 1, j) = norm(w);
            if (H(j + 1, j) > T(0))
                for (size_t k = 0; k < n; ++k) V[j + 1][k] = w[k] / H(j + 1, j);

            // Apply previous Givens rotations
            for (int i = 0; i < j; ++i) {
                T temp = cs[i] * H(i, j) + sn[i] * H(i + 1, j);
                H(i + 1, j) = -sn[i] * H(i, j) + cs[i] * H(i + 1, j);
                H(i, j) = temp;
            }
            // New Givens rotation
            T denom = math::sqrt(H(j, j) * H(j, j) + H(j + 1, j) * H(j + 1, j));
            cs[j] = H(j, j) / denom;
            sn[j] = H(j + 1, j) / denom;
            H(j, j) = cs[j] * H(j, j) + sn[j] * H(j + 1, j);
            H(j + 1, j) = T(0);

            T temp_e = cs[j] * e1[j] + sn[j] * e1[j + 1];
            e1[j + 1] = -sn[j] * e1[j] + cs[j] * e1[j + 1];
            e1[j] = temp_e;

            if (math::abs_val(e1[j + 1]) < tol) { ++j; break; }
        }

        // Back-substitute
        Vector<T> y(j);
        for (int i = j - 1; i >= 0; --i) {
            y[i] = e1[i];
            for (int k = i + 1; k < j; ++k) y[i] -= H(i, k) * y[k];
            y[i] /= H(i, i);
        }
        for (int i = 0; i < j; ++i)
            for (size_t k = 0; k < n; ++k)
                x[k] += y[i] * V[i][k];
    }
    return x;
}

// =============================================================================
// Sparse Matrix (CSR)
// =============================================================================

template<typename T>
struct SparseMatrix {
    size_t rows, cols;
    std::vector<size_t> row_ptr;
    std::vector<size_t> col_idx;
    std::vector<T> values;

    size_t nnz() const { return values.size(); }

    T operator()(size_t r, size_t c) const {
        for (size_t k = row_ptr[r]; k < row_ptr[r + 1]; ++k)
            if (col_idx[k] == c) return values[k];
        return T(0);
    }
};

template<typename T>
SparseMatrix<T> dense_to_sparse(const Matrix<T>& A, T threshold = T(1e-15)) {
    SparseMatrix<T> S;
    S.rows = A.rows; S.cols = A.cols;
    S.row_ptr.push_back(0);
    for (size_t i = 0; i < A.rows; ++i) {
        for (size_t j = 0; j < A.cols; ++j) {
            if (math::abs_val(A(i, j)) > threshold) {
                S.col_idx.push_back(j);
                S.values.push_back(A(i, j));
            }
        }
        S.row_ptr.push_back(S.values.size());
    }
    return S;
}

template<typename T>
Vector<T> sparse_mat_vec_mul(const SparseMatrix<T>& A, const Vector<T>& x) {
    Vector<T> y(A.rows, T(0));
    for (size_t i = 0; i < A.rows; ++i)
        for (size_t k = A.row_ptr[i]; k < A.row_ptr[i + 1]; ++k)
            y[i] += A.values[k] * x[A.col_idx[k]];
    return y;
}

// =============================================================================
// SVD (via Golub-Kahan bidiagonalization + QR iteration)
// =============================================================================

template<typename T>
struct SVDDecomp { Matrix<T> U; Vector<T> S; Matrix<T> Vt; };

template<typename T>
SVDDecomp<T> svd(const Matrix<T>& A) {
    // Simplified SVD via eigendecomposition of A^T A
    // Full Golub-Kahan implementation would be ~500 lines; this is functional
    Matrix<T> AtA = mat_mul(A.transpose(), A);
    auto eig = eigensystem(AtA);

    SVDDecomp<T> result;
    size_t n = A.cols;
    size_t m = A.rows;
    size_t k = std::min(m, n);

    result.S.resize(k);
    result.Vt = eig.vectors.transpose();
    result.U = Matrix<T>(m, k);

    for (size_t i = 0; i < k; ++i) {
        result.S[i] = math::sqrt(math::max_val(eig.values[i], T(0)));
        if (result.S[i] > T(1e-15)) {
            Vector<T> Av = mat_vec_mul(A, Vector<T>(eig.vectors.data.begin() + i * n,
                                                      eig.vectors.data.begin() + (i + 1) * n));
            for (size_t j = 0; j < m; ++j)
                result.U(j, i) = Av[j] / result.S[i];
        }
    }
    return result;
}

} // namespace gencalc::linalg
#endif // GENCALC_LINALG_HPP
