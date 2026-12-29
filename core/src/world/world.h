#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "base/json.h"
#include "base/vec.h"
#include "soil/materials.h"
#include "soil/soil_field.h"
#include "tire/rock.h"

namespace dt {

// The untouched test area, centred on the origin. A loop of two straights along z surrounds the field; the
// straight at +x is flat, the one at -x has crests. The truck starts on the axis of the field and looks along -z
// at its zones, which follow in the order of the file. Beyond the edge the ground is firm, level and endless.
class World : public TerrainSource {
 public:
  World(const Json& document, const Materials& materials, uint32_t seed);

  float height(float x, float z) const override;
  uint8_t material(float x, float z) const override;
  float loose_depth(float x, float z) const override;
  float moisture(float x, float z) const override;

  std::span<const Rock> rocks() const { return rocks_; }
  Vec3 start() const { return {0, height(0, start_z_), start_z_}; }
  bool inside(float x, float z) const { return std::abs(x) < half_width_ && std::abs(z) < half_length_; }

 private:
  struct Zone {
    float front, back;  // z, front > back
    float depth, moisture;
    uint8_t material;
  };
  const Zone* zone_at(float x, float z) const;
  float lane_distance(float x, float z) const;
  void place_rocks(const Json& zone, float front, float back, uint32_t seed);

  float half_width_, half_length_;
  float half_straight_, turn_radius_, half_lane_;
  float loose_, lane_loose_, moisture_;
  float roughness_, crest_, crest_rate_;
  float half_field_, field_front_, field_back_, ramp_;
  float start_z_;
  uint8_t base_material_;
  std::vector<Zone> zones_;
  std::vector<Rock> rocks_;
};

// Throws an error naming the file and the key.
World load_world(const std::string& path, const Materials& materials, uint32_t seed);

}  // namespace dt
