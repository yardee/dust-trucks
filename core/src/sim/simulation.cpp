#include "sim/simulation.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <stdexcept>

#include "base/json.h"
#include "sim/hash.h"

namespace dt {

namespace {

constexpr double kFarthest = 20000;       // m from the origin, beyond it a float cannot place a wheel on the grid
constexpr uint64_t kSecondPress = 3 * Simulation::kRate;
constexpr float kFullSuction = 1500;      // N, released with the loudest sound
constexpr float kStirred = 1.6f;          // kg/s of mud per m/s of slip in a hole, for the picture only
constexpr float kWet = 0.2f;              // moisture above which soil sprays as mud
constexpr float kSpraySmoothing = 0.03f;  // s

std::string materials_path(const SimConfig& c) { return c.data_dir + "/materials.json"; }
std::string world_path(const SimConfig& c) { return c.data_dir + "/worlds/" + c.world + ".json"; }
std::string vehicle_path(const SimConfig& c) { return c.data_dir + "/vehicles/" + c.vehicle + ".json"; }

// The hosts rely on the numbers of the materials.
Materials checked_materials(const std::string& path) {
  constexpr const char* kNames[DT_MATERIAL_COUNT] = {"sand", "wet_mud", "firm_mud", "gravel"};
  Materials materials = load_materials(path);
  for (int i = 0; i < DT_MATERIAL_COUNT; ++i) {
    if (i < materials.size() && materials[i].name == kNames[i]) continue;
    throw std::runtime_error(path + ": materials[" + std::to_string(i) + "].name must be " + kNames[i]);
  }
  if (materials.size() > DT_MATERIAL_COUNT) {
    throw std::runtime_error(path + ": materials must hold " + std::to_string(DT_MATERIAL_COUNT) + " entries");
  }
  return materials;
}

VehicleParams vehicle_params(const SimConfig& config, const Materials& materials) {
  VehicleParams params = load_vehicle(vehicle_path(config));
  params.tire.materials = &materials;
  return params;
}

EngineSound engine_of(const SimConfig& config) {
  const Json vehicle = load_json_file(vehicle_path(config));
  vehicle["name"].string();
  const std::string name = vehicle["engine_sound"].string();
  try {
    return load_engine_sound(config.data_dir + "/engine_sounds.json", name);
  } catch (const std::runtime_error& e) {
    throw std::runtime_error(vehicle_path(config) + ": engine_sound: " + e.what());
  }
}

float finite_or_zero(float v) { return std::isfinite(v) ? std::clamp(v, -1.0f, 1.0f) : 0.0f; }

double heading_of(const Quat& rotation) {
  Vec3 forward = rotation * Vec3{0, 0, -1};
  // Standing on its nose or tail, the truck gets the direction of its roof or floor.
  if (std::hypot(forward.x, forward.z) < 0.3) forward = rotation * Vec3{0, forward.y > 0 ? -1.0 : 1.0, 0};
  return std::atan2(-forward.x, -forward.z);
}

float saturate(float v) { return std::clamp(v, 0.0f, 1.0f); }

}  // namespace

uint64_t data_fingerprint(const SimConfig& config) {
  Hasher hash;
  for (const std::string& path : {materials_path(config), world_path(config), vehicle_path(config)}) {
    std::ifstream file(path, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    if (!file) throw std::runtime_error(path + ": cannot read the file");
    hash.add(text);
  }
  return hash.value;
}

Simulation::Simulation(const SimConfig& config)
    : materials_(checked_materials(materials_path(config))),
      world_(std::make_shared<const World>(load_world(world_path(config), materials_, config.seed))),
      soil_(materials_, *world_, tuning_),
      vehicle_(vehicle_params(config, materials_), tuning_),
      clods_(materials_, tuning_, config.seed),
      shaper_(tuning_),
      camera_(tuning_),
      audio_levels_(tuning_),
      engine_sound_(engine_of(config)),
      rumble_low_strength_(tuning_.add("rumble.low", "rumble", 1, 0, 2)),
      rumble_high_strength_(tuning_.add("rumble.high", "rumble", 1, 0, 2)) {
  materials_.add_tunables(tuning_);
  // Sliders round their values, so apply them from the start and not only after the first change.
  materials_.apply_tuning();
  vehicle_.apply_tuning();
  vehicle_.reset(world_->start(), 0);
  camera_pose_ = camera_.step({.position = truck().body.position, .rotation = truck().body.rotation, .velocity = {},
                               .cut = true, .ground_height = {}}, kDt);
}

bool Simulation::set_tunable(int index, float value) {
  if (index < 0 || index >= tuning_.count() || !tuning_.set(tuning_.at(index).id, value)) return false;
  materials_.apply_tuning();
  vehicle_.apply_tuning();
  return true;
}

double Simulation::ground_under_truck(const Vec3& at) const {
  const double side = vehicle_.params().width / 2, along = vehicle_.params().wheelbase / 2;
  const Quat turn = Quat::from_axis_angle({0, 1, 0}, heading_of(truck().body.rotation));
  double ground = -1e9;
  for (const double x : {-side, 0.0, side}) {
    for (const double z : {-along, 0.0, along}) {
      const Vec3 p = at + turn * Vec3{x, 0, z};
      ground = std::max<double>(ground, soil_.height(static_cast<float>(p.x), static_cast<float>(p.z)));
    }
  }
  for (const Rock& rock : world_->rocks()) {
    const double size = std::max(rock.radii.x, rock.radii.z);
    if (std::hypot(rock.pos.x - at.x, rock.pos.z - at.z) < std::hypot(side, along) + size) {
      ground = std::max(ground, rock.pos.y + size);
    }
  }
  return ground;
}

void Simulation::return_soil() {
  for (const WheelState& wheel : truck().wheel) {
    const double kg = tread_mass(vehicle_.params().tire, wheel.tire);
    soil_.deposit(static_cast<float>(wheel.center.x), static_cast<float>(wheel.center.z), kg, wheel.material, wheel.moisture);
  }
}

void Simulation::put_truck(Vec3 pos, float heading) {
  return_soil();
  vehicle_.reset(pos, heading);
  spray_ = {};
  cut_ = true;
}

void Simulation::press_reset() {
  // The first press puts the truck on its wheels where it is, a second one soon after takes it to the start.
  const bool again = was_reset_ && ticks_ - last_reset_ < kSecondPress;
  was_reset_ = !again;
  last_reset_ = ticks_;
  if (again) {
    Vec3 start = world_->start();
    start.y = soil_.height(static_cast<float>(start.x), static_cast<float>(start.z));
    put_truck(start, 0);
    return;
  }
  Vec3 here = truck().body.position;
  here.y = ground_under_truck(here);
  put_truck(here, static_cast<float>(heading_of(truck().body.rotation)));
}

void Simulation::tick(const dt_input& input) {
  cut_ = false;
  float sunk = 0;
  for (const WheelState& wheel : truck().wheel) sunk += wheel.tire.sinkage / 4;
  DriveInput drive = shaper_.step(input, {truck().forward_speed, static_cast<float>(length(truck().body.velocity)), sunk}, kDt);
  if (drive.reset) press_reset();
  // The gearbox refuses reverse while rolling forward, so the throttle slows the truck down first.
  if (drive.reverse && truck().forward_speed > 1) {
    drive.brake = std::max(drive.brake, drive.throttle);
    drive.throttle = 0;
  }
  vehicle_.step(drive, soil_, world_->rocks(), kDt);

  for (int i = 0; i < 4; ++i) {
    const WheelState& wheel = truck().wheel[static_cast<size_t>(i)];
    for (int k = 0; k < 3; ++k) {
      const Thrown& t = wheel.thrown[static_cast<size_t>(k)];
      thrown_ += t.kg;
      clods_.emit(3 * i + k, t.kg, t.position, t.velocity, t.material, t.moisture, soil_);
    }
  }
  clods_.step(soil_, kDt);

  const Body& body = truck().body;
  const bool lost = !is_finite(body.position) || !is_finite(body.velocity) || !is_finite(body.spin) ||
                    !std::isfinite(dot(body.rotation, body.rotation)) || std::abs(body.position.x) > kFarthest ||
                    std::abs(body.position.z) > kFarthest;
  if (lost) {
    vehicle_.reset(world_->start(), 0);
    cut_ = true;
  }

  ++ticks_;
  if (ticks_ % kSoilInterval == 0) soil_.relax(static_cast<double>(kSoilInterval) / kRate, body.position);

  camera_pose_ = camera_.step(
      {.position = body.position, .rotation = body.rotation, .velocity = body.velocity,
       .look_x = finite_or_zero(input.look_x), .look_y = finite_or_zero(input.look_y), .next_view = drive.next_camera,
       .cut = cut_,
       .ground_height = [this](double x, double z) -> double {
         return soil_.height(static_cast<float>(x), static_cast<float>(z));
       }},
      kDt);
  update_effects();
}

void Simulation::update_effects() {
  const VehicleState& state = truck();
  const float speed = static_cast<float>(length(state.body.velocity));
  const float width = vehicle_.params().tire.width;
  const float share = kDt / kSpraySmoothing;
  float churning = 0, rattling = 0;

  for (size_t i = 0; i < 4; ++i) {
    const WheelState& wheel = state.wheel[i];
    suction_release_[i] = saturate(wheel.suction_released / kFullSuction);
    const bool dry = wheel.moisture < kWet, wading = wheel.water_depth > 0.01f && wheel.contact;
    for (size_t k = 0; k < 3; ++k) {
      SprayEmitter& e = spray_[3 * i + k];
      const Thrown& t = wheel.thrown[k];
      float flow = static_cast<float>(t.kg) / kDt;
      if (t.kg > 0) {
        e.position = t.position;
        e.velocity = t.velocity;
        e.kind = t.moisture < kWet ? DT_SPRAY_DUST : DT_SPRAY_MUD;
        e.size = k == 0 ? 0.5f * width : 0.3f * width;
      } else if (k == 0 && wheel.contact && (dry || wading)) {
        e.position = wheel.center - Vec3{0, vehicle_.params().tire.radius, 0};
        e.velocity = wheel.velocity * 0.3 + Vec3{0, 0.05 * speed, 0};
        e.kind = DT_SPRAY_DUST;
        e.size = 0.5f * width;
      }
      if (k == 0 && !dry && wheel.contact && e.kind == DT_SPRAY_MUD) {
        // A wheel that has dug down to the firm base flings about what keeps running back into its hole.
        const float stirred = kStirred * std::min(wheel.tire.slip_speed, 14.0f) * saturate(wheel.tire.sinkage / 0.2f - 0.5f);
        if (!(t.kg > 0)) e.position += e.carrier * static_cast<double>(kDt);
        flow = std::max(flow, stirred);
      }
      if (k == 0 && wheel.contact && dry) {
        // Rolling alone raises dust, more the faster and the heavier.
        flow += 0.0006f * speed * speed * saturate(wheel.load / 5000);
      }
      if (k == 0 && wading) {
        flow = 1000 * wheel.water_depth * width * speed * 0.3f;
        e.kind = DT_SPRAY_WATER;
      }
      e.carrier = wheel.velocity;
      e.flow += (flow - e.flow) * share;
    }
    if (!wheel.contact) continue;
    const float slip = wheel.tire.slip_speed;
    churning += saturate(slip / 10) * saturate(wheel.tire.sinkage / 0.2f) / 4;
    const bool rough = wheel.material == DT_MATERIAL_GRAVEL || wheel.material == DT_MATERIAL_SAND;
    rattling += saturate((rough ? 0.02f : 0.005f) * speed + 0.03f * slip) / 4;
  }
  rumble_low_ = std::max({state.impact, 0.6f * churning, rumble_low_ * std::exp(-kDt / 0.12f)});
  rumble_high_ += (rattling - rumble_high_) * kDt / 0.05f;
}

void Simulation::fill(Snapshot& out) const {
  const VehicleState& state = truck();
  dt_frame& f = out.frame;
  f = {};
  f.tick = ticks_;
  f.time = static_cast<double>(ticks_) / kRate;
  f.body = {to_api(state.body.position), to_api(state.body.rotation)};
  f.velocity = to_api(state.body.velocity);
  for (size_t i = 0; i < 4; ++i) {
    const WheelState& w = state.wheel[i];
    f.wheel[i] = {.pose = {to_api(w.center), to_api(w.rotation)},
                  .spin_angle = w.spin_angle,
                  .steer_angle = w.steer_angle,
                  .compression = w.compression,
                  .slip_speed = w.tire.slip_speed,
                  .sinkage = w.tire.sinkage,
                  .load = w.load,
                  .tread_fill = w.tire.tread_fill,
                  .water_depth = w.water_depth,
                  .material = w.material,
                  .contact = w.contact};
    f.suction += w.tire.suction;
  }
  f.camera = {to_api(camera_pose_.position), to_api(camera_pose_.rotation)};
  f.camera_fov_deg = camera_pose_.fov_deg;
  f.speed_kmh = static_cast<float>(length(state.body.velocity) * 3.6);
  f.rpm = state.rpm;
  f.engine_load = state.engine_load;
  f.gear = state.gear;
  f.underbody_depth = state.underbody_depth;
  f.rumble_low = saturate(rumble_low_ * *rumble_low_strength_);
  f.rumble_high = saturate(rumble_high_ * *rumble_high_strength_);
  out.cut = cut_;
  out.clods.assign(clods_.list().begin(), clods_.list().end());
  out.spray = spray_;
}

AudioState Simulation::audio() const {
  const VehicleState& state = truck();
  AudioState out;
  out.rpm = state.rpm;
  out.load = state.engine_load;
  out.speed = static_cast<float>(length(state.body.velocity));
  for (size_t i = 0; i < 4; ++i) {
    const WheelState& w = state.wheel[i];
    out.wheel[i] = {w.tire.slip_speed, w.tire.sinkage, suction_release_[i], w.load, w.material};
  }
  out.impacts = state.impact;
  return out;
}

double Simulation::soil_balance() const {
  double sum = soil_.total_mass() - soil_.original_mass() + clods_.mass();
  for (const WheelState& wheel : truck().wheel) sum += tread_mass(vehicle_.params().tire, wheel.tire);
  return sum;
}

uint64_t Simulation::hash() const {
  Hasher h;
  h.add(ticks_);
  for (int i = 0; i < tuning_.count(); ++i) h.add(tuning_.at(i).value);
  for (const Rock& rock : world_->rocks()) h.add(rock.pos);

  const VehicleState& state = truck();
  h.add(state.body.position);
  h.add(state.body.velocity);
  h.add(state.body.rotation);
  h.add(state.body.spin);
  h.add(state.rpm, state.engine_load);
  h.add(static_cast<uint64_t>(static_cast<int64_t>(state.gear)));
  h.add(uint64_t{state.low_range});
  for (const WheelState& w : state.wheel) {
    h.add(w.center);
    h.add(w.velocity);
    h.add(w.omega, w.spin_angle);
    h.add(w.compression, w.compression_speed);
    h.add(w.tire.tread_fill, w.tire.suction);
    h.add(w.tire.contact_time, w.tire.sinkage);
    h.add(w.tire.shear);
    h.add(w.tire.rock_shear);
    h.add(w.tire.pull);
  }
  h.add(camera_pose_.position);
  h.add(camera_pose_.rotation);
  h.add(uint64_t{clods_.list().size()});
  for (const Clod& c : clods_.list()) {
    h.add(c.x, c.y);
    h.add(c.z, c.vx);
    h.add(c.vy, c.vz);
    h.add(c.kg, c.moisture);
  }

  // The order of the tiles in memory says nothing about the state, so their hashes are summed.
  uint64_t ground = 0;
  soil_.for_each_changed(0, [&](const ChangedTile& tile) {
    Hasher t;
    t.add(uint64_t{static_cast<uint32_t>(tile.tx)} << 32 | static_cast<uint32_t>(tile.tz));
    for (int i = 0; i < SoilField::kTileCells * SoilField::kTileCells; ++i) {
      const Cell& c = tile.cells[i];
      t.add(c.base, c.loose);
      t.add(c.moisture, c.density);
      t.add(c.vx, c.vz);
      t.add(uint64_t{std::bit_cast<uint32_t>(c.water)} << 8 | c.material);
    }
    ground += t.value;
  });
  h.add(ground);
  return h.value;
}

}  // namespace dt
