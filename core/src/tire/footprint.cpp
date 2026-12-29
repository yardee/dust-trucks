#include "tire/footprint.h"

#include <algorithm>

#include "tire/tire.h"

namespace dt {

namespace {
constexpr float kCell = SoilField::kCellSize;
constexpr float kMargin = 0.09f;  // m, enough for interpolation at any heading
}  // namespace

WheelFrame::WheelFrame(float r, float width, const WheelMotion& motion)
    : center(motion.center), previous(motion.prev_center), radius(r), half_width(width / 2) {
  axle = motion.rot * Vec3{1, 0, 0};
  forward = normalized(cross({0, 1, 0}, axle), motion.rot * Vec3{0, 0, -1});
  side = cross(forward, {0, 1, 0});
  up = cross(axle, forward);
  const float level = static_cast<float>(std::sqrt(std::max(0.0, 1 - axle.y * axle.y)));
  tilt_sin = static_cast<float>(axle.y);
  tilt_cos = std::max(level, 0.3f);
  contact_shift = radius * tilt_sin;
  const float t = std::clamp((level - 0.35f) / 0.2f, 0.0f, 1.0f);
  upright = t * t * (3 - 2 * t);
}

bool Footprint::gather(SoilField& soil, const WheelFrame& frame) {
  soil.catch_up(static_cast<float>(frame.center.x), static_cast<float>(frame.center.z),
                std::max(kLaneAhead, frame.radius + frame.half_width) + 0.1f);

  fx_ = static_cast<float>(frame.forward.x);
  fz_ = static_cast<float>(frame.forward.z);
  sx_ = static_cast<float>(frame.side.x);
  sz_ = static_cast<float>(frame.side.z);
  const auto height = [&](float u, float r) {
    return soil.height(static_cast<float>(frame.center.x + fx_ * u + sx_ * r),
                       static_cast<float>(frame.center.z + fz_ * u + sz_ * r));
  };

  const float beside = frame.half_width + 0.25f, spread = 0.9f * frame.radius, shift = frame.contact_shift;
  float side_mean[2] = {}, end_mean[3] = {};
  float highest = -1e9f;
  for (int i = 0; i < 3; ++i) {
    for (int s = 0; s < 2; ++s) {
      const float h = height(static_cast<float>(i - 1) * spread, shift + (s ? beside : -beside));
      side_mean[s] += h / 3;
      end_mean[i] += h / 2;
      highest = std::max(highest, h);
    }
  }
  around.height = 0.5f * (side_mean[0] + side_mean[1]);
  around.slope_u = std::clamp((end_mean[2] - end_mean[0]) / (2 * spread), -1.0f, 1.0f);
  around.slope_w = std::clamp((side_mean[1] - side_mean[0]) / (2 * beside), -1.0f, 1.0f);
  around.normal = normalized(Vec3{0, 1, 0} - frame.forward * static_cast<double>(around.slope_u) -
                             frame.side * static_cast<double>(around.slope_w));
  for (int i = -4; i <= 4; ++i) highest = std::max(highest, height(static_cast<float>(i) * frame.radius / 4, shift));

  const float lowest = std::min(static_cast<float>(frame.previous.y), static_cast<float>(frame.center.y)) -
                       frame.radius * frame.tilt_cos - frame.half_width * std::abs(frame.tilt_sin);
  const float deep = highest - lowest + 0.02f;
  if (deep <= 0) return false;
  const float longest = 0.95f * frame.radius;
  reach_ = deep < 0.6f * frame.radius
               ? std::min(longest, std::sqrt(2 * frame.radius * deep - deep * deep) + 0.05f)
               : longest;

  const Vec3 step = frame.center - frame.previous;
  const bool reverse = dot(step, frame.forward) < 0;
  const float ahead = reverse ? -kLaneAhead : kLaneAhead;
  around.lane = (height(ahead, shift - 0.08f) + height(ahead, shift) + height(ahead, shift + 0.08f)) / 3;
  const Vec3 lane = frame.center + frame.forward * static_cast<double>(ahead) + frame.side * static_cast<double>(shift);
  around.lane_loose = soil.peek(SoilField::cell_index(static_cast<float>(lane.x)),
                                SoilField::cell_index(static_cast<float>(lane.z))).loose;

  const float swept_u = std::clamp(static_cast<float>(dot(step, frame.forward)), -0.2f, 0.2f);
  const float half_u = reach_ + kMargin;
  const float half_r = frame.half_width * frame.tilt_cos + 0.5f * std::abs(shift) + kMargin;
  const float middle_r = 0.5f * shift;
  const float extent_x = std::abs(fx_) * half_u + std::abs(sx_) * half_r;
  const float extent_z = std::abs(fz_) * half_u + std::abs(sz_) * half_r;
  const double middle_x = frame.center.x + sx_ * middle_r, middle_z = frame.center.z + sz_ * middle_r;
  x0_ = SoilField::cell_index(static_cast<float>(middle_x - extent_x));
  z0_ = SoilField::cell_index(static_cast<float>(middle_z - extent_z));
  nx_ = std::min(kSide, SoilField::cell_index(static_cast<float>(middle_x + extent_x)) - x0_ + 1);
  nz_ = std::min(kSide, SoilField::cell_index(static_cast<float>(middle_z + extent_z)) - z0_ + 1);
  origin_x_ = static_cast<float>(frame.center.x / static_cast<double>(kCell) - x0_);
  origin_z_ = static_cast<float>(frame.center.z / static_cast<double>(kCell) - z0_);

  const float rim = frame.half_width + 0.01f;
  const float previous_y = static_cast<float>(frame.previous.y), center_y = static_cast<float>(frame.center.y);
  spot_count_ = 0;
  for (int iz = 0; iz < nz_; ++iz) {
    const float dz = (static_cast<float>(iz) - origin_z_) * kCell;
    for (int ix = 0; ix < nx_; ++ix) {
      const float dx = (static_cast<float>(ix) - origin_x_) * kCell;
      const float u = dx * fx_ + dz * fz_, r = dx * sx_ + dz * sz_;
      const int index = iz * kSide + ix;
      if (std::abs(u) > half_u || std::abs(r - middle_r) > half_r) {
        cells_[static_cast<size_t>(index)] = {-1e6f, 0, 0, 1000, 0, 0, 0, 0};
        surface_[static_cast<size_t>(index)] = -1e6f;
        continue;
      }
      const Cell& c = cells_[static_cast<size_t>(index)] = soil.peek(x0_ + ix, z0_ + iz);
      surface_[static_cast<size_t>(index)] = c.base + c.loose;

      const float cosine = std::sqrt(std::max(0.0f, 1 - u * u / (frame.radius * frame.radius)));
      const float w = frame.width_at(r, cosine);
      if (std::abs(w) > rim || cosine < 0.25f) continue;
      // The tyre passed over u .. u + swept_u in its own frame; the lowest point of the arc counts.
      const float before = u + swept_u;
      const float closest = u * before <= 0 ? 0.0f : std::min(std::abs(u), std::abs(before));
      const float lowest_cosine = std::sqrt(1 - closest * closest / (frame.radius * frame.radius));
      const float lowest = std::min(frame.bottom_of(center_y, w, cosine),
                                    frame.bottom_of(std::max(previous_y, center_y), w, lowest_cosine));
      if (lowest >= surface_[static_cast<size_t>(index)]) continue;
      spots_[static_cast<size_t>(spot_count_++)] = {index, u, w, cosine, lowest};
    }
  }
  return true;
}

void Footprint::refresh() {
  for (const Spot& spot : under()) {
    const Cell& c = cells_[static_cast<size_t>(spot.index)];
    surface_[static_cast<size_t>(spot.index)] = c.base + c.loose;
  }
}

float Footprint::surface(float u, float r) const {
  const float x = std::clamp(origin_x_ + (u * fx_ + r * sx_) / kCell, 0.0f, static_cast<float>(nx_ - 1) - 1e-3f);
  const float z = std::clamp(origin_z_ + (u * fz_ + r * sz_) / kCell, 0.0f, static_cast<float>(nz_ - 1) - 1e-3f);
  const int ix = static_cast<int>(x), iz = static_cast<int>(z);
  const float a = x - static_cast<float>(ix), b = z - static_cast<float>(iz);
  const float* h = surface_.data() + iz * kSide + ix;
  return (h[0] + (h[1] - h[0]) * a) * (1 - b) + (h[kSide] + (h[kSide + 1] - h[kSide]) * a) * b;
}

const Cell& Footprint::nearest(float u, float r) const {
  const int ix = std::clamp(static_cast<int>(origin_x_ + (u * fx_ + r * sx_) / kCell + 0.5f), 0, nx_ - 1);
  const int iz = std::clamp(static_cast<int>(origin_z_ + (u * fz_ + r * sz_) / kCell + 0.5f), 0, nz_ - 1);
  return cells_[static_cast<size_t>(iz * kSide + ix)];
}

}  // namespace dt
