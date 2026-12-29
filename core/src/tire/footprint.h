#pragma once

#include <array>
#include <cmath>
#include <span>

#include "base/vec.h"
#include "soil/soil_field.h"

namespace dt {

struct WheelMotion;

// The tyre as a cylinder with rounded edges. u runs forward along the ground, w along the axle and r sideways
// along the ground from the wheel centre; heights are world heights.
struct WheelFrame {
  Vec3 center, previous;
  Vec3 forward, side;  // horizontal
  Vec3 axle, up;       // up is perpendicular to the axle in the plane of the wheel
  float radius, half_width;
  float tilt_sin, tilt_cos;
  float contact_shift;  // m, sideways distance of the lowest point from the centre
  float upright;        // 0 when the wheel lies on its side, 1 when it can roll

  WheelFrame(float radius, float width, const WheelMotion& motion);

  float bottom(float w, float cosine) const { return bottom_of(static_cast<float>(center.y), w, cosine); }
  float bottom_of(float center_y, float w, float cosine) const {
    constexpr float kShoulder = 0.04f;
    const float over = std::min(std::abs(w) - (half_width - kShoulder), kShoulder);
    const float cut = over > 0 ? kShoulder - std::sqrt(kShoulder * kShoulder - over * over) : 0.0f;
    return center_y + w * tilt_sin - (radius - cut) * cosine * tilt_cos;
  }
  float lateral(float w, float cosine) const { return w * tilt_cos + radius * cosine * tilt_sin; }
  float width_at(float r, float cosine) const { return (r - radius * cosine * tilt_sin) / tilt_cos; }
};

// Plane through the ground beside the tyre, outside the rut it is making.
struct Surroundings {
  float height = 0, slope_u = 0, slope_w = 0;
  Vec3 normal{0, 1, 0};
  float lane = 0, lane_loose = 0;  // ground ahead of the tyre

  float at(float u, float w) const { return height + slope_u * u + slope_w * w; }
};

// Copy of the cells under and around the tyre.
class Footprint {
 public:
  static constexpr float kLaneAhead = 0.55f;  // m

  struct Spot {
    int index;
    float u, w, cosine;
    float lowest;  // lowest height of the tyre above this cell during the step
  };

  Surroundings around;

  // False when the tyre is clear of the ground.
  bool gather(const SoilField& soil, const WheelFrame& frame);
  // Call after changing cells and before reading surface().
  void refresh();

  std::span<const Spot> under() const { return {spots_.data(), static_cast<size_t>(spot_count_)}; }
  Cell& cell(int index) { return cells_[static_cast<size_t>(index)]; }
  int cell_x(int index) const { return x0_ + index % kSide; }
  int cell_z(int index) const { return z0_ + index / kSide; }
  float reach() const { return reach_; }  // m, half the length that may touch
  float overlap(const Spot& spot) const {
    const Cell& c = cells_[static_cast<size_t>(spot.index)];
    return c.base + c.loose - spot.lowest;
  }

  float surface(float u, float r) const;
  const Cell& nearest(float u, float r) const;

 private:
  static constexpr int kSide = 32;

  int x0_ = 0, z0_ = 0, nx_ = 0, nz_ = 0;
  float origin_x_ = 0, origin_z_ = 0;  // wheel centre in cells from the first cell
  float fx_ = 0, fz_ = 0, sx_ = 0, sz_ = 0;
  float reach_ = 0;
  int spot_count_ = 0;
  std::array<Spot, kSide * kSide> spots_;
  std::array<Cell, kSide * kSide> cells_;
  std::array<float, kSide * kSide> surface_;
};

}  // namespace dt
