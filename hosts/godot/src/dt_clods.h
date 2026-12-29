#pragma once

#include <vector>

#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>

#include "dt/dt_api.h"
#include "dt_host.h"

// Draws the flying lumps of soil. The multimesh needs custom data: material, wetness 0..1 and a number 0..1 that
// differs between lumps.
class DtClods : public godot::MultiMeshInstance3D {
  GDCLASS(DtClods, godot::MultiMeshInstance3D)

 public:
  void update(DtHost *host);

 protected:
  static void _bind_methods();

 private:
  std::vector<dt_clod> clods_;
  godot::PackedFloat32Array buffer_;
};
