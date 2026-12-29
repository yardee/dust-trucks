#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>

#include "dt_host.h"

// Lumps that a wheel leaves on the edges of its rut in mud. The soil of the core has cells of 5 cm, so without them the
// edges are as straight as the way driven. They only lie on the ground; the simulation does not know them. The multimesh
// needs colors and custom data as DtClods does, and as there a lump has no size in its first picture.
class DtRubble : public godot::MultiMeshInstance3D {
  GDCLASS(DtRubble, godot::MultiMeshInstance3D)

 public:
  void update(DtHost *host);
  int get_count() const { return static_cast<int>(lumps_.size()); }

 protected:
  static void _bind_methods();

 private:
  struct Lump {
    float x, z, radius, turn, seed, ground;
    uint8_t material;
    bool fresh = true;  // not drawn yet
  };
  float random();
  float between(float a, float b) { return a + (b - a) * random(); }
  void drop(DtHost *host, const godot::Vector3 &edge, const godot::Vector3 &across, uint8_t material, float sunk);
  void show();

  std::vector<Lump> lumps_;  // a ring once it is full
  size_t next_ = 0, looked_ = 0;
  std::array<godot::Vector3, 2> last_{};
  bool growing_ = false;  // some lumps had no size in the last picture
  double time_ = -1;
  uint32_t state_ = 0x2545f491u;
  godot::PackedFloat32Array buffer_;
};
