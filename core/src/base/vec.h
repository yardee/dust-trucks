#pragma once

#include <algorithm>
#include <cmath>

namespace dt {

// Double precision: at 960 Hz a slow wheel moves less per step than a float resolves 500 m from the origin.
struct Vec3 {
  double x = 0, y = 0, z = 0;

  constexpr Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
  constexpr Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
  constexpr Vec3& operator*=(double s) { x *= s; y *= s; z *= s; return *this; }
  constexpr Vec3& operator/=(double s) { return *this *= 1.0 / s; }
  constexpr bool operator==(const Vec3&) const = default;
};

constexpr Vec3 operator+(Vec3 a, const Vec3& b) { return a += b; }
constexpr Vec3 operator-(Vec3 a, const Vec3& b) { return a -= b; }
constexpr Vec3 operator-(const Vec3& a) { return {-a.x, -a.y, -a.z}; }
constexpr Vec3 operator*(Vec3 a, double s) { return a *= s; }
constexpr Vec3 operator*(double s, Vec3 a) { return a *= s; }
constexpr Vec3 operator/(Vec3 a, double s) { return a /= s; }

constexpr double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
constexpr Vec3 cross(const Vec3& a, const Vec3& b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
constexpr double length_squared(const Vec3& v) { return dot(v, v); }
inline double length(const Vec3& v) { return std::sqrt(dot(v, v)); }
inline Vec3 normalized(const Vec3& v, const Vec3& fallback = {}) {
  const double l = length(v);
  return l > 1e-12 ? v / l : fallback;
}
constexpr Vec3 lerp(const Vec3& a, const Vec3& b, double t) { return a + (b - a) * t; }
inline bool is_finite(const Vec3& v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

struct Quat {
  double x = 0, y = 0, z = 0, w = 1;

  constexpr bool operator==(const Quat&) const = default;

  // The axis must have unit length.
  static Quat from_axis_angle(const Vec3& axis, double radians) {
    const double s = std::sin(radians / 2);
    return {axis.x * s, axis.y * s, axis.z * s, std::cos(radians / 2)};
  }
};

// (a * b) applies b first.
constexpr Quat operator*(const Quat& a, const Quat& b) {
  return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
          a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
constexpr Vec3 operator*(const Quat& q, const Vec3& v) {
  const Vec3 u{q.x, q.y, q.z};
  const Vec3 t = 2.0 * cross(u, v);
  return v + q.w * t + cross(u, t);
}
constexpr Quat conjugate(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }
constexpr double dot(const Quat& a, const Quat& b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
inline Quat normalized(const Quat& q) {
  const double l = std::sqrt(dot(q, q));
  return l > 1e-12 ? Quat{q.x / l, q.y / l, q.z / l, q.w / l} : Quat{};
}

// Advances an orientation by a world-space angular velocity in rad/s.
inline Quat integrate(const Quat& q, const Vec3& angular_velocity, double dt) {
  const double speed = length(angular_velocity);
  if (speed * dt < 1e-12) return q;
  return normalized(Quat::from_axis_angle(angular_velocity / speed, speed * dt) * q);
}

inline Quat slerp(const Quat& a, const Quat& b, double t) {
  double cosine = dot(a, b);
  const double sign = cosine < 0 ? -1 : 1;
  cosine = std::min(cosine * sign, 1.0);
  double wa = 1 - t, wb = t;
  if (cosine < 0.9995) {
    const double angle = std::acos(cosine);
    wa = std::sin(angle * (1 - t)) / std::sin(angle);
    wb = std::sin(angle * t) / std::sin(angle);
  }
  wb *= sign;
  return normalized(Quat{a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb});
}

}  // namespace dt
