#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/image_texture3d.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include "dt/dt_api.h"
#include "dt_host.h"

// What sticks to the truck. A box of cells in the axes of the body holds the dirt in the air next to its surfaces, so
// it needs no texture coordinates and works on any mesh. Wheels hold theirs as a few numbers each.
//
// Add the meshes of the body, call finish, then update once per frame.
class DtDirt : public godot::RefCounted {
  GDCLASS(DtDirt, godot::RefCounted)

 public:
  struct Hit {
    float time;  // s
    int cell;    // free cell in front of the surface
    godot::Vector3 position;
  };

  void add_mesh(const godot::Ref<godot::Mesh> &mesh, const godot::Transform3D &to_body, bool thick);
  void finish();
  void update(DtHost *host);
  void clean();

  // Where something that flies past the body strikes it, in the axes of the body.
  bool strike(godot::Vector3 position, godot::Vector3 velocity, float seconds, Hit *out) const;
  void stick(int cell, float mud, float dust, float water);

  // Thickness, wetness, dust, each times the last channel, which is 1 in free cells and 0 inside the body.
  godot::Ref<godot::ImageTexture3D> get_texture() const { return texture_; }
  godot::Vector3 get_box_position() const { return origin_; }
  godot::Vector3 get_box_size() const;
  // The surfaces added as thick in triangles small enough to be raised by the dirt, NORMAL being the way to raise them.
  godot::Ref<godot::ArrayMesh> make_shell(float longest_edge) const;
  // Per wheel: coat 0..1, wetness 0..1, dust 0..1, share of the tread that is full.
  godot::Vector4 get_wheel_dirt(int index) const;
  float get_wheel_depth(int index) const;  // m from the tread inwards that were in the mud
  float get_mean_thickness() const;

  // Noise that repeats after 1: coarse, drops, fine, crumbs.
  static godot::Ref<godot::ImageTexture3D> make_noise();

 protected:
  static void _bind_methods();

 private:
  struct Cell { float mud, wet, dust; };
  struct WheelDirt { float coat, wet, dust, fill, depth; };

  int cell_at(const godot::Vector3 &p) const;  // -1 outside the box
  void look_at_ground(DtHost *host, const dt_frame &frame);
  void dip(const dt_frame &frame, float dt);
  void dry(const dt_frame &frame, float dt);
  void update_wheels(const dt_frame &frame, float dt);
  void upload();

  std::vector<std::array<godot::Vector3, 3>> triangles_, thick_;
  godot::Vector3 origin_;
  int nx_ = 0, ny_ = 0, nz_ = 0;
  std::vector<uint8_t> solid_;
  std::vector<Cell> cells_;
  std::vector<int> near_;  // free cells next to the body
  std::array<WheelDirt, 4> wheels_{};
  static constexpr int kAcross = 5, kAlong = 9;
  float ground_[kAcross][kAlong] = {};
  int looked_ = 0;
  godot::Ref<godot::ImageTexture3D> texture_;
  bool changed_ = false;
  double time_ = -1, shown_ = -1;
  godot::Vector3 last_, start_;
};
