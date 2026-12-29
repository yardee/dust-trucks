#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "base/rng.h"
#include "base/tuning.h"
#include "base/vec.h"
#include "soil/materials.h"
#include "soil/soil_field.h"

namespace dt {

// Flies until it touches the ground. Small enough that thousands can be copied for every snapshot.
struct Clod {
  float x, y, z, vx, vy, vz;
  float kg, radius, moisture;
  uint16_t age;   // steps
  uint16_t look;  // random, fixes how it turns
  uint8_t material;

  Quat rotation() const;
};

// Carries the soil thrown by the tyres through the air and puts all of it back into the field.
class Clods {
 public:
  static constexpr int kSources = 12;
  static constexpr int kMost = 6000;

  Clods(const Materials& materials, Tuning& tuning, uint32_t seed);

  // Takes over soil that has just left the field. A source gathers small amounts until they make a clod.
  void emit(int source, double kg, const Vec3& position, const Vec3& velocity, uint8_t material, float moisture,
            SoilField& soil);
  void step(SoilField& soil, float dt);

  const std::vector<Clod>& list() const { return clods_; }
  double mass() const;  // kg, in the air and waiting at the sources

 private:
  struct Source {
    double kg = 0;
    float moisture = 0;
    Vec3 position;
    uint8_t material = 0;
    float idle = 0;  // s
    float next = 1;  // size of the next clod relative to the usual one
  };
  void launch(Source& source, double kg, const Vec3& velocity, SoilField& soil);
  void draw_next(Source& source);

  const Materials& materials_;
  const float *radius_, *spread_, *air_drag_, *limit_;
  Rng rng_;
  std::vector<Clod> clods_;
  std::array<Source, kSources> sources_;
};

}  // namespace dt
