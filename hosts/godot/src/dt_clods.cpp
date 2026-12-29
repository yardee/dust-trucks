#include "dt_clods.h"

#include <algorithm>
#include <bit>
#include <cmath>

#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/core/class_db.hpp>

#include "convert.h"

using namespace godot;

namespace {

constexpr float kFastest = 70;     // m/s; more means that two lumps were mistaken for each other
constexpr float kLongestGap = 0.1f;  // s

}  // namespace

void DtClods::update(DtHost *host) {
  const Ref<MultiMesh> mesh = get_multimesh();
  ERR_FAIL_COND(host == nullptr || mesh.is_null() || !mesh->is_using_custom_data() || !mesh->is_using_colors());
  constexpr int kFloats = 20;
  const int room = mesh->get_instance_count();
  clods_.resize(static_cast<size_t>(room));
  buffer_.resize(room * kFloats);

  const int count = dt_get_clods(host->sim(), clods_.data(), room);
  mesh->set_visible_instance_count(count);
  const double now = host->frame().time;
  const float passed = static_cast<float>(now - time_);
  const bool moved = passed > 0 && passed < kLongestGap;
  if (passed != 0) {
    before_.swap(flights_);
    flights_.clear();
  }
  time_ = now;
  if (count == 0) return;
  const Vector3 carrier = to_godot(host->frame().velocity);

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
    const Vector3 at = to_godot(clod.pos);
    const uint32_t name = std::bit_cast<uint32_t>(clod.radius);
    if (passed != 0) {
      Flight flight{at, carrier};
      const auto old = before_.find(name);
      if (moved && old != before_.end()) {
        const Vector3 velocity = (at - old->second.position) / passed;
        flight.velocity = velocity.length() < kFastest ? velocity : old->second.velocity;
      }
      flights_[name] = flight;
    }
    const Vector3 relative = flights_[name].velocity - carrier;
    to[12] = relative.x;
    to[13] = relative.y;
    to[14] = relative.z;
    to[15] = 1;
    to[16] = clod.material;
    to[17] = clod.wetness / 255.0f;
    const float spread = clod.radius * 7919;
    to[18] = spread - std::floor(spread);
    to[19] = 0;
    box.expand_to(at);
  }
  mesh->set_buffer(buffer_);
  // Shadows are only as fine as the box around everything that casts them is small.
  set_custom_aabb(box.grow(0.3f));
}

void DtClods::_bind_methods() { ClassDB::bind_method(D_METHOD("update", "host"), &DtClods::update); }
