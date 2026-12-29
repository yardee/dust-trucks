#pragma once

#include <godot_cpp/variant/quaternion.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include "dt/dt_api.h"

// Godot uses the core's units and axes, so only the types change.
inline godot::Vector3 to_godot(const dt_vec3 &v) { return {v.x, v.y, v.z}; }
inline godot::Quaternion to_godot(const dt_quat &q) { return {q.x, q.y, q.z, q.w}; }
inline godot::Transform3D to_godot(const dt_pose &p) { return {godot::Basis(to_godot(p.rot)), to_godot(p.pos)}; }
inline dt_vec3 to_core(const godot::Vector3 &v) { return {v.x, v.y, v.z}; }
