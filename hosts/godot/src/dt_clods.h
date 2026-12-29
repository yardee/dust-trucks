#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>

#include "dt/dt_api.h"
#include "dt_host.h"

// Draws the flying lumps of soil. The multimesh needs colors, which hold the velocity in m/s relative to the truck, and
// custom data: material, wetness 0..1 and a number 0..1 that differs between lumps.
class DtClods : public godot::MultiMeshInstance3D {
  GDCLASS(DtClods, godot::MultiMeshInstance3D)

 public:
  void update(DtHost *host);

 protected:
  static void _bind_methods();

 private:
  struct Flight {
    godot::Vector3 position, velocity;
  };

  std::vector<dt_clod> clods_;
  // The core gives neither velocities nor names. The radius stays the same from the start to the fall and hardly ever
  // repeats, so its bits tell which lump is which.
  std::unordered_map<uint32_t, Flight> flights_, before_;
  double time_ = -1;
  godot::PackedFloat32Array buffer_;
};
