#include "dt_clods.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>
#include <numeric>
#include <span>

#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/core/class_db.hpp>

#include "convert.h"

using namespace godot;

namespace {

constexpr float kFastest = 70;        // m/s; more means that two lumps were mistaken for each other
constexpr float kLongestGap = 0.1f;   // s
constexpr float kSameAxis = 0.9999f;  // cosine
constexpr int kFloats = 20;

}  // namespace

int DtClods::take_place() {
  std::pop_heap(free_.begin(), free_.end(), std::greater<>());
  const int place = free_.back();
  free_.pop_back();
  return place;
}

void DtClods::leave_place(Flight &flight) {
  if (flight.place < 0) return;
  std::fill_n(buffer_.ptrw() + flight.place * kFloats, kFloats, 0.0f);
  free_.push_back(flight.place);
  std::push_heap(free_.begin(), free_.end(), std::greater<>());
  flight.place = -1;
}

void DtClods::forget(int room) {
  flights_.clear();
  buffer_.resize(room * kFloats);
  buffer_.fill(0);
  free_.resize(static_cast<size_t>(room));
  std::iota(free_.begin(), free_.end(), 0);
}

DtClods::Flight &DtClods::follow(const dt_clod &clod) {
  const uint32_t name = std::bit_cast<uint32_t>(clod.radius);
  const Vector3 axis = Vector3(clod.rot.x, clod.rot.y, clod.rot.z).normalized();
  const auto [first, last] = before_.equal_range(name);
  const auto old = std::find_if(first, last, [&](const auto &one) {
    return std::abs(one.second.axis.dot(axis)) > kSameAxis;
  });
  Flight &flight = old == last ? flights_.emplace(name, Flight{})->second : flights_.insert(before_.extract(old))->second;
  flight.axis = axis;
  return flight;
}

void DtClods::update(DtHost *host) {
  const Ref<MultiMesh> mesh = get_multimesh();
  ERR_FAIL_COND(host == nullptr || mesh.is_null() || !mesh->is_using_custom_data() || !mesh->is_using_colors());
  const int room = mesh->get_instance_count();
  const double now = host->frame().time;
  if (now == time_) return;
  if (now < time_ || buffer_.size() != room * kFloats) forget(room);
  const float passed = static_cast<float>(now - time_);
  const bool moved = passed > 0 && passed < kLongestGap;
  time_ = now;

  clods_.resize(static_cast<size_t>(room));
  const std::span<const dt_clod> clods(clods_.data(),
                                       static_cast<size_t>(std::max(dt_get_clods(host->sim(), clods_.data(), room), 0)));
  const Vector3 carrier = to_godot(host->frame().velocity);
  const Transform3D to_body = to_godot(host->frame().body).affine_inverse();
  before_.swap(flights_);
  flying_.clear();
  for (const dt_clod &clod : clods) {
    const Vector3 at = to_godot(clod.pos);
    Flight &flight = follow(clod);
    flying_.push_back(&flight);
    if (flight.known && moved) {
      const Vector3 velocity = (at - flight.position) / passed;
      if (velocity.length() < kFastest) flight.velocity = velocity;
      DtDirt::Hit hit;
      // From the place before, because the truck has moved on as well.
      if (dirt_.is_valid() && dirt_->strike(to_body.xform(at - (flight.velocity - carrier) * passed),
                                            to_body.basis.xform(flight.velocity - carrier), 2 * passed, &hit)) {
        flight.struck = std::min(flight.struck, now - passed + hit.time);
      }
    } else {
      flight.velocity = carrier;
      flight.struck = kNever;
    }
    flight.known = true;
    flight.position = at;
    if (now >= flight.struck) leave_place(flight);
  }
  for (auto &[name, flight] : before_) leave_place(flight);
  before_.clear();

  drawn_ = 0;
  int shown = 0;
  AABB box;
  for (size_t i = 0; i < clods.size(); ++i) {
    const dt_clod &clod = clods[i];
    Flight &flight = *flying_[i];
    if (now >= flight.struck) continue;
    const bool fresh = flight.place < 0;
    if (fresh) flight.place = take_place();
    // The engine takes the motion from what the place held in the picture before.
    const float size = fresh ? 0 : clod.radius;
    const Basis b = Basis(to_godot(clod.rot)).scaled_local(Vector3(size, size, size));
    float *to = buffer_.ptrw() + flight.place * kFloats;
    for (int row = 0; row < 3; ++row) {
      for (int column = 0; column < 3; ++column) to[4 * row + column] = b[row][column];
    }
    to[3] = clod.pos.x;
    to[7] = clod.pos.y;
    to[11] = clod.pos.z;
    const Vector3 relative = flight.velocity - carrier;
    to[12] = relative.x;
    to[13] = relative.y;
    to[14] = relative.z;
    to[15] = 1;
    to[16] = clod.material;
    to[17] = clod.wetness / 255.0f;
    const float spread = clod.radius * 7919;
    to[18] = spread - std::floor(spread);
    to[19] = clod.radius;
    if (drawn_ == 0) box.position = flight.position;
    box.expand_to(flight.position);
    shown = std::max(shown, flight.place + 1);
    ++drawn_;
  }
  mesh->set_visible_instance_count(shown);
  if (shown == 0) return;
  mesh->set_buffer(buffer_);
  // Shadows are only as fine as the box around everything that casts them is small.
  set_custom_aabb(box.grow(0.3f));
}

void DtClods::_bind_methods() {
  ClassDB::bind_method(D_METHOD("update", "host"), &DtClods::update);
  ClassDB::bind_method(D_METHOD("get_drawn"), &DtClods::get_drawn);
  ClassDB::bind_method(D_METHOD("set_dirt", "dirt"), &DtClods::set_dirt);
}
