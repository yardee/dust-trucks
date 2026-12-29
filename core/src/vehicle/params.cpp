#include "vehicle/params.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace dt {

namespace {

constexpr float kDegree = static_cast<float>(M_PI / 180);
constexpr float kPerRpm = static_cast<float>(M_PI / 30);

struct Property {
  const char* section;  // of the vehicle file, empty for its top level, null when the value is not in the file
  const char* key;
  float& (*in)(VehicleParams&);
  float to_si, min, max;
  bool slider;
};

#define FIELD(member) [](VehicleParams& p) -> float& { return p.member; }
constexpr Property kProperties[] = {
    {"", "mass_kg", FIELD(mass), 1, 400, 20000, true},
    {"", "width_m", FIELD(width), 1, 1, 4, false},
    {"", "wheelbase_m", FIELD(wheelbase), 1, 1.5f, 8, false},
    {"", "center_of_mass_height_m", FIELD(center_height), 1, 0.3f, 2.5f, false},
    {"", "front_weight_share", FIELD(front_weight), 1, 0.3f, 0.7f, false},
    {"", "clearance_m", FIELD(clearance), 1, 0.1f, 1, false},
    {"", "steer_angle_deg", FIELD(steer_angle), kDegree, 5, 50, true},
    {"", "drag_area_m2", FIELD(drag_area), 1, 0, 10, true},
    {"wheel", "mass_kg", FIELD(tire.wheel_mass), 1, 10, 500, false},
    {"wheel", "spin_inertia_kg_m2", FIELD(wheel_inertia), 1, 0.5f, 200, false},
    {"wheel", "pressure_bar", FIELD(tire.pressure), 1e5f, 0.5f, 4, false},
    {"wheel", "width_m", FIELD(tire.width), 1, 0.15f, 0.6f, false},
    {"wheel", "wet_grip", FIELD(tire.wet_grip), 1, 0, 8, false},
    {"wheel", "packed_loss", FIELD(tire.packed_loss), 1, 0, 1, false},
    {"wheel", "slip_sinkage", FIELD(tire.slip_sinkage), 1, 0, 2, false},
    {"wheel", "churn_speed", FIELD(tire.churn_speed), 1, 0, 10, false},
    {"suspension", "travel_m", FIELD(suspension.travel), 1, 0.1f, 0.8f, false},
    {"suspension", "spring_kn_m", FIELD(suspension.spring), 1000, 5, 500, true},
    {"suspension", "progression", FIELD(suspension.progression), 1, 0, 5, true},
    {"suspension", "bump_damping_kn_s_m", FIELD(suspension.bump_damping), 1000, 0, 50, true},
    {"suspension", "rebound_damping_kn_s_m", FIELD(suspension.rebound_damping), 1000, 0, 50, true},
    {"suspension", "bump_zone_m", FIELD(suspension.bump_zone), 1, 0.01f, 0.4f, true},
    {"suspension", "bump_zone_damping", FIELD(suspension.bump_zone_damping), 1, 0, 10, true},
    {"suspension", "bump_stop_m", FIELD(suspension.bump_stop), 1, 0.02f, 0.2f, true},
    {"suspension", "bump_stop_kn", FIELD(suspension.bump_stop_force), 1000, 1, 500, true},
    {"suspension", "front_anti_roll_kn_m", FIELD(suspension.anti_roll[0]), 1000, 0, 200, true},
    {"suspension", "rear_anti_roll_kn_m", FIELD(suspension.anti_roll[1]), 1000, 0, 200, true},
    {"drivetrain", "power_kw", FIELD(drivetrain.power), 1000, 20, 1500, true},
    {"drivetrain", "efficiency", FIELD(drivetrain.efficiency), 1, 0.5f, 1, true},
    {"drivetrain", "engine_inertia_kg_m2", FIELD(drivetrain.engine_inertia), 1, 0.05f, 5, true},
    {"drivetrain", "limit_rpm", FIELD(drivetrain.limit), kPerRpm, 1500, 12000, false},
    {"drivetrain", "reverse", FIELD(drivetrain.reverse), 1, 1, 10, false},
    {"drivetrain", "shift_time_s", FIELD(drivetrain.shift_time), 1, 0.02f, 1, true},
    {"drivetrain", "low_range", FIELD(drivetrain.low_range), 1, 1, 5, true},
    {"drivetrain", "front_torque_share", FIELD(drivetrain.front_share), 1, 0, 1, true},
    {nullptr, "limited_slip", FIELD(drivetrain.limited_slip), 1, 0, 1, true},
    {nullptr, "differential_preload_nm", FIELD(drivetrain.preload), 1, 0, 2000, true},
    {"brakes", "torque_nm", FIELD(drivetrain.brake_torque), 1, 500, 1e5f, true},
    {"brakes", "front_share", FIELD(drivetrain.brake_front_share), 1, 0, 1, true},
    {"brakes", "handbrake_nm", FIELD(drivetrain.handbrake_torque), 1, 0, 1e5f, true},
    {nullptr, "floor_stiffness_mpa_m", FIELD(underbody.stiffness), 1e6f, 0.2f, 2, true},
    {nullptr, "floor_damping_s", FIELD(underbody.damping), 1, 0, 0.05f, true},
    {nullptr, "floor_bearing", FIELD(underbody.bearing), 1, 0.1f, 5, true},
    {nullptr, "floor_adhesion", FIELD(underbody.adhesion), 1, 0, 2, true},
    {nullptr, "floor_friction", FIELD(underbody.friction), 1, 0, 1.5f, true},
    {nullptr, "floor_viscous", FIELD(underbody.viscous), 1, 0, 100, true},
    {nullptr, "floor_sink_damping", FIELD(underbody.sink_damping), 1000, 0, 300, true},
    {nullptr, "floor_lift", FIELD(underbody.lift), 1, 0, 0.5f, true},
    {nullptr, "floor_plough_drag", FIELD(underbody.plough_drag), 1, 0, 0.5f, true},
};
#undef FIELD

std::string path_of(const Property& p) {
  return *p.section ? std::string(p.section) + "." + p.key : std::string(p.key);
}

[[noreturn]] void out_of_range(const std::string& path, float min, float max) {
  throw std::runtime_error(path + " must be from " + std::to_string(min) + " to " + std::to_string(max));
}

float in_range(const Json& value, const std::string& path, float min, float max) {
  const double number = value.number();
  if (!(number >= min && number <= max)) out_of_range(path, min, max);
  return static_cast<float>(number);
}

std::string slider_id(const Property& p) {
  // Two keys carry the same name in different sections.
  const bool brake = p.section && std::string_view(p.section) == "brakes";
  return std::string("vehicle.") + (brake && std::string_view(p.key) != "handbrake_nm" ? "brake_" : "") + p.key;
}

}  // namespace

float DrivetrainParams::engine_torque(float speed) const {
  float torque = curve.back().torque;
  if (speed <= curve.front().speed) {
    torque = curve.front().torque;
  } else {
    for (size_t i = 1; i < curve.size(); ++i) {
      if (speed > curve[i].speed) continue;
      const TorquePoint &a = curve[i - 1], &b = curve[i];
      torque = a.torque + (b.torque - a.torque) * (speed - a.speed) / (b.speed - a.speed);
      break;
    }
  }
  return torque * power;
}

void VehicleParams::add_tunables(Tuning& tuning) {
  tuned_.clear();
  for (const Property& p : kProperties) {
    if (p.slider) tuned_.push_back(tuning.add(slider_id(p), "vehicle", p.in(*this) / p.to_si, p.min, p.max));
  }
  tire.add_tunables(tuning);
}

void VehicleParams::apply_tuning() {
  size_t next = 0;
  for (const Property& p : kProperties) {
    if (p.slider && next < tuned_.size()) p.in(*this) = *tuned_[next++] * p.to_si;
  }
  tire.apply_tuning();
}

VehicleParams load_vehicle(const Json& document) {
  VehicleParams params;
  for (const Property& p : kProperties) {
    if (!p.section) continue;
    const Json& section = *p.section ? document[p.section] : document;
    p.in(params) = in_range(section[p.key], path_of(p), p.min, p.max) * p.to_si;
  }
  params.tire.radius = in_range(document["wheel"]["diameter_m"], "wheel.diameter_m", 0.4f, 2.5f) / 2;

  const Json& inertia = document["inertia_kg_m2"];
  params.inertia = {in_range(inertia["pitch"], "inertia_kg_m2.pitch", 50, 1e6f),
                    in_range(inertia["yaw"], "inertia_kg_m2.yaw", 50, 1e6f),
                    in_range(inertia["roll"], "inertia_kg_m2.roll", 50, 1e6f)};
  if (params.sprung_mass() < 0.5f * params.mass) throw std::runtime_error("wheel.mass_kg is too large for mass_kg");
  if (params.suspension.bump_stop >= params.suspension.travel) {
    throw std::runtime_error("suspension.bump_stop_m must be less than suspension.travel_m");
  }

  DrivetrainParams& drive = params.drivetrain;
  const Json& train = document["drivetrain"];
  drive.lockable = train["lockable_differentials"].boolean();

  const Json& curve = train["torque_curve"];
  if (curve.size() < 2) throw std::runtime_error("drivetrain.torque_curve needs at least two points");
  for (size_t i = 0; i < curve.size(); ++i) {
    const std::string path = "drivetrain.torque_curve[" + std::to_string(i) + "]";
    const float speed = in_range(curve[i][0], path, 0, 15000) * kPerRpm;
    if (i > 0 && speed <= drive.curve.back().speed) throw std::runtime_error(path + " must have a higher speed than the one before");
    drive.curve.push_back({speed, in_range(curve[i][1], path, 0, 1e5f)});
  }
  // The file gives the shape of the curve; its peak follows from the power.
  float peak = 0;
  for (size_t i = 1; i < drive.curve.size(); ++i) {
    const auto a = drive.curve[i - 1], b = drive.curve[i];
    for (int k = 0; k <= 20; ++k) {
      const float share = static_cast<float>(k) / 20;
      peak = std::max(peak, (a.speed + (b.speed - a.speed) * share) * (a.torque + (b.torque - a.torque) * share));
    }
  }
  if (peak <= 0) throw std::runtime_error("drivetrain.torque_curve must reach above zero");
  for (auto& point : drive.curve) point.torque /= peak;

  // The top gear reaches the limiter at the top speed.
  const float top_speed = in_range(train["top_speed_kmh"], "drivetrain.top_speed_kmh", 20, 400) / 3.6f;
  const float top_ratio = drive.limit * params.tire.radius / top_speed;
  const Json& gears = train["gears"];
  if (gears.size() < 1 || gears.size() > 12) throw std::runtime_error("drivetrain.gears must hold 1 to 12 ratios");
  for (size_t i = 0; i < gears.size(); ++i) {
    const std::string path = "drivetrain.gears[" + std::to_string(i) + "]";
    const float gear = in_range(gears[i], path, 0.2f, 20) * top_ratio;
    if (i > 0 && gear >= drive.gears.back()) throw std::runtime_error(path + " must be lower than the one before");
    drive.gears.push_back(gear);
  }
  const float last = static_cast<float>(gears[gears.size() - 1].number());
  for (float& gear : drive.gears) gear /= last;
  drive.reverse *= top_ratio / last;
  return params;
}

VehicleParams load_vehicle(const std::string& path) {
  const Json document = load_json_file(path);
  try {
    return load_vehicle(document);
  } catch (const JsonError&) {
    throw;
  } catch (const std::runtime_error& e) {
    throw std::runtime_error(path + ": " + e.what());
  }
}

}  // namespace dt
