#include "tire/tire.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <tuple>

#include "tire/footprint.h"

namespace dt {

namespace {

constexpr float kGravity = 9.81f;
constexpr float kCell = SoilField::kCellSize;
constexpr double kCellArea = static_cast<double>(kCell) * kCell;
constexpr float kPi = std::numbers::pi_v<float>;

constexpr float kFilm = 0.004f;            // m of soil that cannot be squeezed off the firm base
constexpr float kLiftDepth = 0.1f;         // m of immersion at which the lift pressure is fully developed
constexpr float kFastestSqueeze = 5;       // m/s, beyond this the viscous resistance no longer grows
constexpr float kMostLoad = 2.5e5f;        // N
constexpr float kBaseShear = 0.01f;        // m
constexpr float kWallShear = 0.03f;        // m
constexpr float kSmallestSqueeze = 1e-7f;  // m per step

struct Sums {
  Vec3 force, moment;
  void add(const Vec3& at, const Vec3& f) {
    force += f;
    moment += cross(at, f);
  }
};

float saturate(float x) { return std::clamp(x, 0.0f, 1.0f); }
float smooth(float x) {
  x = saturate(x);
  return x * x * (3 - 2 * x);
}

// Conditions that are the same for all cells under the tyre in this step.
struct SoilState {
  const TireParams& params;
  float strength;       // factor on the bearing pressure
  float speed_squared;  // m2/s2, horizontal

  float bearing(const Material& m, float depth) const {
    return depth > 0 ? strength * m.k * std::pow(depth, m.n) : 0.0f;
  }
  // Pressure of soil that has to be pushed out of the way; fades as the wheel rises out of it.
  float lift(const Cell& c, float immersion) const {
    const float depth = std::min(immersion, c.loose);
    if (depth <= 0) return 0;
    return params.lift * 0.5f * c.density * (1 + c.moisture) * speed_squared * saturate(depth / kLiftDepth);
  }
};

// How far the soil gives way in this step, so that tyre pressure = bearing + lift + viscous resistance.
float squeeze(const SoilState& state, const Material& m, float stiffness, float overlap, float depth, float lift,
              float limit, float dt) {
  const float viscosity = state.params.sink_damping + state.params.sink_viscosity * m.viscosity;
  const auto pressure = [&](float z, float& slope) {
    const float p = state.bearing(m, z);
    slope = z > 1e-4f ? p * m.n / z : 0.0f;
    return p;
  };
  float slope;
  if (stiffness * overlap <= pressure(depth, slope) + lift) return 0;
  float d = 0.5f * overlap;
  for (int i = 0; i < 3; ++i) {
    const float rate = viscosity / (dt * (1 + d / (dt * kFastestSqueeze)));
    const float excess = stiffness * (overlap - d) - pressure(depth + d, slope) - lift - rate * d;
    d = std::clamp(d + excess / (stiffness + slope + rate), 0.0f, overlap);
  }
  return std::min(d, limit);
}

// The densest state the soil can be pressed to; wet soil has no air left to give up.
float densest(const Material& m, const Cell& c) {
  const float without_air = 1000 / (1000.0f / 2650 + c.moisture);
  return std::max(c.density, std::min(1.15f * m.density, without_air));
}

void add_soil(Cell& c, double kg, const Material& m, uint8_t material, float moisture) {
  const double added = kg / kCellArea;
  const double present = static_cast<double>(c.loose) * c.density;
  const double thickness = c.loose + added / m.density;
  c.loose = static_cast<float>(thickness);
  c.density = static_cast<float>((present + added) / thickness);
  c.moisture = static_cast<float>((present * c.moisture + added * moisture) / (present + added));
  if (added > present) c.material = material;
}

// Dry soil is pressed together or slides aside, wet soil has to be accelerated out of the way.
float wetness(const Cell& c) { return saturate(c.moisture / 0.25f); }

// Soil this wet flows around the lugs and the buried sides of the tyre.
float softness(const Cell& c) { return saturate((c.moisture - 0.2f) / 0.1f); }

double mass_of(const Cell& c) { return static_cast<double>(c.loose) * c.density * kCellArea; }

// Soil pressed out from under the tyre, collected along the wheel and then laid beside and ahead of it.
class Displaced {
 public:
  void add(float u, float w, double kg, float bow, float splash, const Cell& c) {
    const int bin = std::clamp(static_cast<int>(std::floor(u / kCell)) + kBins / 2, 0, kBins - 1);
    const double sideways = kg * (1 - bow - splash);
    const double right = std::clamp(0.5 + w / 0.1, 0.0, 1.0);
    side_[0][static_cast<size_t>(bin)] += sideways * (1 - right);
    side_[1][static_cast<size_t>(bin)] += sideways * right;
    const int lane = std::clamp(static_cast<int>((w + kLaneWidth * kLanes / 2) / kLaneWidth), 0, kLanes - 1);
    bow_[static_cast<size_t>(lane)] += kg * bow;
    splash_[0] += kg * splash * (1 - right);
    splash_[1] += kg * splash * right;
    water_ += kg * c.moisture;
    total_ += kg;
    if (kg > most_) {
      most_ = kg;
      material_ = c.material;
    }
  }

  double splash(int side) const { return splash_[side]; }

  // `ahead` is the distance of the bow wave, negative when driving backwards.
  void lay(SoilField& soil, const Materials& materials, const WheelFrame& frame, float ahead) const {
    if (total_ <= 0) return;
    const float moisture = static_cast<float>(water_ / total_);
    const auto put = [&](float u, float w, double kg) {
      if (kg <= 0) return;
      const Vec3 at = frame.center + frame.forward * u + frame.side * (w + frame.contact_shift);
      add_soil(soil.wake(SoilField::cell_index(static_cast<float>(at.x)), SoilField::cell_index(static_cast<float>(at.z))),
               kg, materials[material_], material_, moisture);
    };
    for (int side = 0; side < 2; ++side) {
      const float direction = side == 0 ? -1.0f : 1.0f;
      for (int i = 0; i < kBins; ++i) {
        const double kg = side_[side][static_cast<size_t>(i)];
        const float u = (static_cast<float>(i - kBins / 2) + 0.5f) * kCell;
        put(u, direction * (frame.half_width + 0.05f), 0.5 * kg);
        put(u, direction * (frame.half_width + 0.10f), 0.5 * kg);
      }
    }
    // Spread out, because a pile on a single cell would jolt the wheel before the soil has time to flow.
    constexpr int kWave = 6;
    for (int i = 0; i < kLanes; ++i) {
      const float w = (static_cast<float>(i) + 0.5f - kLanes / 2.0f) * kLaneWidth;
      for (int j = 0; j < kWave; ++j) {
        const float distance = 0.04f * static_cast<float>(j);
        put(ahead > 0 ? ahead + distance : ahead - distance, w, bow_[static_cast<size_t>(i)] / kWave);
      }
    }
  }

 private:
  static constexpr int kBins = 40, kLanes = 7;
  static constexpr float kLaneWidth = 0.05f;

  std::array<double, kBins> side_[2] = {};
  std::array<double, kLanes> bow_ = {};
  double splash_[2] = {};
  double water_ = 0, total_ = 0, most_ = 0;
  uint8_t material_ = 0;
};

struct RockContact {
  Vec3 force;
  Vec3 at;  // centre of pressure relative to the wheel
  float load = 0;
  float length = 0;  // m, along the tread
};

// The tyre as radial springs. Evaluated along the whole path of this step, so a fast wheel cannot jump over a rock.
RockContact touch_rocks(const TireParams& params, const WheelMotion& motion, const WheelFrame& frame,
                        std::span<const Rock> rocks, float stiffness) {
  constexpr int kRays = 72, kRows = 5;
  constexpr float kRimDepth = 0.12f;
  RockContact contact;
  const Vec3 path = motion.center - motion.prev_center;
  const double travel = length(path);
  double along = 0, along_squared = 0;
  for (const Rock& rock : rocks) {
    const double reach = params.radius + params.width / 2 + std::max({rock.radii.x, rock.radii.y, rock.radii.z});
    const Vec3 middle = motion.center - path * 0.5;
    if (length_squared(rock.pos - middle) > (reach + travel / 2) * (reach + travel / 2)) continue;

    const Quat to_rock = conjugate(rock.rot);
    const auto scaled = [&](const Vec3& v) {
      const Vec3 r = to_rock * v;
      return Vec3{r.x / rock.radii.x, r.y / rock.radii.y, r.z / rock.radii.z};
    };
    const int samples = std::clamp(static_cast<int>(std::ceil(travel / 0.02)), 1, 16);
    const Vec3 axle = scaled(frame.axle), ahead = scaled(frame.forward), down = scaled(-frame.up);
    for (int sample = 0; sample < samples; ++sample) {
      const Vec3 hub = motion.prev_center + path * ((sample + 1.0) / samples) - rock.pos;
      const Vec3 hub_scaled = scaled(hub);
      for (int row = 0; row < kRows; ++row) {
        const double w = ((row + 0.5) / kRows - 0.5) * params.width;
        const Vec3 origin = hub_scaled + axle * w;
        const double c = dot(origin, origin) - 1;
        for (int ray = 0; ray < kRays; ++ray) {
          const double angle = ray * (2 * std::numbers::pi / kRays);
          const double sine = std::sin(angle), cosine = std::cos(angle);
          const Vec3 d = ahead * sine + down * cosine;
          const double a = dot(d, d), b = dot(origin, d);
          if (b >= 0) continue;
          const double root = b * b - a * c;
          if (root <= 0) continue;
          const double enter = std::max(0.0, (-b - std::sqrt(root)) / a);
          const float depth = params.radius - static_cast<float>(enter);
          if (depth <= 0) continue;

          const Vec3 outward = frame.forward * sine - frame.up * cosine;
          const Vec3 hit = origin + d * enter;
          const Vec3 normal = rock.rot * Vec3{hit.x / rock.radii.x, hit.y / rock.radii.y, hit.z / rock.radii.z};
          const double facing = std::max(-dot(normal, outward), 0.3 * length(normal));
          const double lateral = std::clamp(dot(normal, frame.axle) / facing, -1.0, 1.0);
          const float pressure = stiffness * (depth + 8 * std::max(0.0f, depth - kRimDepth));
          const double newtons =
              pressure * params.radius * (2 * kPi / kRays) * (params.width / kRows) / static_cast<float>(samples);
          contact.force += (frame.axle * lateral - outward) * newtons;
          contact.at += (outward * enter + frame.axle * w) * newtons;
          contact.load += static_cast<float>(newtons);
          along += enter * sine * newtons;
          along_squared += enter * sine * enter * sine * newtons;
        }
      }
    }
  }
  if (contact.load > 0) {
    contact.at /= contact.load;
    // Exact for the parabolic pressure under a tyre on a flat face.
    const double mean = along / contact.load, variance = along_squared / contact.load - mean * mean;
    contact.length = std::max(0.04f, static_cast<float>(std::sqrt(20 * std::max(0.0, variance))));
    if (contact.load > kMostLoad) {
      contact.force *= kMostLoad / contact.load;
      contact.load = kMostLoad;
    }
  }
  return contact;
}

// A wheel lying on its side has no footprint; it rests on points of its edges.
void lie_on_side(const TireParams& params, TireState& state, const WheelMotion& motion, const WheelFrame& frame,
                 const SoilField& soil, float share, float dt, Sums& sums, TireResult& result) {
  constexpr int kPoints = 12;
  static_assert(2 * kPoints == std::tuple_size_v<decltype(state.edge_shear)>);
  constexpr double kStiffness = 6e4, kDamping = 600, kReach = 0.3;
  const auto height = [&](double x, double z) {
    return static_cast<double>(soil.height(static_cast<float>(motion.center.x + x), static_cast<float>(motion.center.z + z)));
  };
  const Vec3 normal = normalized(Vec3{std::clamp((height(-kReach, 0) - height(kReach, 0)) / (2 * kReach), -1.0, 1.0), 1,
                                      std::clamp((height(0, -kReach) - height(0, kReach)) / (2 * kReach), -1.0, 1.0)});
  const Vec3 spin = frame.axle * static_cast<double>(-motion.omega);
  for (int i = 0; i < 2 * kPoints; ++i) {
    Vec3& shear = state.edge_shear[static_cast<size_t>(i)];
    const double angle = (i / 2) * (2 * std::numbers::pi / kPoints);
    const Vec3 at = (frame.forward * std::sin(angle) + frame.up * std::cos(angle)) * params.radius +
                    frame.axle * (i % 2 ? 0.5 * params.width : -0.5 * params.width);
    const double depth = (height(at.x, at.z) - motion.center.y - at.y) * normal.y;
    if (depth <= 0) {
      shear = {};
      continue;
    }
    const Vec3 v = motion.velocity + cross(spin, at);
    const double closing = dot(v, normal);
    const float load = static_cast<float>(std::max(0.0, kStiffness * std::min(depth, 0.3) - kDamping * closing) * share);
    shear -= normal * dot(shear, normal);
    const Hold hold = hold_against(shear, v - normal * closing, kBaseShear, 0, 1, dt);
    const Vec3 friction = hold.direction * static_cast<double>(params.base_friction * load * hold.mobilised);
    sums.add(at, friction + normal * static_cast<double>(load));
    result.load += load;
    result.spin_torque -= static_cast<float>(dot(cross(at, friction), frame.axle));
    result.spin_damping += params.base_friction * load * params.radius * params.radius * (kShearDamping + dt) * hold.stiffening;
  }
}

// Mud sticks to a turning tread and is thrown off once the centrifugal force beats the adhesion.
struct TreadChange {
  double picked_kg = 0, shed_kg = 0;
};
TreadChange turn_tread(const TireParams& params, TireState& state, float omega, const Cell* under,
                       const Material* material, float touching, float dt) {
  TreadChange change;
  const double capacity = params.tread_capacity_kg();
  const float turns = std::abs(omega) / (2 * kPi);
  float adhesion = 1000;
  if (under) {
    const float sticky = material->cohesion / (material->cohesion + 2000) * saturate(under->moisture / 0.2f);
    const float gained = (1 - state.tread_fill) * saturate(params.tread_stick * sticky * turns * touching * dt);
    state.tread_fill += gained;
    change.picked_kg = gained * capacity;
    adhesion = 0.6f * material->cohesion + 200;
  }
  const float centrifugal = 1700 * params.lug_height * omega * omega * params.radius;
  const float shed = params.tread_clear * std::max(0.0f, centrifugal / adhesion - 1) + 0.02f * turns;
  const float lost = state.tread_fill * (1 - std::exp(-shed * dt));
  state.tread_fill -= lost;
  change.shed_kg = lost * capacity;
  return change;
}

}  // namespace

TireResult step_tire(const TireParams& params, TireState& state, const WheelMotion& motion, SoilField& soil,
                     std::span<const Rock> rocks, float dt) {
  TireResult result;
  if (!is_finite(motion.center) || !is_finite(motion.velocity) || !std::isfinite(motion.omega)) return result;

  const Materials& materials = *params.materials;
  const WheelFrame frame(params.radius, params.width, motion);
  const float omega = motion.omega;
  const float ahead_speed = static_cast<float>(dot(motion.velocity, frame.forward));
  const float side_speed = static_cast<float>(dot(motion.velocity, frame.side));
  const float speed = std::hypot(ahead_speed, side_speed);
  const float heading = ahead_speed >= 0 ? 1.0f : -1.0f;
  const float tread_speed = omega * params.radius;
  Sums sums;

  const Vec3 throw_direction = frame.forward * (omega >= 0 ? -0.77 : 0.77) + Vec3{0, 0.64, 0};
  result.throw_velocity = motion.velocity + throw_direction * (0.7 * std::abs(tread_speed));

  if (frame.upright < 1) {
    lie_on_side(params, state, motion, frame, soil, 1 - frame.upright, dt, sums, result);
  } else {
    state.edge_shear = {};
  }

  Footprint print;
  const bool near_ground = frame.upright > 0 && print.gather(soil, frame);
  const Surroundings& around = print.around;

  const float stiffness = params.pressure * params.carcass;
  const float fresh = 1 + params.fresh_strength * std::exp(-state.contact_time / params.settle_time);
  // Gentle slip shears the soil without churning it. What a wheel throws out on the spot is part of the digging.
  const float churning = state.slip_speed * state.slip_speed / (state.slip_speed + params.dig_threshold) *
                         (params.churn_speed > 0 ? saturate(speed / params.churn_speed) : 1);
  const float churned = 1 / (1 + params.slip_sinkage * churning);
  const SoilState soil_state{params, params.bearing * fresh * churned, speed * speed};

  // Soil in the lane ahead is lower than the ground beside it when the wheel follows a rut.
  const float lane = std::clamp(around.lane - around.at(heading * Footprint::kLaneAhead, 0), -1.0f, 0.3f);
  const auto depth_below = [&](float u, float w, float y) { return around.at(u, w) + std::max(lane, 0.0f) - y; };
  const auto immersion_of = [&](float u, float w, float y) { return around.at(u, w) + lane - y; };

  Displaced displaced;
  float front = 0;
  if (near_ground) {
    const float splash = params.splash_share * smooth((speed - 5) / 15);
    const float bow = params.bow_share * smooth(speed / 0.5f) * (1 - smooth((speed - 5) / 10));
    for (const Footprint::Spot& spot : print.under()) {
      Cell& c = print.cell(spot.index);
      const float overlap = c.base + c.loose - spot.lowest;
      if (overlap <= 0) continue;
      front = std::max(front, heading * spot.u);
      const float limit = c.loose - kFilm;
      if (limit <= 0) continue;
      const Material& m = materials[c.material];
      const float surface = c.base + c.loose;
      const bool entering = heading * spot.u > 0;
      const float lift = entering ? soil_state.lift(c, immersion_of(spot.u, spot.w, spot.lowest)) : 0.0f;
      const float d = squeeze(soil_state, m, stiffness * spot.cosine, overlap,
                              depth_below(spot.u, spot.w, surface), lift, limit, dt);
      if (d < kSmallestSqueeze) continue;

      const double before = mass_of(c);
      const float most = densest(m, c);
      const float compacting = 0.5f * saturate((most - c.density) / (0.1f * c.density));
      const float thinner = c.loose - d;
      const float density = std::min(most, c.density * (thinner + compacting * d) / thinner);
      Cell& real = soil.wake(print.cell_x(spot.index), print.cell_z(spot.index));
      real.loose = c.loose = thinner;
      real.density = c.density = density;
      displaced.add(spot.u, spot.w, before - mass_of(c), entering ? bow : 0.0f, entering ? splash * wetness(c) : 0.0f, c);
    }
    print.refresh();
  }

  // Pressures on the tyre, and how much of them can hold a shearing tread.
  constexpr int kAngles = 24, kRows = 5;
  constexpr float kRowSpacing = 0.04f;
  float grip = 0, grip_cos = 0, grip_sin = 0, grip_u = 0, grip_shear = 0;
  float load = 0, length_touched = 0, soil_area = 0, wet_cohesion = 0;
  Vec3 elastic;
  float pressure_moment_f = 0, pressure_moment_up = 0;
  const float tread_factor = 1 - params.packed_loss * state.tread_fill;
  if (near_ground) {
    const float closing = std::clamp(static_cast<float>(-dot(motion.velocity, around.normal)), -3.0f, 3.0f);
    const float widest = std::asin(std::min(print.reach() / params.radius, 0.98f));
    const float angle_step = 2 * widest / kAngles;
    const float patch = params.radius * angle_step * params.width / kRows;
    float vertical_stiffness = 0;
    for (int i = 0; i < kAngles; ++i) {
      const float angle = (static_cast<float>(i) + 0.5f) * angle_step - widest;
      const float sine = std::sin(angle), cosine = std::cos(angle);
      const float u = params.radius * sine;
      float surface[kRows];
      for (int j = 0; j < kRows; ++j) {
        surface[j] = print.surface(u, frame.lateral(static_cast<float>(j - 2) * kRowSpacing, cosine));
      }
      // Slope of the ground across the tread, measured from the wheel, which may lean itself.
      const float tilt = std::clamp((2 * (surface[4] - surface[0]) + surface[3] - surface[1]) / (10 * kRowSpacing) -
                                        frame.tilt_sin / frame.tilt_cos,
                                    -0.7f, 0.7f);
      bool touching = false;
      for (int j = 0; j < kRows; ++j) {
        const float w = static_cast<float>(j - 2) * kRowSpacing;
        const float tread = frame.bottom(w, cosine);
        const float overlap = surface[j] - tread;
        if (overlap <= 0) continue;
        touching = true;
        const float squeeze_depth = overlap + params.damping * closing;
        const float stiffer = 1 + 8 * std::max(0.0f, overlap - 0.12f) / overlap;
        const float pressure = std::max(0.0f, stiffness * stiffer * cosine * squeeze_depth);
        const float newtons = pressure * patch;
        load += newtons * cosine;
        vertical_stiffness += stiffness * stiffer * cosine * cosine * patch;
        elastic += frame.up * (newtons * cosine) - frame.forward * (newtons * sine) -
                   frame.axle * (newtons * cosine * tilt);
        const float arm = w * params.width / (kRows * kRowSpacing);
        pressure_moment_f -= newtons * cosine * arm;
        pressure_moment_up -= newtons * sine * arm;

        const Cell& c = print.nearest(u, frame.lateral(w, cosine));
        const Material& m = materials[c.material];
        const float bearing = soil_state.bearing(m, depth_below(u, w, surface[j]));
        const float lift = heading * u > 0 ? soil_state.lift(c, immersion_of(u, w, tread)) : 0.0f;
        const float on_base = std::max(0.0f, pressure - bearing - lift) * saturate(1 - (c.loose - kFilm) / 0.02f);
        const float on_soil = pressure - on_base;
        const float held = on_soil * (1 - lift / (bearing + lift + 1.0f));
        const float covered = saturate(c.loose / (2 * kFilm)) * saturate(pressure / 2000);
        const float bite = saturate(c.loose / std::max(params.lug_height, kFilm));
        const float lugs = params.lug_grip + params.wet_grip * softness(c);
        const float cohesive = std::min(lugs * m.cohesion * bite, params.cohesion_share * held);
        const float soil_grip = (cohesive + held * std::tan(m.friction)) * tread_factor * patch;
        const float base_grip = params.base_friction * on_base * (1 - 0.3f * state.tread_fill) * patch;
        const float both = soil_grip + base_grip;
        grip += both;
        grip_cos += both * cosine;
        grip_sin += both * sine;
        grip_u += both * u;
        grip_shear += soil_grip * m.shear_k + base_grip * kBaseShear;
        soil_area += covered * patch;
        wet_cohesion += covered * patch * m.cohesion * wetness(c);
      }
      if (touching) length_touched += params.radius * angle_step;
    }
    const float stiffest = 0.3f * params.wheel_mass / (dt * dt);
    const float softened = std::min({1.0f, stiffest / (vertical_stiffness + 1), kMostLoad / (load + 1)});
    const float share = softened * frame.upright;
    for (float* value : {&load, &grip, &grip_cos, &grip_sin, &grip_u, &grip_shear, &pressure_moment_f,
                         &pressure_moment_up}) {
      *value *= share;
    }
    elastic *= share;
    sums.force += elastic;
    sums.moment += frame.forward * pressure_moment_f + frame.up * pressure_moment_up;
  }

  const RockContact rock = rocks.empty() ? RockContact{} : touch_rocks(params, motion, frame, rocks, stiffness);
  sums.add(rock.at, rock.force);
  const float rock_load = static_cast<float>(length(rock.force));
  result.load += load + rock_load;

  const float touched = std::max(length_touched, rock_load > 0 ? 0.08f : 0.0f);
  if (touched <= 0 || result.load <= 0) {
    state.shear = {};
  } else {
    const Vec3 uphill = normalized(frame.forward + Vec3{0, around.slope_u, 0});
    const Vec3 sideways = normalized(frame.side + Vec3{0, around.slope_w, 0});
    const Vec3 slide = frame.forward * (dot(motion.velocity, uphill) - static_cast<double>(tread_speed)) +
                       frame.side * dot(motion.velocity, sideways);
    state.slip_speed = static_cast<float>(length(slide));
    const float shear_k = grip_shear / (grip + 1e-3f) + 1e-4f;
    const Hold hold = hold_against(state.shear, slide, shear_k, tread_speed, touched, dt);
    const float along = static_cast<float>(dot(hold.direction, frame.forward)) * hold.mobilised;
    const float across = static_cast<float>(dot(hold.direction, frame.side)) * hold.mobilised;

    sums.force += frame.forward * static_cast<double>(along * grip_cos) + frame.up * static_cast<double>(along * grip_sin);
    sums.force += sideways * static_cast<double>(across * grip);
    sums.moment += frame.forward * static_cast<double>(-across * grip_cos * params.radius) -
                   frame.up * static_cast<double>(across * grip_u);
    result.spin_torque -= along * grip * params.radius;

    if (rock_load > 0) {
      const float rock_grip = params.rock_friction * rock_load * (1 - 0.4f * state.tread_fill);
      const Vec3 normal = rock.force / static_cast<double>(rock_load);
      const Vec3 spin = frame.axle * static_cast<double>(-omega);
      Vec3 rub = motion.velocity + cross(spin, rock.at);
      rub -= normal * dot(rub, normal);
      state.rock_shear -= normal * dot(state.rock_shear, normal);
      const Hold rock_hold = hold_against(state.rock_shear, rub, kBaseShear, tread_speed, rock.length, dt);
      const Vec3 friction = rock_hold.direction * static_cast<double>(rock_grip * rock_hold.mobilised);
      sums.add(rock.at, friction);
      result.spin_torque += static_cast<float>(-dot(cross(rock.at, friction), frame.axle));
      result.spin_damping += rock_grip * params.radius * params.radius * (kShearDamping + dt) * rock_hold.stiffening;
    }
    result.spin_damping += grip * params.radius * params.radius * (kShearDamping + dt) * hold.stiffening;
    result.spin_torque -= params.rolling_resistance * result.load * params.radius * omega / (std::abs(omega) + 0.5f);
  }
  if (touched <= 0) state.slip_speed = 0;
  if (rock_load <= 0) state.rock_shear = {};

  const float bottom = frame.bottom(0, 1);
  state.sinkage = near_ground ? std::max(0.0f, around.at(0, 0) - bottom) : 0.0f;

  if (near_ground && length_touched > 0) {
    // Rut walls and the soil the flank of the tyre has to push aside.
    const float side_shear = static_cast<float>(dot(state.shear, frame.side)) + side_speed * kShearDamping;
    const float side = side_shear >= 0 ? 1.0f : -1.0f;
    constexpr int kStations = 6;
    const float spacing = 2 * std::max(front, 0.1f) / kStations;
    const float mobilised = 1 - std::exp(-std::abs(side_shear) / kWallShear);
    // A fast tyre climbs onto the soil beside it instead of throwing all of it aside at its own speed.
    const float side_squared = side_speed * side_speed;
    const float pushed_squared = side_squared / (1 + side_squared / (params.wall_speed * params.wall_speed));
    for (int i = 0; i < kStations && mobilised > 1e-4f; ++i) {
      const float u = (static_cast<float>(i) + 0.5f - kStations / 2.0f) * spacing;
      const float cosine = std::sqrt(std::max(0.0f, 1 - u * u / (params.radius * params.radius)));
      const float edge = frame.bottom(0, cosine);
      const Cell& c = print.nearest(u, frame.lateral(side * (frame.half_width + 0.05f), cosine));
      const float wall = std::clamp(c.base + c.loose - edge, 0.0f, params.radius);
      if (wall < 0.005f) continue;
      const Material& m = materials[c.material];
      const float sine = std::sin(m.friction);
      const float passive = (1 + sine) / (1 - sine);
      const float per_metre = 0.5f * c.density * (kGravity * wall * passive + pushed_squared) * wall +
                              2 * m.cohesion * wall * std::sqrt(passive);
      const float newtons = params.wall_grip * per_metre * spacing * mobilised * frame.upright;
      sums.add(frame.forward * static_cast<double>(u) - Vec3{0, params.radius * 0.7, 0},
               frame.side * static_cast<double>(-side * newtons));
    }

    // Soil thrown aside takes its momentum from the wheel.
    const Cell& entering = print.nearest(heading * front, 0);
    const float ploughed = std::clamp(immersion_of(0, 0, bottom), 0.0f, std::max(0.0f, around.lane_loose));
    if (speed > 0.01f) {
      // Fast tyres leave the soil behind before it has picked up their full speed.
      const float carried = speed / (1 + speed * speed / (params.plough_speed * params.plough_speed));
      const float newtons = params.plough_drag * 0.5f * entering.density * (1 + entering.moisture) * wetness(entering) *
                            carried * params.width * ploughed * frame.upright;
      sums.add({0, -0.7 * params.radius, 0},
               (frame.forward * static_cast<double>(ahead_speed) + frame.side * static_cast<double>(side_speed)) *
                   static_cast<double>(-newtons));
    }
  }

  // Wet soil that has settled against the tyre holds it until it has moved a few centimetres.
  if (length_touched > 0) {
    state.contact_time = (state.contact_time + dt) / (1 + dt * speed / length_touched);
    const float formed = params.suction * wet_cohesion;
    const float stirred = state.slip_speed / 0.1f;
    state.suction += (formed - state.suction) * dt / params.suction_time;
    state.suction /= 1 + dt * stirred;
  } else {
    state.contact_time = 0;
  }
  if (state.suction > 0) {
    state.pull += motion.velocity * static_cast<double>(dt);
    state.pull.y = std::max(state.pull.y, 0.0);
    const double pulled = length(state.pull);
    if (pulled > params.suction_release) {
      result.suction_released = state.suction;
      state.suction = 0;
      state.pull = {};
    } else {
      Vec3 upward = motion.velocity;
      upward.y = std::max(upward.y, 0.0);
      const Vec3 loaded = state.pull + upward * static_cast<double>(kShearDamping);
      const double distance = length(loaded);
      const double hold = state.suction * std::min(1.0, distance / (0.4 * params.suction_release));
      sums.force -= loaded * (hold / (distance + 1e-9));
    }
  } else {
    state.pull = {};
  }

  // Digging.
  const Cell* under = nullptr;
  if (near_ground && length_touched > 0) {
    under = &print.nearest(0, 0);
    result.material = under->material;
    result.moisture = under->moisture;
  }
  const bool on_soil = under && soil_area > 0 && under->loose > 0;
  const Material* material = under ? &materials[under->material] : nullptr;
  const TreadChange tread = turn_tread(params, state, omega, on_soil ? under : nullptr, material,
                                       saturate(soil_area / 0.05f), dt);
  double taken = 0;
  if (on_soil) {
    const float cutting = std::min(state.slip_speed, std::abs(tread_speed));
    const float effective = cutting * cutting / (cutting + params.dig_threshold);
    const float volume = params.dig_efficiency * params.void_share * params.lug_height * params.width * effective *
                         (1 - 0.8f * state.tread_fill) / (1 + material->cohesion / params.dig_cohesion) *
                         saturate(soil_area / (0.15f * params.width));
    const double wanted = static_cast<double>(volume) * under->density * dt + tread.picked_kg;
    double overlaps = 0;
    for (const Footprint::Spot& spot : print.under()) overlaps += std::max(0.0f, print.overlap(spot));
    if (overlaps > 0 && wanted > 0) {
      for (const Footprint::Spot& spot : print.under()) {
        const double share = std::max(0.0f, print.overlap(spot)) / overlaps;
        if (share > 0) taken += soil.remove(print.cell_x(spot.index), print.cell_z(spot.index), wanted * share);
      }
    }
  }
  if (taken < tread.picked_kg) {
    const double capacity = params.tread_capacity_kg();
    const float missing = static_cast<float>((tread.picked_kg - taken) / capacity);
    state.tread_fill = std::max(0.0f, state.tread_fill - missing);
  }
  result.removed_kg = std::max(0.0, taken - tread.picked_kg) + tread.shed_kg;
  const float exit = length_touched > 0 ? std::max(front, 0.1f) : 0.0f;
  result.throw_position = motion.center + frame.forward * static_cast<double>(omega >= 0 ? -exit : exit) -
                          frame.up * std::sqrt(std::max(0.0f, params.radius * params.radius - exit * exit));

  if (near_ground) {
    for (int side = 0; side < 2; ++side) {
      const double direction = side == 0 ? -1 : 1;
      Splash& s = result.splash[side];
      s.kg = displaced.splash(side);
      if (s.kg <= 0) continue;
      const Vec3 at = frame.forward * static_cast<double>(heading * front) + frame.side * (direction * (frame.half_width + 0.05));
      s.position = motion.center + at;
      s.position.y = around.at(heading * front, 0);
      s.velocity = motion.velocity * 0.4 + frame.side * (direction * 0.35 * speed) + Vec3{0, 0.25 * speed, 0};
    }
    displaced.lay(soil, materials, frame, heading * (front + 0.05f));
  }

  result.force = sums.force;
  result.moment = sums.moment - frame.axle * dot(sums.moment, frame.axle);
  return result;
}

}  // namespace dt
