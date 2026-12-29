#include "dt_rubble.h"

#include <algorithm>
#include <cmath>

#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/core/class_db.hpp>

#include "convert.h"

using namespace godot;

namespace {

constexpr float kStep = 0.10f;      // m driven between two groups of lumps
constexpr float kBehind = 0.55f;    // m behind the middle of the wheel, where the edge has got its height
constexpr int kMostGroups = 2;      // per wheel and picture
constexpr float kJump = 1.0f;       // m a wheel cannot move between two pictures by driving
constexpr float kShallow = 0.05f;   // m of sinkage that leave no edge
constexpr int kLooks = 5;           // old lumps per picture whose height is asked for again, because the core answers
                                    // between two of its ticks
constexpr float kNear = 25;         // m, farther lumps are too small to be seen
constexpr int kFloats = 20;

}  // namespace

float DtRubble::random() {
  state_ ^= state_ << 13;
  state_ ^= state_ >> 17;
  state_ ^= state_ << 5;
  return static_cast<float>(state_ >> 8) / 16777216.0f;
}

void DtRubble::update(DtHost *host) {
  const Ref<MultiMesh> mesh = get_multimesh();
  ERR_FAIL_COND(host == nullptr || mesh.is_null() || !mesh->is_using_custom_data() || !mesh->is_using_colors());
  const dt_frame &frame = host->frame();
  if (frame.time == time_) return;
  if (frame.time < time_) {
    lumps_.clear();
    next_ = looked_ = 0;
  }
  time_ = frame.time;

  const Vector3 across = to_godot(frame.body).basis.get_column(0);
  bool changed = growing_;
  for (size_t i = 0; i < 2; ++i) {
    // The rear wheels follow in the ruts of the front ones and would flatten what those leave.
    const dt_wheel &wheel = frame.wheel[2 + i];
    const Vector3 at = to_godot(wheel.pose.pos);
    const bool mud = wheel.material == DT_MATERIAL_WET_MUD || wheel.material == DT_MATERIAL_FIRM_MUD;
    const Vector3 way = at - last_[i];
    const float length = Vector2(way.x, way.z).length();
    if (length > kJump || !mud || !wheel.contact || wheel.sinkage < kShallow) {
      last_[i] = at;
      continue;
    }
    const int groups = static_cast<int>(length / kStep), kept = std::min(groups, kMostGroups);
    for (int n = 0; n < kept; ++n) {
      const float driven = static_cast<float>(n) * static_cast<float>(groups) / static_cast<float>(kept) * kStep;
      drop(host, last_[i] + way * ((driven - kBehind) / length), across, wheel.material, wheel.sinkage);
    }
    if (groups > 0) last_[i] += way * (static_cast<float>(groups) * kStep / length);
    changed = changed || groups > 0;
  }
  if (lumps_.empty()) {
    mesh->set_visible_instance_count(0);
    return;
  }
  // Mud flows and is driven over again.
  const Vector3 truck = to_godot(frame.body.pos);
  for (int n = 0; n < kLooks; ++n, ++looked_) {
    Lump &lump = lumps_[looked_ % lumps_.size()];
    if (std::hypot(lump.x - truck.x, lump.z - truck.z) > kNear) continue;
    lump.ground = dt_ground_height(host->sim(), lump.x, lump.z);
    changed = true;
  }
  if (changed) show();
}

void DtRubble::drop(DtHost *host, const Vector3 &hub, const Vector3 &across, uint8_t material, float sunk) {
  const size_t room = static_cast<size_t>(get_multimesh()->get_instance_count());
  const Vector3 forward(-across.z, 0, across.x);
  for (const float side : {-1.0f, 1.0f}) {
    const Vector3 heap = hub + across * side * (0.23f + 0.05f * (random() + random() - 1));
    const float ground = dt_ground_height(host->sim(), heap.x, heap.z);
    for (int n = static_cast<int>(random() * 3.4f); n >= 0; --n) {
      const Vector3 at = heap + across * between(-0.02f, 0.02f) + forward * between(-0.07f, 0.07f);
      const float large = random();
      Lump lump{at.x, at.z, 0, 6.2831853f * random(), random(), ground, material};
      lump.radius = (0.014f + 0.055f * large * large * large) * (0.7f + 1.2f * std::min(sunk, 0.3f));
      if (lumps_.size() < room) {
        lumps_.push_back(lump);
        next_ = lumps_.size() % room;
      } else {
        lumps_[next_] = lump;
        next_ = (next_ + 1) % room;
      }
    }
  }
}

void DtRubble::show() {
  const Ref<MultiMesh> mesh = get_multimesh();
  if (buffer_.size() != mesh->get_instance_count() * kFloats) {
    buffer_.resize(mesh->get_instance_count() * kFloats);
    buffer_.fill(0);
  }
  float *to = buffer_.ptrw();
  AABB box(Vector3(lumps_[0].x, lumps_[0].ground, lumps_[0].z), Vector3());
  growing_ = false;
  for (Lump &lump : lumps_) {
    // The engine takes the motion from what the place held in the picture before.
    const float size = lump.fresh ? 0 : lump.radius;
    growing_ = growing_ || lump.fresh;
    lump.fresh = false;
    const Basis b = Basis(Vector3(0, 1, 0), lump.turn).scaled(Vector3(1, 0.75f, 1) * size);
    const Vector3 at(lump.x, lump.ground + 0.2f * lump.radius, lump.z);
    for (int row = 0; row < 3; ++row) {
      for (int column = 0; column < 3; ++column) *to++ = b[row][column];
      *to++ = at[row];
    }
    const float rest[8] = {0, 0, 0, 1, static_cast<float>(lump.material), lump.material == DT_MATERIAL_WET_MUD ? 0.85f : 0.5f, lump.seed, 0};
    to = std::copy_n(rest, 8, to);
    box.expand_to(at);
  }
  mesh->set_buffer(buffer_);
  mesh->set_visible_instance_count(static_cast<int>(lumps_.size()));
  set_custom_aabb(box.grow(0.2f));
}

void DtRubble::_bind_methods() {
  ClassDB::bind_method(D_METHOD("update", "host"), &DtRubble::update);
  ClassDB::bind_method(D_METHOD("get_count"), &DtRubble::get_count);
}
