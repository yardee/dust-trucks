#include "fx/clods.h"

#include <algorithm>
#include <cmath>

namespace dt {

namespace {

constexpr float kGravity = 9.81f;
constexpr float kFastest = 60;         // m/s
constexpr float kLongestWait = 0.25f;  // s until a source gives back what does not make a whole clod
constexpr int kMostPerStep = 4;
constexpr int kGroundInterval = 4;     // steps between two looks at the ground
constexpr float kSphere = static_cast<float>(4 * M_PI / 3);

}  // namespace

Quat Clod::rotation() const {
  const float a = static_cast<float>(look & 0xff) * 0.0245437f, b = static_cast<float>(look >> 8) * 0.0078125f - 1;
  const float flat = std::sqrt(std::max(0.0f, 1 - b * b));
  const float rate = (4 + 14 * static_cast<float>(look % 97) / 97) / 240;
  return Quat::from_axis_angle({flat * std::cos(a), b, flat * std::sin(a)}, a + rate * static_cast<float>(age));
}

Clods::Clods(const Materials& materials, Tuning& tuning, uint32_t seed)
    : materials_(materials),
      radius_(tuning.add("clods.radius_m", "clods", 0.026f, 0.008f, 0.05f)),
      spread_(tuning.add("clods.spread", "clods", 0.16f, 0, 0.6f)),
      air_drag_(tuning.add("clods.air_drag", "clods", 0.9f, 0, 3)),
      limit_(tuning.add("clods.limit", "clods", kMost, 0, kMost)),
      rng_(seed ^ 0x636c6f64u) {
  clods_.reserve(kMost);
}

void Clods::draw_next(Source& source) {
  // Many crumbs and a few heavy lumps.
  const float u = rng_.unit(), cube = u * u * u;
  source.next = 0.15f + 3.6f * cube * cube;
}

void Clods::emit(int index, double kg, const Vec3& position, const Vec3& velocity, uint8_t material, float moisture,
                 SoilField& soil) {
  if (!(kg > 0) || !is_finite(position)) return;
  Source& source = sources_[static_cast<size_t>(index)];
  source.idle = 0;
  source.position = position;
  if (kg >= source.kg) source.material = material;
  source.kg += kg;
  source.moisture += (moisture - source.moisture) * static_cast<float>(kg / source.kg);

  const float density = materials_[source.material].density;
  const float crowd = static_cast<float>(clods_.size()) / kMost;
  // Fewer and larger clods as the air fills up.
  const double usual = kSphere * *radius_ * *radius_ * *radius_ * density * (1 + 8 * crowd * crowd);
  for (int i = 0; i < kMostPerStep && source.kg >= usual * source.next; ++i) {
    const double share = i + 1 == kMostPerStep ? source.kg : usual * source.next;
    launch(source, share, is_finite(velocity) ? velocity : Vec3{}, soil);
    source.kg = std::max(0.0, source.kg - share);
    draw_next(source);
  }
}

void Clods::launch(Source& source, double kg, const Vec3& velocity, SoilField& soil) {
  const float x = static_cast<float>(source.position.x), z = static_cast<float>(source.position.z);
  if (clods_.size() >= static_cast<size_t>(*limit_)) {
    soil.deposit(x, z, kg, source.material, source.moisture);
    return;
  }
  const float speed = std::min(static_cast<float>(length(velocity)), kFastest);
  const Vec3 along = normalized(velocity);
  const float scatter = *spread_ * speed, kept = speed * rng_.range(1 - 2.5f * *spread_, 1 + 0.5f * *spread_);
  Clod c;
  c.vx = static_cast<float>(along.x) * kept + rng_.range(-scatter, scatter);
  c.vy = static_cast<float>(along.y) * kept + rng_.range(-scatter, scatter);
  c.vz = static_cast<float>(along.z) * kept + rng_.range(-scatter, scatter);
  c.kg = static_cast<float>(kg);
  c.radius = static_cast<float>(std::cbrt(kg / (kSphere * materials_[source.material].density)));
  c.x = x + rng_.range(-0.1f, 0.1f);
  c.z = z + rng_.range(-0.1f, 0.1f);
  // A tyre in a deep rut throws the soil out over the edge of the rut.
  c.y = std::max(static_cast<float>(source.position.y), soil.height(c.x, c.z) + c.radius);
  c.moisture = source.moisture;
  c.material = source.material;
  c.look = static_cast<uint16_t>(rng_.next());
  c.age = 0;
  // Keeps the rounding of the clod's own mass out of the balance.
  source.kg += kg - static_cast<double>(c.kg);
  clods_.push_back(c);
}

void Clods::step(SoilField& soil, float dt) {
  const float drag = 0.5f * 1.2f * *air_drag_ * 0.75f * dt;
  for (size_t i = 0; i < clods_.size();) {
    Clod& c = clods_[i];
    const float speed = std::sqrt(c.vx * c.vx + c.vy * c.vy + c.vz * c.vz);
    const float slowed = 1 / (1 + drag * speed / (c.radius * materials_[c.material].density));
    c.vx *= slowed;
    c.vz *= slowed;
    c.vy = (c.vy - kGravity * dt) * slowed;
    c.x += c.vx * dt;
    c.y += c.vy * dt;
    c.z += c.vz * dt;
    ++c.age;
    if (c.vy < 0 && c.age % kGroundInterval == 0 && !(c.y - 0.5f * c.radius > soil.height(c.x, c.z))) {
      soil.deposit(c.x, c.z, c.kg, c.material, c.moisture);
      c = clods_.back();
      clods_.pop_back();
      continue;
    }
    ++i;
  }
  for (Source& source : sources_) {
    source.idle += dt;
    if (source.kg <= 0 || source.idle < kLongestWait) continue;
    soil.deposit(static_cast<float>(source.position.x), static_cast<float>(source.position.z), source.kg, source.material,
                 source.moisture);
    source.kg = 0;
  }
}

double Clods::mass() const {
  double sum = 0;
  for (const Clod& c : clods_) sum += c.kg;
  for (const Source& source : sources_) sum += source.kg;
  return sum;
}

}  // namespace dt
