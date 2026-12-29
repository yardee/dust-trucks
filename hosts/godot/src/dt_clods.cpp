#include "dt_clods.h"

#include <algorithm>
#include <cmath>

#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/core/class_db.hpp>

#include "convert.h"

using namespace godot;

void DtClods::update(DtHost *host) {
  const Ref<MultiMesh> mesh = get_multimesh();
  ERR_FAIL_COND(host == nullptr || mesh.is_null() || !mesh->is_using_custom_data());
  constexpr int kFloats = 16;
  const int room = mesh->get_instance_count();
  clods_.resize(static_cast<size_t>(room));
  buffer_.resize(room * kFloats);

  const int count = dt_get_clods(host->sim(), clods_.data(), room);
  mesh->set_visible_instance_count(count);
  if (count == 0) return;

  float *to = buffer_.ptrw();
  AABB box(to_godot(clods_[0].pos), Vector3());
  for (int i = 0; i < count; ++i, to += kFloats) {
    const dt_clod &clod = clods_[static_cast<size_t>(i)];
    const Basis b = Basis(to_godot(clod.rot)).scaled_local(Vector3(clod.radius, clod.radius, clod.radius));
    for (int row = 0; row < 3; ++row) {
      for (int column = 0; column < 3; ++column) to[4 * row + column] = b[row][column];
    }
    to[3] = clod.pos.x;
    to[7] = clod.pos.y;
    to[11] = clod.pos.z;
    to[12] = clod.material;
    to[13] = clod.wetness / 255.0f;
    const float spread = clod.radius * 7919;
    to[14] = spread - std::floor(spread);
    to[15] = 0;
    box.expand_to(to_godot(clod.pos));
  }
  mesh->set_buffer(buffer_);
  // Shadows are only as fine as the box around everything that casts them is small.
  set_custom_aabb(box.grow(0.3f));
}

void DtClods::_bind_methods() { ClassDB::bind_method(D_METHOD("update", "host"), &DtClods::update); }
