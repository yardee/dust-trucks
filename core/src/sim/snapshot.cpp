#include "sim/snapshot.h"

#include <algorithm>
#include <cmath>

namespace dt {

namespace {

constexpr float kSmallestFlow = 0.02f;  // kg/s

float mix(float a, float b, double t) { return static_cast<float>(a + (b - a) * t); }

float mix_angle(float a, float b, double t) {
  const double turn = std::remainder(static_cast<double>(b) - a, 2 * M_PI);
  return static_cast<float>(std::remainder(a + turn * t, 2 * M_PI));
}

dt_vec3 mix(const dt_vec3& a, const dt_vec3& b, double t) {
  return {mix(a.x, b.x, t), mix(a.y, b.y, t), mix(a.z, b.z, t)};
}

dt_pose mix(const dt_pose& a, const dt_pose& b, double t) {
  const Quat turned = slerp({a.rot.x, a.rot.y, a.rot.z, a.rot.w}, {b.rot.x, b.rot.y, b.rot.z, b.rot.w}, t);
  return {mix(a.pos, b.pos, t), to_api(turned)};
}

}  // namespace

dt_vec3 to_api(const Vec3& v) { return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; }

dt_quat to_api(const Quat& q) {
  return {static_cast<float>(q.x), static_cast<float>(q.y), static_cast<float>(q.z), static_cast<float>(q.w)};
}

dt_frame interpolate(const dt_frame& a, const dt_frame& b, double t) {
  dt_frame out = b;
  out.time = a.time + (b.time - a.time) * t;
  out.body = mix(a.body, b.body, t);
  out.velocity = mix(a.velocity, b.velocity, t);
  out.camera = mix(a.camera, b.camera, t);
  for (auto field : {&dt_frame::camera_fov_deg, &dt_frame::speed_kmh, &dt_frame::rpm, &dt_frame::engine_load,
                     &dt_frame::underbody_depth, &dt_frame::suction, &dt_frame::rumble_low, &dt_frame::rumble_high}) {
    out.*field = mix(a.*field, b.*field, t);
  }
  for (int i = 0; i < 4; ++i) {
    const dt_wheel &from = a.wheel[i], &to = b.wheel[i];
    dt_wheel& wheel = out.wheel[i];
    wheel.pose = mix(from.pose, to.pose, t);
    wheel.spin_angle = mix_angle(from.spin_angle, to.spin_angle, t);
    for (auto field : {&dt_wheel::steer_angle, &dt_wheel::compression, &dt_wheel::slip_speed, &dt_wheel::sinkage,
                       &dt_wheel::load, &dt_wheel::tread_fill, &dt_wheel::water_depth}) {
      wheel.*field = mix(from.*field, to.*field, t);
    }
  }
  return out;
}

dt_clod clod_before(const Clod& c, float late) {
  dt_clod out;
  out.pos = {c.x - c.vx * late, c.y - c.vy * late, c.z - c.vz * late};
  out.radius = c.radius;
  out.rot = to_api(c.rotation());
  out.material = c.material;
  out.wetness = static_cast<uint8_t>(255 * std::clamp(c.moisture / 0.35f, 0.0f, 1.0f));
  return out;
}

bool spray_before(const SprayEmitter& e, float late, dt_spray* out) {
  if (e.flow < kSmallestFlow) return false;
  *out = {to_api(e.position - e.carrier * static_cast<double>(late)), to_api(e.velocity), e.flow, e.size, e.kind};
  return true;
}

}  // namespace dt
