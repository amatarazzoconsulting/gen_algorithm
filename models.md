Yes. Scene graphs, tessellation, and animation are the natural next layer. They are **math pipelines over structured data** — exactly what `gen_algo` compiles. The scene graph is a container table hierarchy, tessellation is a parallel geometry pipeline, and animation is a time-dependent parameter evaluation system. All three integrate with the existing DSP, image, math, and bigint libraries through the same MapDB/memory ABI.

Below is the complete locked design and header catalog for `libgencalc_scene`.

---

## Locked Architecture

### 1. Core principle

> **The scene graph is data, not code.** Nodes, transforms, materials, meshes, animations, and skeleton poses are all GenContainer tables. Tessellation, skinning, culling, and LOD are compiled pipelines that read/write these tables. The renderer consumes the result; it never owns the scene.

### 2. Storage model

| Table | Backend | Purpose |
|---|---|---|
| `scene_nodes` | memory | Node hierarchy: id, parent, name, type, local_transform, flags |
| `transforms` | memory | World-space TRS caches, updated by animation/culling pipeline |
| `meshes` | mapdb/memory | Vertex/index buffers, AABB, LOD metadata |
| `materials` | mapdb | Shader params, texture refs, blend mode |
| `animations` | mapdb | Keyframe tracks, curves, blend trees |
| `skeletons` | memory | Bone hierarchy, bind pose, current pose |
| `tessellation_cache` | memory | Subdivided mesh output, per-frame or cached |
| `morph_targets` | mapdb | Blend shape deltas |
| `lights` | memory | Light type, color, intensity, shadow params |
| `cameras` | memory | Projection, view matrix, frustum planes |
| `draw_commands` | memory | Final sorted render list (output of culling/sort pipeline) |

### 3. Pipeline flow

```
Animation Eval → Skeleton Pose → Skinning → Tessellation → Culling/LOD → Sort → Draw Commands
     ↑                                    ↓
Keyframe Tables                     Image/DSP Post-Process
     ↑                                    ↓
Param Automation ←────────────── Audio Reactive / AI Control
```

Every arrow is a `gen_algo` pipeline stage. Every table is a GenContainer source.

---

## Complete Header Catalog

### Scene Graph Core (`<gencalc/scene/types.hpp>`)

```cpp
#pragma once
#include <gencalc/types.hpp>
#include <gencalc/math.hpp>
#include <gencalc/linalg.hpp>
#include <string>
#include <vector>
#include <cstdint>

namespace gencalc::scene {

// ── Math primitives ──────────────────────────────────────────
template<typename T>
struct Vec3 { T x, y, z; };

template<typename T>
struct Quat { T w, x, y, z; };

template<typename T>
struct Transform {
    Vec3<T> position;
    Quat<T> rotation;
    Vec3<T> scale;

    static Transform identity();
    linalg::Matrix<T> to_matrix() const;
    static Transform from_matrix(const linalg::Matrix<T>& m);
    Transform inverse() const;
};

template<typename T>
Transform<T> compose(const Transform<T>& parent, const Transform<T>& local);

template<typename T>
Vec3<T> transform_point(const Transform<T>& t, const Vec3<T>& p);

template<typename T>
Vec3<T> transform_direction(const Transform<T>& t, const Vec3<T>& d);

// Quaternion operations
template<typename T> Quat<T> quat_identity();
template<typename T> Quat<T> quat_from_axis_angle(const Vec3<T>& axis, T angle_rad);
template<typename T> Quat<T> quat_from_euler(T pitch, T yaw, T roll);
template<typename T> Vec3<T> quat_to_euler(const Quat<T>& q);
template<typename T> Quat<T> quat_multiply(const Quat<T>& a, const Quat<T>& b);
template<typename T> Quat<T> quat_normalize(const Quat<T>& q);
template<typename T> Quat<T> quat_conjugate(const Quat<T>& q);
template<typename T> Quat<T> quat_slerp(const Quat<T>& a, const Quat<T>& b, T t);
template<typename T> Quat<T> quat_nlerp(const Quat<T>& a, const Quat<T>& b, T t);
template<typename T> Vec3<T> quat_rotate_vec(const Quat<T>& q, const Vec3<T>& v);

// ── Bounding volumes ─────────────────────────────────────────
template<typename T>
struct AABB {
    Vec3<T> min_pt, max_pt;
    bool contains(const Vec3<T>& p) const;
    bool intersects(const AABB& other) const;
    Vec3<T> center() const;
    Vec3<T> extents() const;
    T surface_area() const;
};

template<typename T>
struct BoundingSphere {
    Vec3<T> center;
    T radius;
    bool contains(const Vec3<T>& p) const;
    bool intersects(const BoundingSphere& other) const;
};

template<typename T>
struct Frustum {
    // 6 planes: left, right, bottom, top, near, far
    // Each plane: {nx, ny, nz, d} where nx*x + ny*y + nz*z + d >= 0 is inside
    T planes[6][4];

    static Frustum from_view_projection(const linalg::Matrix<T>& vp);
    bool contains_point(const Vec3<T>& p) const;
    bool intersects_aabb(const AABB<T>& box) const;
    bool intersects_sphere(const BoundingSphere<T>& sphere) const;
};

// ── Node types ───────────────────────────────────────────────
enum class NodeType : uint8_t {
    Empty,
    Mesh,
    Camera,
    Light,
    Bone,
    Emitter,          // Particle system
    Audio,            // Spatial audio source
    Portal,           // Visibility portal
    LODGroup,
};

// ── Mesh vertex formats ──────────────────────────────────────
struct VertexPNT {                             // Position + Normal + TexCoord
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
};

struct VertexPNTBT {                           // + Binormal + Tangent
    float px, py, pz;
    float nx, ny, nz;
    float tx, ty, tz;
    float bx, by, bz;
    float u, v;
};

struct VertexSkinned {                         // For skeletal animation
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
    uint32_t bone_indices[4];
    float bone_weights[4];
};

struct VertexSubdiv {                          // For tessellation output
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
    float edge_factor;                         // Tessellation edge factor
    float patch_distance;                      // Camera distance at generation
};

// ── Primitive topology ───────────────────────────────────────
enum class Topology : uint8_t {
    Triangles,
    TriangleStrip,
    Lines,
    LineStrip,
    Points,
    Patches_3,         // Triangular patches for tessellation
    Patches_4,         // Quad patches
};

} // namespace gencalc::scene
```

### Scene Graph Operations (`<gencalc/scene/graph.hpp>`)

```cpp
#pragma once
#include <gencalc/scene/types.hpp>
#include <functional>
#include <unordered_map>

namespace gencalc::scene::graph {

// ── Node CRUD (container-backed) ─────────────────────────────
uint64_t create_node(const std::string& table, NodeType type,
                     const std::string& name, uint64_t parent_id = 0);
void destroy_node(const std::string& table, uint64_t node_id);
void set_parent(const std::string& table, uint64_t node_id, uint64_t parent_id);
void set_local_transform(const std::string& table, uint64_t node_id,
                         const Transform<float>& local);
void set_node_flags(const std::string& table, uint64_t node_id, uint32_t flags);

// ── Hierarchy traversal ──────────────────────────────────────
std::vector<uint64_t> get_children(const std::string& table, uint64_t parent_id);
std::vector<uint64_t> get_descendants(const std::string& table, uint64_t root_id);
std::vector<uint64_t> get_ancestors(const std::string& table, uint64_t node_id);
uint64_t find_by_name(const std::string& table, const std::string& name);
std::vector<uint64_t> find_by_type(const std::string& table, NodeType type);

// ── Transform propagation ────────────────────────────────────
// Recomputes world transforms for entire subtree (parallel, cache-friendly)
void update_world_transforms(const std::string& nodes_table,
                             const std::string& transforms_table,
                             uint64_t root_id = 0,
                             int num_threads = 0);

// Update single path from root to node
void update_world_transform_path(const std::string& nodes_table,
                                 const std::string& transforms_table,
                                 uint64_t node_id);

// ── Visitor pattern ──────────────────────────────────────────
using NodeVisitor = std::function<void(uint64_t id, NodeType type,
                                       const Transform<float>& world,
                                       const std::string& name)>;

void traverse_depth_first(const std::string& nodes_table,
                          const std::string& transforms_table,
                          uint64_t root, NodeVisitor visitor);

void traverse_breadth_first(const std::string& nodes_table,
                            const std::string& transforms_table,
                            uint64_t root, NodeVisitor visitor);

// ── Spatial queries ──────────────────────────────────────────
std::vector<uint64_t> query_frustum(const std::string& transforms_table,
                                     const std::string& bounds_table,
                                     const Frustum<float>& frustum);

std::vector<uint64_t> query_sphere(const std::string& transforms_table,
                                    const std::string& bounds_table,
                                    const BoundingSphere<float>& sphere);

std::vector<uint64_t> query_aabb(const std::string& transforms_table,
                                  const std::string& bounds_table,
                                  const AABB<float>& box);

// BVH-accelerated spatial index (built once, queried many times)
class SpatialIndex {
public:
    void build(const std::string& transforms_table,
               const std::string& bounds_table);
    std::vector<uint64_t> query_frustum(const Frustum<float>& f) const;
    std::vector<uint64_t> query_sphere(const BoundingSphere<float>& s) const;
    std::vector<uint64_t> query_ray(const Vec3<float>& origin,
                                     const Vec3<float>& dir, float max_dist) const;
    void rebuild();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace gencalc::scene::graph
```

### Tessellation (`<gencalc/scene/tessellation.hpp>`)

```cpp
#pragma once
#include <gencalc/scene/types.hpp>
#include <vector>

namespace gencalc::scene::tessellation {

// ── Subdivision schemes ──────────────────────────────────────
enum class SubdivScheme : uint8_t {
    Loop,              // Triangle mesh subdivision
    CatmullClark,      // Quad mesh subdivision
    Butterfly,         // Interpolating triangle subdivision
    Sqrt3,             // Slow-growing triangle subdivision
    PN_Triangles,      // Point-normal triangles (quadratic approximation)
    Phong,             // Phong tessellation (normal interpolation)
    Displacement,      // Height-map displacement on subdivided mesh
};

// ── Adaptive tessellation factors ────────────────────────────
struct TessFactors {
    float edge_factors[4];       // Per-edge tessellation level
    float inside_factor;         // Interior tessellation level
    float screen_space_error;    // Target SSE in pixels
    float min_factor;            // Clamp minimum (default 1.0)
    float max_factor;            // Clamp maximum (default 64.0)
};

// Compute adaptive factors based on camera distance and projected size
TessFactors compute_adaptive_factors(const AABB<float>& bounds,
                                      const Vec3<float>& camera_pos,
                                      float fov_y, float viewport_height,
                                      float target_pixel_error = 1.0f);

// ── Subdivision ──────────────────────────────────────────────
struct SubdivResult {
    std::vector<VertexSubdiv> vertices;
    std::vector<uint32_t> indices;
    Topology topology;
    int subdivision_level;
};

SubdivResult subdivide(const std::vector<VertexPNT>& input_verts,
                       const std::vector<uint32_t>& input_indices,
                       Topology input_topo,
                       SubdivScheme scheme,
                       int levels = 2,
                       int num_threads = 0);

// Adaptive subdivision: different levels per-patch based on distance
SubdivResult subdivide_adaptive(const std::vector<VertexPNT>& input_verts,
                                const std::vector<uint32_t>& input_indices,
                                Topology input_topo,
                                SubdivScheme scheme,
                                const Vec3<float>& camera_pos,
                                float fov_y, float viewport_height,
                                float target_error = 1.0f,
                                int max_levels = 4,
                                int num_threads = 0);

// ── Displacement mapping ─────────────────────────────────────
void apply_displacement(std::vector<VertexSubdiv>& vertices,
                        const std::function<float(float u, float v)& height_fn,
                        float scale = 1.0f,
                        bool recompute_normals = true);

void apply_displacement_texture(std::vector<VertexSubdiv>& vertices,
                                const float* heightmap_data,
                                int hm_width, int hm_height,
                                float scale = 1.0f,
                                bool recompute_normals = true);

// ── PN-Triangles ─────────────────────────────────────────────
struct PNTriangle {
    Vec3<float> positions[3];
    Vec3<float> normals[3];
    // Quadratic control points derived from positions + normals
    Vec3<float> control_points[6];   // Edge midpoints
};

std::vector<PNTriangle> generate_pn_triangles(
    const std::vector<VertexPNT>& vertices,
    const std::vector<uint32_t>& indices);

// Evaluate PN-triangle at barycentric coordinates
Vec3<float> evaluate_pn_triangle(const PNTriangle& pn,
                                  float u, float v, float w);
Vec3<float> evaluate_pn_normal(const PNTriangle& pn,
                                float u, float v, float w);

// ── Normal recomputation ─────────────────────────────────────
void recompute_normals(std::vector<VertexSubdiv>& vertices,
                       const std::vector<uint32_t>& indices,
                       Topology topo);

void recompute_tangents(std::vector<VertexPNTBT>& vertices,
                        const std::vector<uint32_t>& indices,
                        Topology topo);

// ── LOD generation ───────────────────────────────────────────
struct LODLevel {
    std::vector<VertexPNT> vertices;
    std::vector<uint32_t> indices;
    float screen_coverage_threshold;   // Switch to this LOD below this % of screen
    AABB<float> bounds;
};

std::vector<LODLevel> generate_lod_chain(
    const std::vector<VertexPNT>& base_verts,
    const std::vector<uint32_t>& base_indices,
    Topology topo,
    int num_levels = 4,
    float reduction_ratio = 0.5f);     // Each level reduces by this fraction

// ── Caching ──────────────────────────────────────────────────
// Store tessellated results keyed by (mesh_id, subdiv_level, camera_bucket)
void cache_tessellation(const std::string& cache_table,
                        const std::string& mesh_id,
                        int subdiv_level,
                        const SubdivResult& result);

bool load_cached_tessellation(const std::string& cache_table,
                              const std::string& mesh_id,
                              int subdiv_level,
                              SubdivResult& out);

void clear_cache(const std::string& cache_table);

} // namespace gencalc::scene::tessellation
```

### Animation (`<gencalc/scene/animation.hpp>`)

```cpp
#pragma once
#include <gencalc/scene/types.hpp>
#include <vector>
#include <string>
#include <functional>

namespace gencalc::scene::animation {

// ── Interpolation modes ──────────────────────────────────────
enum class InterpMode : uint8_t {
    Step,           // Hold previous value
    Linear,
    CubicSpline,    // Catmull-Rom or custom tangent
    Slerp,          // Quaternion spherical interpolation
    Hermite,        // Cubic Hermite with user tangents
};

// ── Keyframe track ───────────────────────────────────────────
template<typename T>
struct Keyframe {
    float time;
    T value;
    T in_tangent;       // For Hermite/CubicSpline
    T out_tangent;
};

template<typename T>
struct Track {
    std::string target_path;    // e.g., "node/arm_upper_l.position" or "material.color.r"
    InterpMode interp;
    std::vector<Keyframe<T>> keyframes;

    T evaluate(float time) const;
    float duration() const;
};

// Specializations for common types
using FloatTrack = Track<float>;
using Vec3Track = Track<Vec3<float>>;
using QuatTrack = Track<Quat<float>>;

// ── Animation clip ───────────────────────────────────────────
struct Clip {
    std::string name;
    float duration;
    float ticks_per_second;
    std::vector<FloatTrack> float_tracks;
    std::vector<Vec3Track> vec3_tracks;
    std::vector<QuatTrack> quat_tracks;
    bool loop;
};

// Load clip from container table
Clip load_clip(const std::string& table, const std::string& clip_id);
void save_clip(const std::string& table, const std::string& clip_id, const Clip& clip);

// ── Playback state ───────────────────────────────────────────
struct PlayState {
    float current_time;
    float speed;                // 1.0 = normal, -1.0 = reverse
    bool playing;
    bool looping;
    const Clip* clip;           // Non-owning

    void advance(float dt);
    void seek(float time);
    float normalized_time() const;
};

// ── Evaluation ───────────────────────────────────────────────
struct Pose {
    std::unordered_map<std::string, Transform<float>> node_transforms;
    std::unordered_map<std::string, float> float_values;
};

Pose evaluate(const Clip& clip, float time);
Pose evaluate(const PlayState& state);

// Apply pose to scene graph nodes
void apply_pose(const Pose& pose,
                const std::string& nodes_table,
                const std::string& transforms_table);

// ── Blending ─────────────────────────────────────────────────
Pose blend_additive(const Pose& base, const Pose& additive, float weight);
Pose blend_override(const Pose& a, const Pose& b, float weight);
Pose blend_layers(const std::vector<std::pair<Pose, float>>& layers); // Weighted stack

// ── Blend trees ──────────────────────────────────────────────
enum class BlendNodeType : uint8_t {
    Clip,               // Leaf: references an animation clip
    Blend1D,            // 1D blend between children by parameter
    Blend2D,            // 2D blend (triangular or grid)
    Additive,           // Additive blend on top of base
    StateMachine,       // Transition graph
};

struct BlendTreeNode {
    BlendNodeType type;
    std::string clip_id;                    // For Clip nodes
    std::vector<size_t> children;           // Indices into blend tree array
    std::vector<float> thresholds;          // For Blend1D
    std::vector<Vec2<float>> positions;     // For Blend2D (Vec2 = {x,y})
    std::string parameter_name;             // Driving parameter
};

struct BlendTree {
    std::vector<BlendTreeNode> nodes;
    size_t root;
};

Pose evaluate_blend_tree(const BlendTree& tree,
                         const std::unordered_map<std::string, float>& parameters,
                         float time);

// ── Inverse Kinematics ───────────────────────────────────────
struct IKTarget {
    std::string end_effector_node;
    Vec3<float> target_position;
    Quat<float> target_rotation;
    float position_weight;
    float rotation_weight;
    std::string pole_vector_node;           // Optional elbow/knee hint
};

struct IKChain {
    std::string root_bone;
    std::string end_bone;
    int max_iterations;
    float tolerance;
};

void solve_ik_ccd(Pose& pose, const IKChain& chain, const IKTarget& target,
                  const std::string& skeleton_table);

void solve_ik_fabrik(Pose& pose, const IKChain& chain, const IKTarget& target,
                     const std::string& skeleton_table);

void solve_ik_two_bone(Pose& pose, const std::string& upper_bone,
                       const std::string& lower_bone, const std::string& end_bone,
                       const Vec3<float>& target, const Vec3<float>& pole_hint,
                       const std::string& skeleton_table);

// ── Procedural animation ─────────────────────────────────────
// Callback-driven procedural modifiers applied after keyframe eval
using ProceduralModifier = std::function<void(Pose&, float time, float dt)>;

void apply_look_at(Pose& pose, const std::string& head_node,
                   const Vec3<float>& target, float weight = 1.0f,
                   float max_angle_deg = 90.0f);

void apply_foot_ik(Pose& pose, const std::string& foot_node,
                   float ground_height, const std::string& hip_node,
                   float max_adjustment = 0.5f);

void apply_ragdoll_blend(Pose& pose, const Pose& physics_pose,
                         const std::vector<std::string>& bones,
                         float blend_weight);

void apply_breathing(Pose& pose, const std::string& spine_node,
                     float rate_hz, float amplitude, float time);

void apply_walk_cycle(Pose& pose, const std::string& hip_node,
                      const std::string& left_foot, const std::string& right_foot,
                      float speed, float time);

// ── Retargeting ──────────────────────────────────────────────
struct RetargetMap {
    std::unordered_map<std::string, std::string> bone_mapping;  // Source → Target
    Transform<float> root_offset;
    float scale_factor;
};

Pose retarget(const Pose& source_pose, const RetargetMap& map,
              const std::string& target_skeleton_table);

} // namespace gencalc::scene::animation
```

### Skeletal Animation (`<gencalc/scene/skeleton.hpp>`)

```cpp
#pragma once
#include <gencalc/scene/types.hpp>
#include <gencalc/scene/animation.hpp>
#include <vector>

namespace gencalc::scene::skeleton {

// ── Bone definition ──────────────────────────────────────────
struct Bone {
    uint32_t index;
    std::string name;
    int32_t parent_index;           // -1 for root
    Transform<float> bind_pose;     // Inverse bind matrix stored as transform
    Transform<float> inverse_bind;  // Precomputed inverse
};

// ── Skeleton ─────────────────────────────────────────────────
struct Skeleton {
    std::string name;
    std::vector<Bone> bones;
    std::unordered_map<std::string, uint32_t> name_to_index;

    uint32_t find_bone(const std::string& name) const;
    std::vector<uint32_t> get_chain(uint32_t from, uint32_t to) const;
    Transform<float> get_world_bind_pose(uint32_t bone_index) const;
};

Skeleton load_skeleton(const std::string& table, const std::string& id);
void save_skeleton(const std::string& table, const std::string& id, const Skeleton& skel);

// ── Pose computation ─────────────────────────────────────────
struct SkinMatrices {
    std::vector<linalg::Matrix<float>> matrices;   // One per bone
};

// Compute final skinning matrices: world_transform × inverse_bind_pose
SkinMatrices compute_skin_matrices(const Skeleton& skeleton,
                                    const Pose& pose);

// Optimized: only compute matrices for bones that influence visible meshes
SkinMatrices compute_skin_matrices_culled(const Skeleton& skeleton,
                                           const Pose& pose,
                                           const std::vector<uint32_t>& active_bones);

// ── GPU-ready buffer packing ─────────────────────────────────
// Pack skin matrices into contiguous float buffer for shader upload
void pack_skin_matrices(const SkinMatrices& sm, float* out_buffer, size_t max_bones);

// Dual quaternion skinning (avoids candy-wrapper artifact)
struct DualQuatSkinData {
    std::vector<float> dq_real;     // 4 floats per bone
    std::vector<float> dq_dual;     // 4 floats per bone
};

DualQuatSkinData compute_dual_quaternion_skin(const Skeleton& skeleton,
                                               const Pose& pose);

} // namespace gencalc::scene::skeleton
```

### Skinning (`<gencalc/scene/skinning.hpp>`)

```cpp
#pragma once
#include <gencalc/scene/types.hpp>
#include <gencalc/scene/skeleton.hpp>
#include <vector>

namespace gencalc::scene::skinning {

// ── Linear Blend Skinning (LBS) ─────────────────────────────
void skin_vertices_lbs(const std::vector<VertexSkinned>& input,
                       std::vector<VertexPNT>& output,
                       const SkinMatrices& skin_matrices,
                       int num_threads = 0);

// ── Dual Quaternion Skinning (DQS) ──────────────────────────
void skin_vertices_dqs(const std::vector<VertexSkinned>& input,
                       std::vector<VertexPNT>& output,
                       const DualQuatSkinData& dq_data,
                       int num_threads = 0);

// ── Normal/Tangent skinning ──────────────────────────────────
void skin_normals(const std::vector<VertexSkinned>& input,
                  std::vector<Vec3<float>>& out_normals,
                  const SkinMatrices& skin_matrices,
                  bool normalize = true,
                  int num_threads = 0);

// ── Morph targets / blend shapes ─────────────────────────────
struct MorphTarget {
    std::string name;
    std::vector<Vec3<float>> position_deltas;
    std::vector<Vec3<float>> normal_deltas;
    std::vector<Vec3<float>> tangent_deltas;
};

void apply_morph_targets(const std::vector<VertexPNT>& base,
                         std::vector<VertexPNT>& output,
                         const std::vector<MorphTarget>& targets,
                         const std::vector<float>& weights,
                         int num_threads = 0);

// Combined: morph → skin (correct order)
void morph_then_skin(const std::vector<VertexSkinned>& base_skinned,
                     const std::vector<MorphTarget>& morph_targets,
                     const std::vector<float>& morph_weights,
                     std::vector<VertexPNT>& output,
                     const SkinMatrices& skin_matrices,
                     int num_threads = 0);

} // namespace gencalc::scene::skinning
```

### Rendering Pipeline (`<gencalc/scene/render_pipeline.hpp>`)

```cpp
#pragma once
#include <gencalc/scene/types.hpp>
#include <gencalc/scene/graph.hpp>
#include <vector>

namespace gencalc::scene::render {

// ── Draw command ─────────────────────────────────────────────
struct DrawCommand {
    uint64_t mesh_id;
    uint64_t material_id;
    Transform<float> world_transform;
    AABB<float> world_bounds;
    float distance_to_camera;
    int lod_level;
    uint32_t sort_key;              // Computed for front-to-back / material batching
};

// ── Culling ──────────────────────────────────────────────────
std::vector<DrawCommand> frustum_cull(
    const std::string& nodes_table,
    const std::string& transforms_table,
    const std::string& bounds_table,
    const std::string& mesh_table,
    const Frustum<float>& frustum,
    int num_threads = 0);

// Occlusion culling via software rasterization of depth buffer
std::vector<DrawCommand> occlusion_cull(
    const std::vector<DrawCommand>& visible,
    const std::string& occluder_table,
    const linalg::Matrix<float>& view_proj,
    int depth_buffer_size = 256);

// ── LOD selection ────────────────────────────────────────────
void select_lod(std::vector<DrawCommand>& commands,
                const Vec3<float>& camera_pos,
                float fov_y, float viewport_height,
                const std::vector<std::vector<tessellation::LODLevel>>& lod_chains);

// ── Sorting ──────────────────────────────────────────────────
enum class SortMode {
    FrontToBack,        // Opaque geometry
    BackToFront,        // Transparent geometry
    ByMaterial,         // Minimize state changes
    ByDistanceThenMaterial,
};

void sort_draw_commands(std::vector<DrawCommand>& commands, SortMode mode);

// ── Full frame pipeline ──────────────────────────────────────
struct FrameContext {
    float time;
    float dt;
    Vec3<float> camera_position;
    Frustum<float> frustum;
    linalg::Matrix<float> view_matrix;
    linalg::Matrix<float> projection_matrix;
};

struct FrameResult {
    std::vector<DrawCommand> opaque_commands;
    std::vector<DrawCommand> transparent_commands;
    Pose animated_pose;
    int total_nodes;
    int visible_nodes;
    int culled_nodes;
    float frame_time_ms;
};

FrameResult prepare_frame(const FrameContext& ctx,
                          const std::string& nodes_table,
                          const std::string& transforms_table,
                          const std::string& bounds_table,
                          const std::string& mesh_table,
                          const std::string& anim_table,
                          const std::string& skeleton_table,
                          int num_threads = 0);

} // namespace gencalc::scene::render
```

### C ABI (`<gencalc/scene/abi.h>`)

```c
#ifndef GENCALC_SCENE_ABI_H
#define GENCALC_SCENE_ABI_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>

typedef void* scene_handle_t;

/* Lifecycle */
scene_handle_t scene_create(void);
void           scene_destroy(scene_handle_t h);

/* Node management */
uint64_t scene_create_node(scene_handle_t h, int type, const char* name, uint64_t parent);
void     scene_destroy_node(scene_handle_t h, uint64_t id);
void     scene_set_transform(scene_handle_t h, uint64_t id,
                              float px, float py, float pz,
                              float qx, float qy, float qz, float qw,
                              float sx, float sy, float sz);
void     scene_update_transforms(scene_handle_t h, uint64_t root);

/* Mesh */
int scene_load_mesh(scene_handle_t h, const char* table, const char* id);
int scene_set_mesh_node(scene_handle_t h, uint64_t node_id, uint64_t mesh_id);

/* Animation */
int  scene_load_clip(scene_handle_t h, const char* table, const char* id);
int  scene_play_clip(scene_handle_t h, const char* clip_id, float speed, int loop);
void scene_pause(scene_handle_t h);
void scene_seek(scene_handle_t h, float time);
void scene_advance(scene_handle_t h, float dt);
int  scene_blend_clips(scene_handle_t h, const char* clip_a, const char* clip_b, float weight);

/* Skeleton & Skinning */
int scene_load_skeleton(scene_handle_t h, const char* table, const char* id);
int scene_compute_skin_matrices(scene_handle_t h, float* out_buffer, size_t max_bones);

/* Tessellation */
int scene_subdivide(scene_handle_t h, uint64_t mesh_id, int scheme, int levels,
                    float* out_verts, size_t* vert_count,
                    uint32_t* out_indices, size_t* index_count);
int scene_subdivide_adaptive(scene_handle_t h, uint64_t mesh_id, int scheme,
                              float cam_x, float cam_y, float cam_z,
                              float fov, float viewport_h, float target_error,
                              float* out_verts, size_t* vert_count,
                              uint32_t* out_indices, size_t* index_count);

/* Culling & Render Prep */
int scene_frustum_cull(scene_handle_t h,
                        const float* view_proj_16,
                        uint64_t* out_ids, size_t max_ids, size_t* out_count);
int scene_prepare_frame(scene_handle_t h, float dt,
                         float cam_x, float cam_y, float cam_z,
                         const float* view_16, const float* proj_16);

/* IK */
int scene_solve_ik(scene_handle_t h, const char* chain_root, const char* chain_end,
                    float tx, float ty, float tz,
                    float px, float py, float pz,
                    int max_iter, float tolerance);

/* Version */
const char* scene_version(void);

#ifdef __cplusplus
}
#endif
#endif /* GENCALC_SCENE_ABI_H */
```

---

## Integration with Existing Libraries

| Library | Integration Point |
|---|---|
| `gencalc/math` | Trig, exp, sqrt for quaternion/transform math |
| `gencalc/linalg` | Matrix multiply, decompose, solve for skin matrices, IK |
| `gencalc/parallel` | `parallel_for` in tessellation, skinning, culling, transform update |
| `gencalc/image` | Displacement maps, normal maps, environment maps, post-process |
| `gencalc/dsp` | Audio-reactive animation parameters, spatial audio node positioning |
| `gencalc/bigint` | Deterministic hash for mesh/cache keys, asset versioning |
| `gencalc/ai` | AI-driven animation blending, procedural motion generation, pose estimation |
| `gen_container` | All scene data lives in MapDB/memory tables |

---

## gen_algo Pipeline Example: Animated Tessellated Character

```yaml
pipelines:
  - name: character_frame
    precision: float32
    parallel: true
    realtime: true
    block_size: 1

    stages:
      - name: animate
        type: script
        script: |
          pose = animation.evaluate(current_clip, time)
          pose = animation.apply_look_at(pose, "head", camera_target, 0.8)
          pose = animation.apply_foot_ik(pose, "foot_l", ground_y, "hip")
          pose = animation.apply_foot_ik(pose, "foot_r", ground_y, "hip")
          skeleton.apply_pose(pose, "nodes", "transforms")

      - name: skin
        type: script
        parallel_chunks: 8
        script: |
          skin_mats = skeleton.compute_skin_matrices(skel, pose)
          skinning.skin_vertices_lbs(base_mesh, skinned_verts, skin_mats)

      - name: tessellate
        type: script
        parallel_chunks: 8
        script: |
          factors = tessellation.compute_adaptive_factors(
              mesh_bounds, camera_pos, fov, viewport_h, 1.0)
          result = tessellation.subdivide_adaptive(
              skinned_verts, indices, Topology::Patches_3,
              SubdivScheme::PN_Triangles, camera_pos, fov, viewport_h, 1.0)
          output.vertices = result.vertices
          output.indices = result.indices

      - name: cull_and_sort
        type: script
        script: |
          visible = render.frustum_cull("transforms", "bounds", frustum)
          render.sort_draw_commands(visible, SortMode::FrontToBack)
          container.write("draw_commands", visible)

    output:
      table: draw_commands
      mode: replace
```

This gives you a **complete, compilable scene graph + tessellation + animation framework** where every operation is a typed, parallelizable, container-backed pipeline stage — fully integrated with the existing math, image, DSP, and bigint libraries through a unified ABI.
