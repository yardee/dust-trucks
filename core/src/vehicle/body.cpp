#include "vehicle/body.h"

#include <algorithm>
#include <cmath>

namespace dt {

namespace {

constexpr float kCell = SoilField::kCellSize;
constexpr double kCellArea = static_cast<double>(kCell) * kCell;
constexpr float kFilm = 0.004f;          // m of soil that cannot be squeezed off the firm base
constexpr float kLiftDepth = 0.1f;       // m, as for the tyres
constexpr float kSettleTime = 0.5f;      // s
constexpr float kSlowSqueeze = 0.3f;     // m/s, beyond this the viscous resistance no longer grows
constexpr float kDeepest = 0.4f;         // m, beyond this a contact does not get stiffer
constexpr float kSteelShear = 0.01f;     // m
constexpr float kSteelDamping = 0.12f;   // s, keeps a truck lying on its roof from swaying
constexpr double kRockStiffness = 4e5, kRockDamping = 8e3;  // N/m, N s/m
constexpr float kRockFriction = 0.45f;

float saturate(float x) { return std::clamp(x, 0.0f, 1.0f); }

// The densest state the soil can be pressed to; wet soil has no air left to give up.
float densest(const Material& m, const Cell& c) {
  const float without_air = 1000 / (1000.0f / 2650 + c.moisture);
  return std::max(c.density, std::min(1.15f * m.density, without_air));
}

}  // namespace

void Body::push(const Vec3& force, const Vec3& moment, const VehicleParams& params, double dt) {
  const Vec3 up = rotation * Vec3{0, 1, 0};
  const Vec3 along = up * dot(force, up);
  velocity += (along / static_cast<double>(params.sprung_mass()) + (force - along) / static_cast<double>(params.mass)) * dt;

  const Quat to_body = conjugate(rotation);
  const Vec3 w = to_body * spin, m = to_body * moment;
  const Vec3& inertia = params.inertia;
  const Vec3 turning = m - cross(w, {inertia.x * w.x, inertia.y * w.y, inertia.z * w.z});
  spin += rotation * Vec3{turning.x / inertia.x, turning.y / inertia.y, turning.z / inertia.z} * dt;
}

Underbody::Underbody(const VehicleParams& p) {
  // Heights and lengths relative to the centre of mass at rest.
  const double floor = p.clearance - p.center_height;
  const double front = -(1 - p.front_weight) * p.wheelbase, rear = p.front_weight * p.wheelbase;
  const double middle = (front + rear) / 2, inner = p.width / 2 - p.tire.width;
  size_t n = 0;
  const auto add = [&](double x, double y, double z, double radius, int wheel = -1) {
    points_[n++] = {.at = {x, y, z}, .radius = static_cast<float>(radius), .wheel = wheel, .shear = {}};
  };
  for (const double x : {-0.36, 0.36}) {
    for (const double z : {-1.15, -0.38, 0.38, 1.15}) add(x, floor, middle + z, 0.33);
  }
  for (const double side : {-1.0, 1.0}) {
    for (const double z : {-0.75, 0.0, 0.75}) add(side * (inner - 0.02), floor + 0.05, middle + z, 0.2);
  }
  for (const double x : {-0.7, 0.0, 0.7}) {
    add(x, floor + 0.22, front - 0.5, 0.25);
    add(x, floor + 0.22, rear + 0.5, 0.25);
  }
  for (int wheel = 0; wheel < 4; ++wheel) {
    add((wheel % 2 ? 1 : -1) * (inner - 0.2), p.tire.radius - p.center_height - 0.02, wheel < 2 ? front : rear, 0.14, wheel);
  }
  for (const double x : {-0.62, 0.62}) {
    add(x, 1.15, middle - 0.35, 0.3);
    add(x, 1.15, middle + 0.5, 0.3);
    add(x, 0.55, front - 0.1, 0.3);
    add(x, 0.55, rear + 0.2, 0.3);
  }
  box_low_ = {-inner, floor, front - 0.5};
  box_high_ = {inner, 0.5, rear + 0.5};
}

void Underbody::clear() {
  for (Point& point : points_) {
    point.shear = {};
    point.pressed = point.load = 0;
  }
  touched_ = {};
}

UnderbodyLoad Underbody::step(const VehicleParams& params, const Body& body, const std::array<float, 4>& arm_drop,
                              SoilField& soil, std::span<const Rock> rocks, float dt) {
  UnderbodyLoad load;
  if (!is_finite(body.position)) return load;
  for (Point& point : points_) {
    Vec3 at = point.at;
    // An arm hinges on the frame, so its middle moves half as far as the wheel.
    if (point.wheel >= 0) at.y -= 0.5 * arm_drop[static_cast<size_t>(point.wheel)];
    touch_soil(params, body, point, body.to_world(at), soil, dt, load);
  }
  for (const Rock& rock : rocks) touch_rock(body, rock, dt, load);
  for (Touched& t : touched_) {
    t.used = t.now;
    t.now = false;
  }
  return load;
}

void Underbody::touch_soil(const VehicleParams& params, const Body& body, Point& point, const Vec3& at, SoilField& soil,
                           float dt, UnderbodyLoad& load) {
  const UnderbodyParams& p = params.underbody;
  const float radius = point.radius;
  const float x = static_cast<float>(at.x), z = static_cast<float>(at.z);

  // The plate lies in the plane of the body. When the truck stands on its side that plane says nothing about the
  // part that touches, so the plate turns level.
  Vec3 facing = body.rotation * Vec3{0, 1, 0};
  if (facing.y < 0) facing = -facing;
  const double leaning = std::clamp((facing.y - 0.5) / 0.2, 0.0, 1.0);
  const float slope_x = static_cast<float>(-facing.x / std::max(facing.y, 0.5) * leaning);
  const float slope_z = static_cast<float>(-facing.z / std::max(facing.y, 0.5) * leaning);
  const auto plate = [&](float dx, float dz) { return static_cast<float>(at.y) + slope_x * dx + slope_z * dz; };

  const float around[4] = {soil.height(x - radius, z), soil.height(x + radius, z), soil.height(x, z - radius),
                           soil.height(x, z + radius)};
  const float margin = 0.02f;
  if (soil.height(x, z) < plate(0, 0) - margin && around[0] < plate(-radius, 0) - margin &&
      around[1] < plate(radius, 0) - margin && around[2] < plate(0, -radius) - margin &&
      around[3] < plate(0, radius) - margin) {
    point.shear = {};
    point.pressed = point.load = 0;
    return;
  }
  soil.catch_up(x, z, radius + 0.2f);

  const int x0 = SoilField::cell_index(x - radius), x1 = SoilField::cell_index(x + radius);
  const int z0 = SoilField::cell_index(z - radius), z1 = SoilField::cell_index(z + radius);
  const auto each_overlap = [&](auto&& visit) {
    for (int cz = z0; cz <= z1; ++cz) {
      for (int cx = x0; cx <= x1; ++cx) {
        const float dx = static_cast<float>(cx) * kCell - x, dz = static_cast<float>(cz) * kCell - z;
        // Cells on the rim fade out, or the area would jump as the plate moves over the grid.
        const float share = saturate((radius - std::sqrt(dx * dx + dz * dz)) / kCell + 0.5f);
        if (share <= 0) continue;
        const Cell c = soil.peek(cx, cz);
        const float overlap = c.base + c.loose - plate(dx, dz);
        if (overlap > 0) visit(cx, cz, dx, dz, share, c, std::min(overlap, kDeepest));
      }
    }
  };

  float area = 0, overlap = 0, loose = 0, density = 0, moisture = 0, most = 0;
  double kinds[4] = {};
  each_overlap([&](int, int, float, float, float share, const Cell& c, float deep) {
    area += share;
    overlap += share * deep;
    loose += share * c.loose;
    density += share * c.density;
    moisture += share * c.moisture;
    kinds[c.material & 3] += share;
    most = std::max(most, deep);
  });
  if (area <= 0) {
    point.shear = {};
    point.pressed = point.load = 0;
    return;
  }
  overlap /= area;
  loose /= area;
  density /= area;
  moisture /= area;
  area *= static_cast<float>(kCellArea);
  const uint8_t kind = static_cast<uint8_t>(std::max_element(kinds, kinds + 4) - kinds);
  const Material& m = (*params.tire.materials)[kind];
  load.depth = std::max(load.depth, most);

  const Vec3 normal = normalized(Vec3{std::clamp((around[0] - around[1]) / (2 * radius), -1.0f, 1.0f), 1,
                                      std::clamp((around[2] - around[3]) / (2 * radius), -1.0f, 1.0f)});
  const Vec3 velocity = body.velocity_at(at);
  const double closing = -dot(velocity, normal);
  const Vec3 slide = velocity + normal * closing;
  const float speed = static_cast<float>(length(slide));

  // The soil gives way until its strength and its viscous resistance balance the pressure of the plate.
  const float dynamic = 0.5f * density * (1 + moisture) * speed * speed * saturate(overlap / kLiftDepth) * saturate(loose / kLiftDepth);
  const float lift = p.lift * dynamic;
  const float viscosity = p.sink_damping + p.viscous * m.viscosity;
  float given = 0;
  if (p.stiffness * overlap > p.bearing * m.k * std::pow(point.pressed, m.n) + lift) {
    given = 0.3f * overlap;
    for (int i = 0; i < 4; ++i) {
      const float deep = std::max(point.pressed + given, 1e-4f);
      const float strength = p.bearing * m.k * std::pow(deep, m.n);
      const float rate = viscosity / (dt + given / kSlowSqueeze);
      const float excess = p.stiffness * (overlap - given) - strength - lift - rate * given;
      given = std::clamp(given + excess / (p.stiffness + strength * m.n / deep + rate), 0.0f, overlap);
    }
  }
  // Soil that flows back under a resting plate is squeezed out again instead of lifting the truck.
  const float carrying = std::pow(p.stiffness * (overlap - given) / (p.bearing * m.k), 1 / m.n);
  if (carrying < point.pressed) point.pressed += (carrying - point.pressed) * std::min(1.0f, dt / kSettleTime);

  const double newton_area = static_cast<double>(p.stiffness) * kCellArea;
  double pressed = 0, moved = 0, moment_x = 0, moment_z = 0, lowered = 0;
  each_overlap([&](int cx, int cz, float dx, float dz, float share, const Cell& c, float deep) {
    // High spots are flattened first.
    const float down = std::min({share * given * deep / overlap, deep, c.loose - kFilm});
    if (down > 1e-7f) {
      Cell& real = soil.wake(cx, cz);
      const double before = static_cast<double>(real.loose) * real.density;
      const float dense = densest((*params.tire.materials)[c.material], real);
      const float compacting = 0.5f * saturate((dense - real.density) / (0.1f * real.density));
      const float thinner = real.loose - down;
      real.density = std::min(dense, real.density * (thinner + compacting * down) / thinner);
      real.loose = thinner;
      moved += (before - static_cast<double>(real.loose) * real.density) * kCellArea;
      lowered += share * down;
    }
    const double newtons = newton_area * share * (deep - std::max(down, 0.0f));
    pressed += newtons;
    moment_x += newtons * dx;
    moment_z += newtons * dz;
  });
  point.pressed = (point.pressed + static_cast<float>(lowered * kCellArea) / area) / (1 + dt * speed / (2 * radius));

  const double damped = std::max(0.0, pressed + static_cast<double>(p.stiffness * area * p.damping) * closing *
                                                    std::min(1.0, pressed / (0.02 * p.stiffness * area)));
  const float newtons = static_cast<float>(std::min(damped, 2.5e5));
  Vec3 where = at;
  if (pressed > 0) where += Vec3{moment_x / pressed, 0, moment_z / pressed};

  // Friction and adhesion hold like a spring; the viscous part and the soil pushed ahead only resist motion.
  const float covered = saturate(loose / 0.02f);
  const float floating = lift / (lift + newtons / area + 1);
  const float friction = std::min(std::tan(m.friction), p.friction) * covered + p.friction * (1 - covered);
  const float adhesion = std::min(p.adhesion * m.cohesion, 0.5f * newtons / area) * covered;
  const float grip = friction * newtons * (1 - floating) + adhesion * area;
  point.shear -= normal * dot(point.shear, normal);
  const Hold hold = hold_against(point.shear, slide, m.shear_k * covered + kSteelShear, 0, 1, dt, kSteelDamping);
  Vec3 force = normal * static_cast<double>(newtons) + hold.direction * static_cast<double>(grip * hold.mobilised);
  if (speed > 1e-3f) {
    const float viscous = (m.yield + m.viscosity * p.viscous * speed / (1 + speed / 3)) * area * covered *
                          saturate(speed / 0.2f);
    const float ploughed = p.plough_drag * dynamic * 2 * radius * std::min(overlap, loose);
    // Never more than stops this share of the truck within a few steps.
    const float limit = 0.02f * params.mass * speed / dt;
    force -= slide * static_cast<double>(std::min(viscous + ploughed, limit) / speed);
  }

  load.force += force;
  load.moment += cross(where - body.position, force);
  load.carried += static_cast<float>(force.y);
  load.strike = std::max(load.strike, newtons - point.load);
  point.load = newtons;

  if (moved > 0) {
    // Pushed ahead of a moving plate, and out from under the middle of a standing truck. Spread along the rim,
    // because it would pile up into spikes otherwise.
    const Vec3 axis = body.rotation * Vec3{point.at.x < 0 ? -1.0 : 1.0, 0, 0};
    const Vec3 outward = normalized(Vec3{axis.x, 0, axis.z}, {1, 0, 0});
    const float ahead = saturate(speed / 0.5f);
    const auto put = [&](const Vec3& direction, double kg) {
      if (kg <= 0) return;
      const Vec3 rim{-direction.z, 0, direction.x};
      for (const double along : {-0.6, 0.0, 0.6}) {
        for (const double beyond : {0.07, 0.17}) {
          const Vec3 to = at + rim * (along * radius) + direction * (radius * std::sqrt(1 - along * along) + beyond);
          soil.deposit(static_cast<float>(to.x), static_cast<float>(to.z), kg / 6, kind, moisture);
        }
      }
    };
    put(normalized(Vec3{slide.x, 0, slide.z}), moved * ahead);
    put(outward, moved * (1 - ahead));
  }
}

void Underbody::touch_rock(const Body& body, const Rock& rock, float dt, UnderbodyLoad& load) {
  const Quat to_body = conjugate(body.rotation);
  const Vec3 center = to_body * (rock.pos - body.position);
  const double reach = std::max({rock.radii.x, rock.radii.y, rock.radii.z});
  const Vec3 closest{std::clamp(center.x, box_low_.x, box_high_.x), std::clamp(center.y, box_low_.y, box_high_.y),
                     std::clamp(center.z, box_low_.z, box_high_.z)};
  if (length_squared(closest - center) > reach * reach) return;

  // Out of the hull through its nearest face when the middle of the rock is already inside.
  Vec3 toward = normalized(closest - center);
  if (length_squared(closest - center) < 1e-12) toward = {0, center.y < 0.25 ? 1.0 : -1.0, 0};
  const Vec3 n = conjugate(rock.rot) * (body.rotation * toward);
  const Vec3& r = rock.radii;
  const double extent = std::sqrt(r.x * r.x * n.x * n.x + r.y * r.y * n.y * n.y + r.z * r.z * n.z * n.z);
  const Vec3 tip = center + to_body * (rock.rot * Vec3{r.x * r.x * n.x, r.y * r.y * n.y, r.z * r.z * n.z}) / extent;
  const Vec3 face{toward.x > 0 ? box_low_.x : box_high_.x, toward.y > 0 ? box_low_.y : box_high_.y,
                  toward.z > 0 ? box_low_.z : box_high_.z};
  const Vec3 surface{closest.x == center.x ? tip.x : face.x, closest.y == center.y ? tip.y : face.y,
                     closest.z == center.z ? tip.z : face.z};
  const double depth = length_squared(closest - center) < 1e-12 ? (tip.y - face.y) * toward.y : dot(tip - surface, toward);
  if (depth <= 0) return;

  const Vec3 normal = body.rotation * toward;
  const Vec3 at = body.to_world(tip);
  const Vec3 velocity = body.velocity_at(at);
  const double closing = -dot(velocity, normal);
  const float newtons = static_cast<float>(std::clamp(kRockStiffness * depth * (1 + 5 * depth) + kRockDamping * closing, 0.0, 2.5e5));

  Touched* slot = nullptr;
  for (Touched& t : touched_) {
    if (t.used && t.rock == rock.pos) slot = &t;
  }
  Vec3 lost;
  const bool first = !slot;
  for (Touched& t : touched_) {
    if (!slot && !t.used && !t.now) slot = &t;
  }
  Vec3& shear = slot ? slot->shear : lost;
  if (slot) {
    if (first) shear = {};
    slot->rock = rock.pos;
    slot->now = true;
  }
  shear -= normal * dot(shear, normal);
  const Hold hold = hold_against(shear, velocity + normal * closing, kSteelShear, 0, 1, dt, kSteelDamping);
  const Vec3 force = normal * static_cast<double>(newtons) +
                     hold.direction * static_cast<double>(kRockFriction * newtons * hold.mobilised);
  load.force += force;
  load.moment += cross(at - body.position, force);
  load.carried += static_cast<float>(force.y);
  if (first) load.strike = std::max(load.strike, newtons);
}

}  // namespace dt
