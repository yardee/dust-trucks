#pragma once

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include "dt_host.h"

// Finds places for grass, loose stones and marker stakes along the lane, the field and the way that leads to it. They
// only show how fast the ground passes; the simulation does not know them, so all of them are soft or small.
class DtRoadside : public godot::RefCounted {
  GDCLASS(DtRoadside, godot::RefCounted)

 public:
  static constexpr float kNearest = 0.35f;   // m from the edge of what is driven on
  static constexpr float kFarthest = 40.0f;  // m

  // `area` is the content of the world file. The same area gives the same places. Returns
  //   chunks  array of { origin, tufts, stones }: buffers of multimeshes with custom data, relative to the origin.
  //           Custom data: two numbers 0..1 that differ between pieces, then the share of green
  //   stakes  array of transforms of stakes 1 m high
  static godot::Dictionary scatter(DtHost *host, const godot::Dictionary &area);
  // m beyond the edge of the lane, the field and the way to it; negative inside. Bound for the tests.
  static float outside(const godot::Dictionary &area, float x, float z);

 protected:
  static void _bind_methods();
};
