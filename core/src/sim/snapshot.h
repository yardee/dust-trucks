#pragma once

#include <array>
#include <vector>

#include "dt/dt_api.h"
#include "fx/clods.h"

namespace dt {

// A point that gives off spray, with the smoothed flow of the last ticks.
struct SprayEmitter {
  Vec3 position, velocity;
  Vec3 carrier;     // velocity of the wheel it belongs to
  float flow = 0;   // kg/s
  float size = 0;   // m
  uint8_t kind = DT_SPRAY_MUD;
};

// The state after one tick as a host sees it.
struct Snapshot {
  dt_frame frame{};
  bool cut = false;  // the truck was moved in this tick, nothing lies between it and the tick before
  std::vector<Clod> clods;
  std::array<SprayEmitter, 12> spray{};
};

dt_vec3 to_api(const Vec3& v);
dt_quat to_api(const Quat& q);

// t = 0 gives a, t = 1 gives b; slightly more continues the motion.
dt_frame interpolate(const dt_frame& a, const dt_frame& b, double t);

// `late` is the time in s that has to pass until the state of the snapshot is reached.
dt_clod clod_before(const Clod& clod, float late);
bool spray_before(const SprayEmitter& emitter, float late, dt_spray* out);

}  // namespace dt
