#include "world/world.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <stdexcept>

#include "base/rng.h"

namespace dt {

namespace {

constexpr float kEdgeFade = 8;    // m inside the edge over which the loose layer and the unevenness end
constexpr float kLaneFade = 1.5f;  // m

float smooth(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

[[noreturn]] void fail(const std::string& path, const std::string& problem) {
  throw std::runtime_error(path + " " + problem);
}

float read(const Json& in, const std::string& where, const char* key, float min, float max) {
  const double value = in[key].number();
  if (!(value >= min && value <= max)) {
    fail(where + key, "must be from " + std::to_string(min) + " to " + std::to_string(max));
  }
  return static_cast<float>(value);
}

void only_known(const Json& in, const std::string& where, std::initializer_list<std::string_view> known) {
  for (const auto& [key, value] : in.members()) {
    if (std::find(known.begin(), known.end(), key) == known.end()) fail(where + key, "is not a known key");
  }
}

uint8_t material_id(const Materials& materials, const std::string& name, const std::string& path) {
  const int id = materials.find(name);
  if (id < 0) fail(path, "names the unknown material " + name);
  return static_cast<uint8_t>(id);
}

}  // namespace

World::World(const Json& in, const Materials& materials, uint32_t seed) {
  in["name"].string();
  base_material_ = material_id(materials, in["base_material"].string(), "base_material");
  half_width_ = read(in, "", "width_m", 50, 4000) / 2;
  half_length_ = read(in, "", "length_m", 50, 4000) / 2;
  half_straight_ = read(in, "", "straight_m", 50, 3000) / 2;
  turn_radius_ = read(in, "", "turn_radius_m", 15, 500);
  half_lane_ = read(in, "", "lane_m", 4, 40) / 2;
  const float run_up = read(in, "", "run_up_m", 10, 1000);
  loose_ = read(in, "", "loose_m", 0, 0.3f);
  lane_loose_ = read(in, "", "lane_loose_m", 0, 0.3f);
  moisture_ = read(in, "", "moisture", 0, 0.6f);
  roughness_ = read(in, "", "roughness_m", 0, 0.05f);
  crest_ = read(in, "", "crest_height_m", 0, 5) / 2;
  crest_rate_ = static_cast<float>(2 * M_PI) / read(in, "", "crest_spacing_m", 20, 500);

  const Json& field = in["field"];
  half_field_ = read(field, "field.", "width_m", 5, 500) / 2;
  field_front_ = read(field, "field.", "length_m", 10, 2000) / 2;
  field_back_ = -field_front_;
  ramp_ = read(field, "field.", "ramp_m", 0.5f, 20);
  start_z_ = field_front_ + run_up;
  if (half_straight_ + turn_radius_ + half_lane_ + kEdgeFade > half_length_) fail("length_m", "does not hold the loop");
  if (turn_radius_ + half_lane_ + kEdgeFade > half_width_) fail("width_m", "does not hold the loop");
  if (half_field_ + half_lane_ + 2 * kLaneFade > turn_radius_) fail("field.width_m", "does not fit inside the loop");
  if (start_z_ > half_straight_) fail("run_up_m", "is longer than the space in front of the field");

  const Json& zones = field["zones"];
  // After the reads, so that a misspelt key is first reported under its right name.
  only_known(in, "", {"name", "base_material", "width_m", "length_m", "straight_m", "turn_radius_m", "lane_m", "run_up_m",
                      "loose_m", "lane_loose_m", "moisture", "roughness_m", "crest_height_m", "crest_spacing_m", "field"});
  only_known(field, "field.", {"width_m", "length_m", "ramp_m", "zones"});
  if (zones.size() == 0) fail("field.zones", "is empty");
  float front = field_front_;
  for (size_t i = 0; i < zones.size(); ++i) {
    const Json& zone = zones[i];
    const std::string where = "field.zones[" + std::to_string(i) + "].";
    const std::string& kind = zone["kind"].string();
    const float back = front - read(zone, where, "length_m", 2, 2000);
    if (kind == "rocks") {
      read(zone, where, "count", 0, 1000);
      const float smallest = read(zone, where, "min_size_m", 0.05f, 2);
      if (read(zone, where, "max_size_m", 0.05f, 2) < smallest) fail(where + "max_size_m", "is less than min_size_m");
      only_known(zone, where, {"kind", "length_m", "count", "min_size_m", "max_size_m"});
      // Mixed with the number of the zone, or two rock zones would look alike.
      place_rocks(zone, front, back, seed + 0x9e3779b9u * static_cast<uint32_t>(i + 1));
      zones_.push_back({front, back, loose_, moisture_, base_material_});
    } else {
      const float depth = read(zone, where, "depth_m", 0.05f, 2), wet = read(zone, where, "moisture", 0, 0.6f);
      only_known(zone, where, {"kind", "length_m", "depth_m", "moisture"});
      zones_.push_back({front, back, depth, wet, material_id(materials, kind, where + "kind")});
    }
    front = back;
  }
  if (std::abs(front - field_back_) > 0.01f) fail("field.length_m", "differs from the sum of its zones");
}

void World::place_rocks(const Json& zone, float front, float back, uint32_t seed) {
  Rng rng(seed);
  const size_t before = rocks_.size();
  const int count = static_cast<int>(zone["count"].number());
  const float smallest = static_cast<float>(zone["min_size_m"].number());
  const float largest = static_cast<float>(zone["max_size_m"].number());
  for (int i = 0; i < count; ++i) {
    // Most stones are small. The first is the largest and the last the smallest, so the range is always used.
    const float share = 1 - static_cast<float>(i) / static_cast<float>(std::max(count - 1, 1));
    const float half = (smallest + (largest - smallest) * share * std::sqrt(share)) / 2;
    Vec3 at;
    for (int attempt = 0; attempt < 100; ++attempt) {
      at = {rng.range(-half_field_ + half, half_field_ - half), 0, rng.range(back + half, front - half)};
      const auto touches = [&](const Rock& r) {
        const double gap = 0.3 + half + std::max(r.radii.x, r.radii.z);
        return (r.pos.x - at.x) * (r.pos.x - at.x) + (r.pos.z - at.z) * (r.pos.z - at.z) < gap * gap;
      };
      if (std::none_of(rocks_.begin() + static_cast<std::ptrdiff_t>(before), rocks_.end(), touches)) break;
    }
    const Vec3 radii{half, half * rng.range(0.6f, 0.85f), half * rng.range(0.65f, 1)};
    at.y = height(static_cast<float>(at.x), static_cast<float>(at.z)) + radii.y * rng.range(-0.2f, 0.35f);
    const Quat turn = Quat::from_axis_angle({0, 1, 0}, rng.range(0, static_cast<float>(2 * M_PI)));
    const Quat tilt = Quat::from_axis_angle({1, 0, 0}, rng.range(-0.25f, 0.25f));
    rocks_.push_back({at, radii, turn * tilt});
  }
}

const World::Zone* World::zone_at(float x, float z) const {
  if (std::abs(x) > half_field_ || z > field_front_ || z < field_back_) return nullptr;
  for (const Zone& zone : zones_) {
    if (z >= zone.back) return &zone;
  }
  return &zones_.back();
}

float World::lane_distance(float x, float z) const {
  const float past = std::max(std::abs(z) - half_straight_, 0.0f);
  return std::abs(std::sqrt(x * x + past * past) - turn_radius_);
}

float World::height(float x, float z) const {
  const float edge = std::min(half_width_ - std::abs(x), half_length_ - std::abs(z));
  if (edge <= 0) return 0;
  const float open = smooth(edge / kEdgeFade);

  // The crests rise between the field and the straight at -x.
  float crests = 0;
  const float beside = -x - half_field_ - 3;
  const float before_turn = half_straight_ - std::abs(z);
  if (beside > 0 && before_turn > 0) {
    const float room = turn_radius_ - half_lane_ - half_field_ - 3;
    crests = crest_ * smooth(beside / room) * smooth(before_turn / 40) * std::sin(z * crest_rate_);
  }

  const float from_field = std::max(std::abs(x) - half_field_, std::max(z, -z) - field_front_);
  float bumps = 0;
  if (from_field > 0) {
    bumps = roughness_ / 2 * std::min(from_field / 3, 1.0f) *
            (std::sin(1.9f * z + 0.6f * x) + std::sin(2.7f * x - 0.8f * z + 1.3f));
  }
  return open * (crests + bumps);
}

uint8_t World::material(float x, float z) const {
  const Zone* zone = zone_at(x, z);
  return zone ? zone->material : base_material_;
}

float World::moisture(float x, float z) const {
  const Zone* zone = zone_at(x, z);
  return zone ? zone->moisture : moisture_;
}

float World::loose_depth(float x, float z) const {
  if (const Zone* zone = zone_at(x, z)) {
    const float inside = std::min({half_field_ - std::abs(x), zone->front - z, z - zone->back});
    return loose_ + (zone->depth - loose_) * smooth(inside / ramp_);
  }
  const float edge = std::min(half_width_ - std::abs(x), half_length_ - std::abs(z));
  if (edge <= 0) return 0;
  const float off_lane = smooth((lane_distance(x, z) - half_lane_) / kLaneFade);
  return smooth(edge / kEdgeFade) * (lane_loose_ + (loose_ - lane_loose_) * off_lane);
}

World load_world(const std::string& path, const Materials& materials, uint32_t seed) {
  const Json document = load_json_file(path);
  try {
    return World(document, materials, seed);
  } catch (const JsonError&) {
    throw;
  } catch (const std::runtime_error& e) {
    throw std::runtime_error(path + ": " + e.what());
  }
}

}  // namespace dt
