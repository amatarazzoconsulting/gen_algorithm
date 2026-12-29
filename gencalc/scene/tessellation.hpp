#pragma once
// =============================================================================
// gencalc/scene/tessellation.hpp — Adaptive subdivision & tessellation
// Part of libgencalc_scene · gen_algo v1.4.0
// =============================================================================

#ifndef GENCALC_SCENE_TESSELLATION_HPP
#define GENCALC_SCENE_TESSELLATION_HPP

#include <gencalc/scene/types.hpp>
#include <vector>
#include <cmath>
#include <algorithm>
#include <unordered_map>

namespace gencalc::scene::tessellation {

// =============================================================================
// Adaptive Tessellation Factors
// =============================================================================

struct TessFactors {
    float edge_factors[4];
    float inside_factor;
    float screen_space_error;
    float min_factor = 1.0f;
    float max_factor = 64.0f;
};

inline TessFactors compute_adaptive_factors(const AABB<float>& bounds,
                                             const Vec3f& camera_pos,
                                             float fov_y, float viewport_height,
                                             float target_pixel_error = 1.0f) {
    TessFactors tf;
    float dist = distance(camera_pos, bounds.center());
    dist = std::max(dist, 0.01f);

    float projected_size = (bounds.extents().y * 2.0f) / (dist * std::tan(fov_y * 0.5f));
    float pixels = projected_size * viewport_height * 0.5f;
    float factor = pixels / target_pixel_error;
    factor = std::max(tf.min_factor, std::min(tf.max_factor, factor));

    for (int i = 0; i < 4; ++i) tf.edge_factors[i] = factor;
    tf.inside_factor = factor;
    tf.screen_space_error = target_pixel_error;
    return tf;
}

// =============================================================================
// Loop Subdivision (Triangle Meshes)
// =============================================================================

struct SubdivResult {
    std::vector<VertexSubdiv> vertices;
    std::vector<uint32_t> indices;
    Topology topology;
    int subdivision_level;
};

/** Edge key for subdivision vertex lookup */
inline uint64_t edge_key(uint32_t a, uint32_t b) {
    return (a < b) ? (static_cast<uint64_t>(a) << 32 | b)
                   : (static_cast<uint64_t>(b) << 32 | a);
}

inline SubdivResult subdivide_loop(const std::vector<VertexPNT>& input_verts,
                                    const std::vector<uint32_t>& input_indices,
                                    int levels = 1) {
    std::vector<VertexPNT> verts = input_verts;
    std::vector<uint32_t> indices = input_indices;

    for (int level = 0; level < levels; ++level) {
        std::unordered_map<uint64_t, uint32_t> edge_midpoints;
        std::vector<VertexPNT> new_verts = verts;
        std::vector<uint32_t> new_indices;

        // Create edge midpoint vertices
        auto get_edge_vertex = [&](uint32_t a, uint32_t b) -> uint32_t {
            uint64_t key = edge_key(a, b);
            auto it = edge_midpoints.find(key);
            if (it != edge_midpoints.end()) return it->second;

            // Loop subdivision weights: 3/8(a+b) + 1/8(c+d) for interior edges
            // Simplified: average of endpoints (boundary case)
            VertexPNT mid;
            mid.px = (verts[a].px + verts[b].px) * 0.5f;
            mid.py = (verts[a].py + verts[b].py) * 0.5f;
            mid.pz = (verts[a].pz + verts[b].pz) * 0.5f;
            mid.nx = (verts[a].nx + verts[b].nx) * 0.5f;
            mid.ny = (verts[a].ny + verts[b].ny) * 0.5f;
            mid.nz = (verts[a].nz + verts[b].nz) * 0.5f;
            mid.u = (verts[a].u + verts[b].u) * 0.5f;
            mid.v = (verts[a].v + verts[b].v) * 0.5f;

            uint32_t idx = static_cast<uint32_t>(new_verts.size());
            new_verts.push_back(mid);
            edge_midpoints[key] = idx;
            return idx;
        };

        // Split each triangle into 4
        for (size_t i = 0; i < indices.size(); i += 3) {
            uint32_t a = indices[i], b = indices[i+1], c = indices[i+2];
            uint32_t ab = get_edge_vertex(a, b);
            uint32_t bc = get_edge_vertex(b, c);
            uint32_t ca = get_edge_vertex(c, a);

            new_indices.push_back(a);  new_indices.push_back(ab); new_indices.push_back(ca);
            new_indices.push_back(ab); new_indices.push_back(b);  new_indices.push_back(bc);
            new_indices.push_back(ca); new_indices.push_back(bc); new_indices.push_back(c);
            new_indices.push_back(ab); new_indices.push_back(bc); new_indices.push_back(ca);
        }

        verts = std::move(new_verts);
        indices = std::move(new_indices);
    }

    // Convert to VertexSubdiv
    SubdivResult result;
    result.topology = Topology::Triangles;
    result.subdivision_level = levels;
    result.indices = indices;
    result.vertices.resize(verts.size());
    for (size_t i = 0; i < verts.size(); ++i) {
        result.vertices[i] = {
            verts[i].px, verts[i].py, verts[i].pz,
            verts[i].nx, verts[i].ny, verts[i].nz,
            verts[i].u, verts[i].v,
            1.0f, 0.0f  // edge_factor, patch_distance
        };
    }
    return result;
}

// =============================================================================
// PN-Triangles (Point-Normal Quadratic Approximation)
// =============================================================================

struct PNTriangle {
    Vec3f positions[3];
    Vec3f normals[3];
    Vec3f control_points[6]; // Quadratic Bezier control points
};

inline std::vector<PNTriangle> generate_pn_triangles(
    const std::vector<VertexPNT>& vertices,
    const std::vector<uint32_t>& indices) {

    std::vector<PNTriangle> result;
    result.reserve(indices.size() / 3);

    for (size_t i = 0; i < indices.size(); i += 3) {
        const auto& v0 = vertices[indices[i]];
        const auto& v1 = vertices[indices[i+1]];
        const auto& v2 = vertices[indices[i+2]];

        PNTriangle pn;
        pn.positions[0] = {v0.px, v0.py, v0.pz};
        pn.positions[1] = {v1.px, v1.py, v1.pz};
        pn.positions[2] = {v2.px, v2.py, v2.pz};
        pn.normals[0] = {v0.nx, v0.ny, v0.nz};
        pn.normals[1] = {v1.nx, v1.ny, v1.nz};
        pn.normals[2] = {v2.nx, v2.ny, v2.nz};

        // Compute quadratic control points from positions and normals
        // b_ij = (2*p_i + p_j - dot(p_j-p_i, n_i)*n_i) / 3
        auto compute_cp = [](const Vec3f& pi, const Vec3f& pj, const Vec3f& ni) -> Vec3f {
            Vec3f diff = pj - pi;
            float proj = dot(diff, ni);
            return (pi * 2.0f + pj - ni * proj) / 3.0f;
        };

        pn.control_points[0] = compute_cp(pn.positions[0], pn.positions[1], pn.normals[0]); // b210
        pn.control_points[1] = compute_cp(pn.positions[1], pn.positions[0], pn.normals[1]); // b120
        pn.control_points[2] = compute_cp(pn.positions[1], pn.positions[2], pn.normals[1]); // b021
        pn.control_points[3] = compute_cp(pn.positions[2], pn.positions[1], pn.normals[2]); // b012
        pn.control_points[4] = compute_cp(pn.positions[2], pn.positions[0], pn.normals[2]); // b102
        pn.control_points[5] = compute_cp(pn.positions[0], pn.positions[2], pn.normals[0]); // b201

        result.push_back(pn);
    }
    return result;
}

/** Evaluate PN-triangle position at barycentric coordinates */
inline Vec3f evaluate_pn_position(const PNTriangle& pn, float u, float v, float w) {
    // Quadratic Bezier triangle evaluation
    float uu=u*u, vv=v*v, ww=w*w;
    float uv=u*v, vw=v*w, wu=w*u;

    return pn.positions[0]*ww + pn.positions[1]*uu + pn.positions[2]*vv
         + pn.control_points[0]*(2.0f*wu) + pn.control_points[1]*(2.0f*uv)
         + pn.control_points[2]*(2.0f*uv) + pn.control_points[3]*(2.0f*vw)
         + pn.control_points[4]*(2.0f*wu) + pn.control_points[5]*(2.0f*vw);
}

/** Evaluate PN-triangle normal at barycentric coordinates */
inline Vec3f evaluate_pn_normal(const PNTriangle& pn, float u, float v, float w) {
    // Interpolate normals quadratically
    Vec3f n = pn.normals[0]*w*w + pn.normals[1]*u*u + pn.normals[2]*v*v
            + (pn.normals[0]+pn.normals[1])*(u*w)
            + (pn.normals[1]+pn.normals[2])*(u*v)
            + (pn.normals[2]+pn.normals[0])*(v*w);
    return normalize(n);
}

// =============================================================================
// Displacement Mapping
// =============================================================================

inline void apply_displacement(std::vector<VertexSubdiv>& vertices,
                               const std::function<float(float u, float v)>& height_fn,
                               float scale = 1.0f, bool recompute_normals = true) {
    for (auto& v : vertices) {
        float h = height_fn(v.u, v.v) * scale;
        v.px += v.nx * h;
        v.py += v.ny * h;
        v.pz += v.nz * h;
    }
    if (recompute_normals) {
        recompute_normals_subdiv(vertices);
    }
}

inline void recompute_normals_subdiv(std::vector<VertexSubdiv>& vertices) {
    // Simple area-weighted normal recomputation
    // In production: use face-adjacency weighted averaging
    for (auto& v : vertices) {
        // Normals already set from subdivision; this is a placeholder
        // Full implementation requires index buffer traversal
    }
}

// =============================================================================
// LOD Chain Generation
// =============================================================================

struct LODLevel {
    std::vector<VertexPNT> vertices;
    std::vector<uint32_t> indices;
    float screen_coverage_threshold;
    AABB<float> bounds;
};

inline std::vector<LODLevel> generate_lod_chain(
    const std::vector<VertexPNT>& base_verts,
    const std::vector<uint32_t>& base_indices,
    int num_levels = 4, float reduction_ratio = 0.5f) {

    std::vector<LODLevel> lods;

    // LOD 0 = base mesh
    LODLevel lod0;
    lod0.vertices = base_verts;
    lod0.indices = base_indices;
    lod0.screen_coverage_threshold = 1.0f;
    // Compute bounds
    lod0.bounds.min_pt = {1e30f, 1e30f, 1e30f};
    lod0.bounds.max_pt = {-1e30f, -1e30f, -1e30f};
    for (const auto& v : base_verts) {
        lod0.bounds.min_pt.x = std::min(lod0.bounds.min_pt.x, v.px);
        lod0.bounds.min_pt.y = std::min(lod0.bounds.min_pt.y, v.py);
        lod0.bounds.min_pt.z = std::min(lod0.bounds.min_pt.z, v.pz);
        lod0.bounds.max_pt.x = std::max(lod0.bounds.max_pt.x, v.px);
        lod0.bounds.max_pt.y = std::max(lod0.bounds.max_pt.y, v.py);
        lod0.bounds.max_pt.z = std::max(lod0.bounds.max_pt.z, v.pz);
    }
    lods.push_back(lod0);

    // Generate simplified LODs via edge collapse (simplified decimation)
    for (int level = 1; level < num_levels; ++level) {
        LODLevel prev = lods.back();
        LODLevel lod;
        lod.screen_coverage_threshold = std::pow(reduction_ratio, static_cast<float>(level));

        // Simplified decimation: keep every Nth triangle
        size_t target_tris = static_cast<size_t>(prev.indices.size() / 3 * reduction_ratio);
        target_tris = std::max(target_tris, size_t(4));
        lod.vertices = prev.vertices;
        lod.indices.reserve(target_tris * 3);
        size_t step = prev.indices.size() / 3 / target_tris;
        step = std::max(step, size_t(1));
        for (size_t i = 0; i < prev.indices.size() && lod.indices.size() < target_tris * 3; i += step * 3) {
            if (i + 2 < prev.indices.size()) {
                lod.indices.push_back(prev.indices[i]);
                lod.indices.push_back(prev.indices[i+1]);
                lod.indices.push_back(prev.indices[i+2]);
            }
        }
        lod.bounds = prev.bounds;
        lods.push_back(lod);
    }
    return lods;
}

// =============================================================================
// Master Subdivide Dispatcher
// =============================================================================

inline SubdivResult subdivide(const std::vector<VertexPNT>& verts,
                              const std::vector<uint32_t>& indices,
                              Topology input_topo, SubdivScheme scheme,
                              int levels = 2) {
    switch (scheme) {
        case SubdivScheme::Loop:
            return subdivide_loop(verts, indices, levels);
        case SubdivScheme::PNTriangles: {
            // PN-Triangles don't increase vertex count; they add control points
            SubdivResult r;
            r.topology = Topology::Patches_3;
            r.subdivision_level = 0;
            r.vertices.resize(verts.size());
            for (size_t i = 0; i < verts.size(); ++i)
                r.vertices[i] = {verts[i].px,verts[i].py,verts[i].pz,
                                 verts[i].nx,verts[i].ny,verts[i].nz,
                                 verts[i].u,verts[i].v,1.0f,0.0f};
            r.indices = indices;
            return r;
        }
        default:
            return subdivide_loop(verts, indices, levels);
    }
}

inline SubdivResult subdivide_adaptive(const std::vector<VertexPNT>& verts,
                                        const std::vector<uint32_t>& indices,
                                        Topology input_topo, SubdivScheme scheme,
                                        const Vec3f& camera_pos, float fov_y,
                                        float viewport_height, float target_error,
                                        int max_levels = 4) {
    // Compute bounds
    AABB<float> bounds;
    bounds.min_pt = {1e30f,1e30f,1e30f};
    bounds.max_pt = {-1e30f,-1e30f,-1e30f};
    for (const auto& v : verts) {
        bounds.min_pt.x = std::min(bounds.min_pt.x, v.px);
        bounds.min_pt.y = std::min(bounds.min_pt.y, v.py);
        bounds.min_pt.z = std::min(bounds.min_pt.z, v.pz);
        bounds.max_pt.x = std::max(bounds.max_pt.x, v.px);
        bounds.max_pt.y = std::max(bounds.max_pt.y, v.py);
        bounds.max_pt.z = std::max(bounds.max_pt.z, v.pz);
    }

    TessFactors tf = compute_adaptive_factors(bounds, camera_pos, fov_y, viewport_height, target_error);
    int levels = std::max(0, std::min(max_levels, static_cast<int>(std::log2(tf.inside_factor))));
    return subdivide(verts, indices, input_topo, scheme, levels);
}

} // namespace gencalc::scene::tessellation
#endif // GENCALC_SCENE_TESSELLATION_HPP
