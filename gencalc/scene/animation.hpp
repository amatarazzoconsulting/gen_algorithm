#pragma once
// =============================================================================
// gencalc/scene/animation.hpp — Keyframe animation, blending, IK, procedural
// Part of libgencalc_scene · gen_algo v1.4.0
// =============================================================================

#ifndef GENCALC_SCENE_ANIMATION_HPP
#define GENCALC_SCENE_ANIMATION_HPP

#include <gencalc/scene/types.hpp>
#include <vector>
#include <string>
#include <unordered_map>
#include <functional>
#include <cmath>
#include <algorithm>

namespace gencalc::scene::animation {

// =============================================================================
// Keyframe Tracks
// =============================================================================

template<typename T>
struct Keyframe {
    float time;
    T value;
    T in_tangent;
    T out_tangent;
};

template<typename T>
struct Track {
    std::string target_path;
    InterpMode interp;
    std::vector<Keyframe<T>> keyframes;

    float duration() const {
        if (keyframes.empty()) return 0.0f;
        return keyframes.back().time;
    }

    T evaluate(float time) const {
        if (keyframes.empty()) return T{};
        if (time <= keyframes.front().time) return keyframes.front().value;
        if (time >= keyframes.back().time) return keyframes.back().value;

        // Find surrounding keyframes
        size_t i = 0;
        while (i < keyframes.size() - 1 && keyframes[i + 1].time < time) ++i;

        const auto& k0 = keyframes[i];
        const auto& k1 = keyframes[i + 1];
        float t = (time - k0.time) / std::max(k1.time - k0.time, 1e-8f);

        switch (interp) {
            case InterpMode::Step: return k0.value;
            case InterpMode::Linear: {
                if constexpr (std::is_same_v<T, float>)
                    return k0.value + (k1.value - k0.value) * t;
                else if constexpr (std::is_same_v<T, Vec3f>)
                    return lerp(k0.value, k1.value, t);
                else if constexpr (std::is_same_v<T, Quatf>)
                    return quat_nlerp(k0.value, k1.value, t);
                return k0.value;
            }
            case InterpMode::Slerp: {
                if constexpr (std::is_same_v<T, Quatf>)
                    return quat_slerp(k0.value, k1.value, t);
                return k0.value;
            }
            case InterpMode::CubicSpline:
            case InterpMode::Hermite: {
                if constexpr (std::is_same_v<T, float>) {
                    // Hermite cubic
                    float t2=t*t, t3=t2*t;
                    float h00=2*t3-3*t2+1, h10=t3-2*t2+t, h01=-2*t3+3*t2, h11=t3-t2;
                    float dt = k1.time - k0.time;
                    return h00*k0.value + h10*dt*k0.out_tangent + h01*k1.value + h11*dt*k1.in_tangent;
                }
                return k0.value;
            }
        }
        return k0.value;
    }
};

using FloatTrack = Track<float>;
using Vec3Track = Track<Vec3f>;
using QuatTrack = Track<Quatf>;

// =============================================================================
// Animation Clip
// =============================================================================

struct Clip {
    std::string name;
    float duration;
    float ticks_per_second;
    std::vector<FloatTrack> float_tracks;
    std::vector<Vec3Track> vec3_tracks;
    std::vector<QuatTrack> quat_tracks;
    bool loop;
};

// =============================================================================
// Pose
// =============================================================================

struct Pose {
    std::unordered_map<std::string, Transformf> node_transforms;
    std::unordered_map<std::string, float> float_values;
};

/** Evaluate clip at given time */
inline Pose evaluate(const Clip& clip, float time) {
    Pose pose;
    float t = time;
    if (clip.loop && clip.duration > 0) {
        t = std::fmod(time, clip.duration);
        if (t < 0) t += clip.duration;
    } else {
        t = std::clamp(time, 0.0f, clip.duration);
    }

    for (const auto& track : clip.float_tracks)
        pose.float_values[track.target_path] = track.evaluate(t);

    // Apply vec3 tracks as positions
    for (const auto& track : clip.vec3_tracks) {
        auto& tf = pose.node_transforms[track.target_path];
        tf.position = track.evaluate(t);
    }

    // Apply quat tracks as rotations
    for (const auto& track : clip.quat_tracks) {
        auto& tf = pose.node_transforms[track.target_path];
        tf.rotation = track.evaluate(t);
    }

    return pose;
}

// =============================================================================
// Blending
// =============================================================================

inline Pose blend_additive(const Pose& base, const Pose& additive, float weight) {
    Pose result = base;
    for (const auto& [path, tf] : additive.node_transforms) {
        auto& rt = result.node_transforms[path];
        rt.position = rt.position + tf.position * weight;
        rt.rotation = quat_slerp(rt.rotation,
            quat_multiply(rt.rotation, tf.rotation), weight);
        rt.scale = {rt.scale.x + (tf.scale.x - 1.0f) * weight,
                    rt.scale.y + (tf.scale.y - 1.0f) * weight,
                    rt.scale.z + (tf.scale.z - 1.0f) * weight};
    }
    for (const auto& [path, val] : additive.float_values)
        result.float_values[path] += val * weight;
    return result;
}

inline Pose blend_override(const Pose& a, const Pose& b, float weight) {
    Pose result = a;
    for (const auto& [path, tf] : b.node_transforms) {
        auto& rt = result.node_transforms[path];
        rt.position = lerp(rt.position, tf.position, weight);
        rt.rotation = quat_slerp(rt.rotation, tf.rotation, weight);
        rt.scale = lerp(rt.scale, tf.scale, weight);
    }
    for (const auto& [path, val] : b.float_values) {
        auto it = result.float_values.find(path);
        float base = (it != result.float_values.end()) ? it->second : 0.0f;
        result.float_values[path] = base + (val - base) * weight;
    }
    return result;
}

// =============================================================================
// Inverse Kinematics
// =============================================================================

struct IKChain {
    std::string root_bone;
    std::string end_bone;
    int max_iterations = 20;
    float tolerance = 0.001f;
};

struct IKTarget {
    Vec3f target_position;
    Quatf target_rotation;
    float position_weight = 1.0f;
    float rotation_weight = 0.0f;
    Vec3f pole_vector;     // Elbow/knee hint
    bool use_pole = false;
};

/** CCD IK solver */
inline void solve_ik_ccd(Pose& pose, const IKChain& chain, const IKTarget& target,
                          const std::vector<std::string>& bone_chain) {
    for (int iter = 0; iter < chain.max_iterations; ++iter) {
        // Iterate from end effector toward root
        for (int i = static_cast<int>(bone_chain.size()) - 2; i >= 0; --i) {
            const std::string& bone = bone_chain[i];
            auto it = pose.node_transforms.find(bone);
            if (it == pose.node_transforms.end()) continue;

            Vec3f bone_pos = it->second.position;
            // Get end effector position
            auto end_it = pose.node_transforms.find(chain.end_bone);
            if (end_it == pose.node_transforms.end()) break;
            Vec3f end_pos = end_it->second.position;

            Vec3f to_target = target.target_position - bone_pos;
            Vec3f to_end = end_pos - bone_pos;

            float len_t = length(to_target);
            float len_e = length(to_end);
            if (len_t < 1e-6f || len_e < 1e-6f) continue;

            to_target = to_target / len_t;
            to_end = to_end / len_e;

            float angle = std::acos(std::clamp(dot(to_end, to_target), -1.0f, 1.0f));
            if (angle < chain.tolerance) continue;

            Vec3f axis = cross(to_end, to_target);
            float axis_len = length(axis);
            if (axis_len < 1e-6f) continue;
            axis = axis / axis_len;

            Quatf rot = quat_from_axis_angle(axis, angle * target.position_weight);
            it->second.rotation = quat_multiply(rot, it->second.rotation);
            it->second.rotation = quat_normalize(it->second.rotation);
        }

        // Check convergence
        auto end_it = pose.node_transforms.find(chain.end_bone);
        if (end_it != pose.node_transforms.end()) {
            float err = distance(end_it->second.position, target.target_position);
            if (err < chain.tolerance) break;
        }
    }
}

/** Two-bone analytical IK */
inline void solve_ik_two_bone(Pose& pose,
                               const std::string& upper_bone,
                               const std::string& lower_bone,
                               const std::string& end_bone,
                               const Vec3f& target,
                               const Vec3f& pole_hint) {
    auto get_pos = [&](const std::string& name) -> Vec3f {
        auto it = pose.node_transforms.find(name);
        return (it != pose.node_transforms.end()) ? it->second.position : Vec3f{0,0,0};
    };

    Vec3f root = get_pos(upper_bone);
    Vec3f mid = get_pos(lower_bone);
    Vec3f end = get_pos(end_bone);

    float upper_len = distance(root, mid);
    float lower_len = distance(mid, end);
    float total_len = upper_len + lower_len;
    float target_dist = std::min(distance(root, target), total_len * 0.9999f);

    // Law of cosines
    float cos_upper = (upper_len*upper_len + target_dist*target_dist - lower_len*lower_len)
                      / (2.0f * upper_len * target_dist);
    cos_upper = std::clamp(cos_upper, -1.0f, 1.0f);
    float upper_angle = std::acos(cos_upper);

    float cos_lower = (lower_len*lower_len + upper_len*upper_len - target_dist*target_dist)
                      / (2.0f * lower_len * upper_len);
    cos_lower = std::clamp(cos_lower, -1.0f, 1.0f);
    float lower_angle = std::acos(cos_lower);

    // Build basis from root→target direction and pole hint
    Vec3f to_target = normalize(target - root);
    Vec3f pole_dir = normalize(pole_hint - root);
    Vec3f right = normalize(cross(to_target, pole_dir));
    Vec3f up = cross(right, to_target);

    // Compute joint positions
    Vec3f new_mid = root + to_target * (upper_len * std::cos(upper_angle))
                         + up * (upper_len * std::sin(upper_angle));
    Vec3f new_end = target;

    // Update transforms
    if (auto it = pose.node_transforms.find(upper_bone); it != pose.node_transforms.end()) {
        Vec3f dir = normalize(new_mid - root);
        it->second.rotation = quat_from_axis_angle({0,1,0}, std::atan2(dir.x, dir.z));
    }
    if (auto it = pose.node_transforms.find(lower_bone); it != pose.node_transforms.end()) {
        Vec3f dir = normalize(new_end - new_mid);
        it->second.rotation = quat_from_axis_angle({0,1,0}, std::atan2(dir.x, dir.z));
    }
}

// =============================================================================
// Procedural Animation Modifiers
// =============================================================================

inline void apply_look_at(Pose& pose, const std::string& head_node,
                          const Vec3f& target, float weight = 1.0f,
                          float max_angle_deg = 90.0f) {
    auto it = pose.node_transforms.find(head_node);
    if (it == pose.node_transforms.end()) return;

    Vec3f forward = quat_rotate_vec(it->second.rotation, {0, 0, 1});
    Vec3f to_target = normalize(target - it->second.position);
    float angle = std::acos(std::clamp(dot(forward, to_target), -1.0f, 1.0f));
    float max_rad = max_angle_deg * static_cast<float>(M_PI) / 180.0f;
    if (angle > max_rad) return;

    Vec3f axis = cross(forward, to_target);
    float alen = length(axis);
    if (alen < 1e-6f) return;
    axis = axis / alen;

    Quatf look_rot = quat_from_axis_angle(axis, angle * weight);
    it->second.rotation = quat_multiply(look_rot, it->second.rotation);
    it->second.rotation = quat_normalize(it->second.rotation);
}

inline void apply_breathing(Pose& pose, const std::string& spine_node,
                            float rate_hz, float amplitude, float time) {
    auto it = pose.node_transforms.find(spine_node);
    if (it == pose.node_transforms.end()) return;

    float breath = std::sin(time * rate_hz * 2.0f * static_cast<float>(M_PI)) * amplitude;
    it->second.position.y += breath;
    it->second.scale = {1.0f + breath * 0.5f, 1.0f + breath, 1.0f + breath * 0.3f};
}

} // namespace gencalc::scene::animation
#endif // GENCALC_SCENE_ANIMATION_HPP
