#pragma once
// =============================================================================
// gencalc/scene/types.hpp — Core 3D types: vectors, quaternions, transforms,
//                           bounding volumes, vertex formats, topology
// Part of libgencalc_scene · gen_algo v1.4.0
// =============================================================================

#ifndef GENCALC_SCENE_TYPES_HPP
#define GENCALC_SCENE_TYPES_HPP

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include <algorithm>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace gencalc::scene {

// =============================================================================
// Vector Types
// =============================================================================

template<typename T>
struct Vec3 {
    T x, y, z;
    Vec3() : x(0), y(0), z(0) {}
    Vec3(T x, T y, T z) : x(x), y(y), z(z) {}

    Vec3 operator+(const Vec3& o) const { return {x+o.x, y+o.y, z+o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x-o.x, y-o.y, z-o.z}; }
    Vec3 operator*(T s) const { return {x*s, y*s, z*s}; }
    Vec3 operator/(T s) const { return {x/s, y/s, z/s}; }
    Vec3& operator+=(const Vec3& o) { x+=o.x; y+=o.y; z+=o.z; return *this; }
    Vec3& operator*=(T s) { x*=s; y*=s; z*=s; return *this; }
};

using Vec3f = Vec3<float>;

template<typename T> inline T dot(const Vec3<T>& a, const Vec3<T>& b) {
    return a.x*b.x + a.y*b.y + a.z*b.z;
}

template<typename T> inline Vec3<T> cross(const Vec3<T>& a, const Vec3<T>& b) {
    return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
}

template<typename T> inline T length(const Vec3<T>& v) {
    return std::sqrt(dot(v, v));
}

template<typename T> inline T length_squared(const Vec3<T>& v) {
    return dot(v, v);
}

template<typename T> inline Vec3<T> normalize(const Vec3<T>& v) {
    T len = length(v);
    return (len > T(1e-8)) ? v / len : Vec3<T>(0, 0, 0);
}

template<typename T> inline Vec3<T> lerp(const Vec3<T>& a, const Vec3<T>& b, T t) {
    return a + (b - a) * t;
}

template<typename T> inline T distance(const Vec3<T>& a, const Vec3<T>& b) {
    return length(b - a);
}

// =============================================================================
// Quaternion
// =============================================================================

template<typename T>
struct Quat {
    T w, x, y, z;
    Quat() : w(1), x(0), y(0), z(0) {}
    Quat(T w, T x, T y, T z) : w(w), x(x), y(y), z(z) {}

    static Quat identity() { return {1, 0, 0, 0}; }
};

using Quatf = Quat<float>;

template<typename T>
inline Quat<T> quat_from_axis_angle(const Vec3<T>& axis, T angle_rad) {
    T half = angle_rad / T(2);
    T s = std::sin(half);
    Vec3<T> n = normalize(axis);
    return {std::cos(half), n.x * s, n.y * s, n.z * s};
}

template<typename T>
inline Quat<T> quat_from_euler(T pitch, T yaw, T roll) {
    T cp = std::cos(pitch/T(2)), sp = std::sin(pitch/T(2));
    T cy = std::cos(yaw/T(2)),   sy = std::sin(yaw/T(2));
    T cr = std::cos(roll/T(2)),  sr = std::sin(roll/T(2));
    return {
        cr*cp*cy + sr*sp*sy,
        sr*cp*cy - cr*sp*sy,
        cr*sp*cy + sr*cp*sy,
        cr*cp*sy - sr*sp*cy
    };
}

template<typename T>
inline Vec3<T> quat_to_euler(const Quat<T>& q) {
    T sinr_cosp = T(2) * (q.w*q.x + q.y*q.z);
    T cosr_cosp = T(1) - T(2) * (q.x*q.x + q.y*q.y);
    T pitch = std::atan2(sinr_cosp, cosr_cosp);

    T sinp = T(2) * (q.w*q.y - q.z*q.x);
    T yaw = (std::abs(sinp) >= T(1)) ? std::copysign(T(M_PI)/T(2), sinp) : std::asin(sinp);

    T siny_cosp = T(2) * (q.w*q.z + q.x*q.y);
    T cosy_cosp = T(1) - T(2) * (q.y*q.y + q.z*q.z);
    T roll = std::atan2(siny_cosp, cosy_cosp);

    return {pitch, yaw, roll};
}

template<typename T>
inline Quat<T> quat_multiply(const Quat<T>& a, const Quat<T>& b) {
    return {
        a.w*b.w - a.x*b.x - a.y*b.y - a.z*b.z,
        a.w*b.x + a.x*b.w + a.y*b.z - a.z*b.y,
        a.w*b.y - a.x*b.z + a.y*b.w + a.z*b.x,
        a.w*b.z + a.x*b.y - a.y*b.x + a.z*b.w
    };
}

template<typename T>
inline Quat<T> quat_normalize(const Quat<T>& q) {
    T len = std::sqrt(q.w*q.w + q.x*q.x + q.y*q.y + q.z*q.z);
    if (len < T(1e-8)) return Quat<T>::identity();
    T inv = T(1) / len;
    return {q.w*inv, q.x*inv, q.y*inv, q.z*inv};
}

template<typename T>
inline Quat<T> quat_conjugate(const Quat<T>& q) {
    return {q.w, -q.x, -q.y, -q.z};
}

template<typename T>
inline Vec3<T> quat_rotate_vec(const Quat<T>& q, const Vec3<T>& v) {
    Vec3<T> u(q.x, q.y, q.z);
    T s = q.w;
    return u * T(2) * dot(u, v) + v * (s*s - dot(u, u)) + cross(u, v) * T(2) * s;
}

/** Spherical linear interpolation */
template<typename T>
inline Quat<T> quat_slerp(const Quat<T>& a, const Quat<T>& b, T t) {
    T d = a.w*b.w + a.x*b.x + a.y*b.y + a.z*b.z;
    Quat<T> bb = b;
    if (d < T(0)) { d = -d; bb = {-b.w, -b.x, -b.y, -b.z}; }
    if (d > T("0.9995")) {
        // Nearly identical: use nlerp
        Quat<T> r = {
            a.w + t*(bb.w - a.w), a.x + t*(bb.x - a.x),
            a.y + t*(bb.y - a.y), a.z + t*(bb.z - a.z)
        };
        return quat_normalize(r);
    }
    T theta = std::acos(d);
    T sin_theta = std::sin(theta);
    T wa = std::sin((T(1)-t)*theta) / sin_theta;
    T wb = std::sin(t*theta) / sin_theta;
    return {wa*a.w + wb*bb.w, wa*a.x + wb*bb.x, wa*a.y + wb*bb.y, wa*a.z + wb*bb.z};
}

/** Normalized linear interpolation (faster, adequate for small angles) */
template<typename T>
inline Quat<T> quat_nlerp(const Quat<T>& a, const Quat<T>& b, T t) {
    T d = a.w*b.w + a.x*b.x + a.y*b.y + a.z*b.z;
    Quat<T> bb = (d < T(0)) ? Quat<T>{-b.w,-b.x,-b.y,-b.z} : b;
    Quat<T> r = {
        a.w + t*(bb.w - a.w), a.x + t*(bb.x - a.x),
        a.y + t*(bb.y - a.y), a.z + t*(bb.z - a.z)
    };
    return quat_normalize(r);
}

// =============================================================================
// Transform (TRS)
// =============================================================================

template<typename T>
struct Transform {
    Vec3<T> position;
    Quat<T> rotation;
    Vec3<T> scale;

    static Transform identity() {
        return {{0,0,0}, Quat<T>::identity(), {1,1,1}};
    }
};

using Transformf = Transform<float>;

/** Compose parent × local transform */
template<typename T>
inline Transform<T> compose_transform(const Transform<T>& parent, const Transform<T>& local) {
    Transform<T> result;
    result.rotation = quat_multiply(parent.rotation, local.rotation);
    result.scale = {parent.scale.x * local.scale.x,
                    parent.scale.y * local.scale.y,
                    parent.scale.z * local.scale.z};
    Vec3<T> rotated_scaled = quat_rotate_vec(parent.rotation,
        {local.position.x * parent.scale.x,
         local.position.y * parent.scale.y,
         local.position.z * parent.scale.z});
    result.position = parent.position + rotated_scaled;
    return result;
}

template<typename T>
inline Vec3<T> transform_point(const Transform<T>& t, const Vec3<T>& p) {
    Vec3<T> scaled = {p.x * t.scale.x, p.y * t.scale.y, p.z * t.scale.z};
    return t.position + quat_rotate_vec(t.rotation, scaled);
}

template<typename T>
inline Vec3<T> transform_direction(const Transform<T>& t, const Vec3<T>& d) {
    return quat_rotate_vec(t.rotation, d);
}

/** Convert TRS to 4×4 column-major matrix */
template<typename T>
inline void transform_to_matrix(const Transform<T>& t, float out[16]) {
    Quat<T> q = t.rotation;
    T xx=q.x*q.x, yy=q.y*q.y, zz=q.z*q.z;
    T xy=q.x*q.y, xz=q.x*q.z, yz=q.y*q.z;
    T wx=q.w*q.x, wy=q.w*q.y, wz=q.w*q.z;

    out[0]  = (1-2*(yy+zz)) * t.scale.x;
    out[1]  = (2*(xy+wz))   * t.scale.x;
    out[2]  = (2*(xz-wy))   * t.scale.x;
    out[3]  = 0;
    out[4]  = (2*(xy-wz))   * t.scale.y;
    out[5]  = (1-2*(xx+zz)) * t.scale.y;
    out[6]  = (2*(yz+wx))   * t.scale.y;
    out[7]  = 0;
    out[8]  = (2*(xz+wy))   * t.scale.z;
    out[9]  = (2*(yz-wx))   * t.scale.z;
    out[10] = (1-2*(xx+yy)) * t.scale.z;
    out[11] = 0;
    out[12] = t.position.x;
    out[13] = t.position.y;
    out[14] = t.position.z;
    out[15] = 1;
}

// =============================================================================
// Bounding Volumes
// =============================================================================

template<typename T>
struct AABB {
    Vec3<T> min_pt, max_pt;

    bool contains(const Vec3<T>& p) const {
        return p.x >= min_pt.x && p.x <= max_pt.x &&
               p.y >= min_pt.y && p.y <= max_pt.y &&
               p.z >= min_pt.z && p.z <= max_pt.z;
    }

    bool intersects(const AABB& o) const {
        return min_pt.x <= o.max_pt.x && max_pt.x >= o.min_pt.x &&
               min_pt.y <= o.max_pt.y && max_pt.y >= o.min_pt.y &&
               min_pt.z <= o.max_pt.z && max_pt.z >= o.min_pt.z;
    }

    Vec3<T> center() const { return (min_pt + max_pt) * T("0.5"); }
    Vec3<T> extents() const { return (max_pt - min_pt) * T("0.5"); }

    T surface_area() const {
        Vec3<T> d = max_pt - min_pt;
        return T(2) * (d.x*d.y + d.y*d.z + d.z*d.x);
    }
};

template<typename T>
struct BoundingSphere {
    Vec3<T> center;
    T radius;

    bool contains(const Vec3<T>& p) const {
        return length_squared(p - center) <= radius * radius;
    }

    bool intersects(const BoundingSphere& o) const {
        T dist = length(o.center - center);
        return dist <= (radius + o.radius);
    }
};

template<typename T>
struct Frustum {
    T planes[6][4]; // {nx, ny, nz, d} where nx*x+ny*y+nz*z+d >= 0 is inside

    bool contains_point(const Vec3<T>& p) const {
        for (int i = 0; i < 6; ++i)
            if (planes[i][0]*p.x + planes[i][1]*p.y + planes[i][2]*p.z + planes[i][3] < T(0))
                return false;
        return true;
    }

    bool intersects_aabb(const AABB<T>& box) const {
        for (int i = 0; i < 6; ++i) {
            Vec3<T> p_positive = {
                (planes[i][0] >= 0) ? box.max_pt.x : box.min_pt.x,
                (planes[i][1] >= 0) ? box.max_pt.y : box.min_pt.y,
                (planes[i][2] >= 0) ? box.max_pt.z : box.min_pt.z
            };
            if (planes[i][0]*p_positive.x + planes[i][1]*p_positive.y +
                planes[i][2]*p_positive.z + planes[i][3] < T(0))
                return false;
        }
        return true;
    }
};

// =============================================================================
// Vertex Formats
// =============================================================================

struct VertexPNT {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
};

struct VertexPNTBT {
    float px, py, pz;
    float nx, ny, nz;
    float tx, ty, tz;
    float bx, by, bz;
    float u, v;
};

struct VertexSkinned {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
    uint32_t bone_indices[4];
    float bone_weights[4];
};

struct VertexSubdiv {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
    float edge_factor;
    float patch_distance;
};

// =============================================================================
// Enums
// =============================================================================

enum class Topology : uint8_t {
    Triangles, TriangleStrip, Lines, LineStrip, Points, Patches_3, Patches_4
};

enum class NodeType : uint8_t {
    Empty, Mesh, Camera, Light, Bone, Emitter, Audio, Portal, LODGroup
};

enum class SubdivScheme : uint8_t {
    Loop, CatmullClark, Butterfly, Sqrt3, PNTriangles, Phong, Displacement
};

enum class InterpMode : uint8_t {
    Step, Linear, CubicSpline, Slerp, Hermite
};

enum class BlendMode : uint8_t {
    Normal, Multiply, Screen, Overlay, Add, AlphaBlend
};

} // namespace gencalc::scene
#endif // GENCALC_SCENE_TYPES_HPP
