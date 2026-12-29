#include "dt_host.h"

#include <vector>

#include <godot_cpp/core/class_db.hpp>

#include "convert.h"

using namespace godot;

namespace {

constexpr int kMostSpray = 64;

// Asks again with more room until everything fits.
template <class T, class F>
std::vector<T> all_of(F &&get) {
  std::vector<T> items(256);
  size_t count = 0;
  while ((count = static_cast<size_t>(get(items.data(), static_cast<int>(items.size())))) == items.size()) {
    items.resize(2 * items.size());
  }
  items.resize(count);
  return items;
}

}  // namespace

bool DtHost::succeeded(int result) {
  if (!result) error_ = String::utf8(dt_last_error());
  return result != 0;
}

bool DtHost::open(const String &data_dir, const String &world, const String &vehicle, int64_t seed) {
  close();
  const CharString data = data_dir.utf8(), world_name = world.utf8(), vehicle_name = vehicle.utf8();
  const dt_config config = {data.get_data(), world_name.get_data(), vehicle_name.get_data(), static_cast<uint32_t>(seed)};
  dt_sim *sim = dt_create(&config);
  if (!succeeded(sim != nullptr)) return false;
  const std::lock_guard lock(source_->mutex);
  source_->sim = sim;
  failed_ = false;
  return succeeded(dt_get_frame(sim, &frame_));
}

void DtHost::close() {
  const std::lock_guard lock(source_->mutex);
  dt_destroy(source_->sim);
  source_->sim = nullptr;
}

bool DtHost::start() { return succeeded(dt_start(sim())); }
void DtHost::stop() { dt_stop(sim()); }
void DtHost::step(int ticks) { dt_step(sim(), ticks); }

bool DtHost::record(const String &path) {
  return succeeded(dt_record(sim(), path.is_empty() ? nullptr : path.utf8().get_data()));
}

bool DtHost::replay(const String &path) { return succeeded(dt_replay(sim(), path.utf8().get_data())); }

bool DtHost::set_tunable(const String &id, float value) {
  return succeeded(dt_set_tunable(sim(), id.utf8().get_data(), value));
}

void DtHost::set_input(float throttle, float brake, float steer, float handbrake, const Vector2 &look,
                       BitField<Button> held, bool digital) {
  const dt_input input = {
      .throttle = throttle,
      .brake = brake,
      .steer = steer,
      .handbrake = handbrake,
      .look_x = look.x,
      .look_y = look.y,
      .digital = digital,
      .low_range = held.has_flag(BUTTON_LOW_RANGE),
      .diff_lock = held.has_flag(BUTTON_DIFF_LOCK),
      .reverse = held.has_flag(BUTTON_REVERSE),
      .next_camera = held.has_flag(BUTTON_CAMERA),
      .reset = held.has_flag(BUTTON_RESET),
  };
  dt_set_input(sim(), &input);
}

void DtHost::refresh() {
  if (failed_) return;
  if (!succeeded(dt_get_frame(sim(), &frame_))) {
    failed_ = true;
    emit_signal("failed", error_);
    return;
  }
  emit_signal("frame_updated");
}

String DtHost::get_state_hash() const {
  return String::num_uint64(dt_state_hash(sim()), 16).lpad(16, "0");
}

Ref<DtSound> DtHost::make_sound() const {
  Ref<DtSound> sound;
  sound.instantiate();
  sound->set_source(source_);
  return sound;
}

TypedArray<Transform3D> DtHost::get_rocks() const {
  TypedArray<Transform3D> out;
  for (const dt_rock &rock : all_of<dt_rock>([&](dt_rock *to, int max) { return dt_get_rocks(sim(), to, max); })) {
    out.push_back(Transform3D(Basis(to_godot(rock.rot)).scaled_local(to_godot(rock.radii)), to_godot(rock.pos)));
  }
  return out;
}

TypedArray<Dictionary> DtHost::get_spray() const {
  dt_spray spray[kMostSpray];
  const int count = dt_get_spray(sim(), spray, kMostSpray);
  TypedArray<Dictionary> out;
  for (int i = 0; i < count; ++i) {
    Dictionary d;
    d["pos"] = to_godot(spray[i].pos);
    d["vel"] = to_godot(spray[i].vel);
    d["amount"] = spray[i].amount;
    d["size"] = spray[i].size;
    d["kind"] = spray[i].kind;
    out.push_back(d);
  }
  return out;
}

TypedArray<Dictionary> DtHost::get_tunables() const {
  TypedArray<Dictionary> out;
  const int count = dt_tunable_count(sim());
  for (int i = 0; i < count; ++i) {
    dt_tunable t;
    if (!dt_get_tunable(sim(), i, &t)) continue;
    Dictionary d;
    d["id"] = String::utf8(t.id);
    d["group"] = String::utf8(t.group);
    d["value"] = t.value;
    d["min"] = t.min;
    d["max"] = t.max;
    out.push_back(d);
  }
  return out;
}

Transform3D DtHost::get_body() const { return to_godot(frame_.body); }
Vector3 DtHost::get_velocity() const { return to_godot(frame_.velocity); }
Transform3D DtHost::get_camera() const { return to_godot(frame_.camera); }

Transform3D DtHost::get_wheel(int index) const {
  ERR_FAIL_INDEX_V(index, 4, Transform3D());
  return to_godot(frame_.wheel[index].pose);
}

Dictionary DtHost::get_wheel_state(int index) const {
  Dictionary d;
  ERR_FAIL_INDEX_V(index, 4, d);
  const dt_wheel &w = frame_.wheel[index];
  d["spin_angle"] = w.spin_angle;
  d["steer_angle"] = w.steer_angle;
  d["compression"] = w.compression;
  d["slip_speed"] = w.slip_speed;
  d["sinkage"] = w.sinkage;
  d["load"] = w.load;
  d["tread_fill"] = w.tread_fill;
  d["water_depth"] = w.water_depth;
  d["material"] = w.material;
  d["contact"] = w.contact != 0;
  return d;
}

void DtHost::_bind_methods() {
  ClassDB::bind_method(D_METHOD("open", "data_dir", "world", "vehicle", "seed"), &DtHost::open);
  ClassDB::bind_method(D_METHOD("close"), &DtHost::close);
  ClassDB::bind_method(D_METHOD("start"), &DtHost::start);
  ClassDB::bind_method(D_METHOD("stop"), &DtHost::stop);
  ClassDB::bind_method(D_METHOD("step", "ticks"), &DtHost::step);
  ClassDB::bind_method(D_METHOD("record", "path"), &DtHost::record);
  ClassDB::bind_method(D_METHOD("replay", "path"), &DtHost::replay);
  ClassDB::bind_method(D_METHOD("set_tunable", "id", "value"), &DtHost::set_tunable);
  ClassDB::bind_method(D_METHOD("set_input", "throttle", "brake", "steer", "handbrake", "look", "held", "digital"),
                       &DtHost::set_input);
  ClassDB::bind_method(D_METHOD("refresh"), &DtHost::refresh);
  ClassDB::bind_method(D_METHOD("get_last_error"), &DtHost::get_last_error);
  ClassDB::bind_method(D_METHOD("get_state_hash"), &DtHost::get_state_hash);
  ClassDB::bind_method(D_METHOD("make_sound"), &DtHost::make_sound);
  ClassDB::bind_method(D_METHOD("get_rocks"), &DtHost::get_rocks);
  ClassDB::bind_method(D_METHOD("get_spray"), &DtHost::get_spray);
  ClassDB::bind_method(D_METHOD("get_tunables"), &DtHost::get_tunables);
  ClassDB::bind_method(D_METHOD("get_time"), &DtHost::get_time);
  ClassDB::bind_method(D_METHOD("get_tick"), &DtHost::get_tick);
  ClassDB::bind_method(D_METHOD("get_body"), &DtHost::get_body);
  ClassDB::bind_method(D_METHOD("get_velocity"), &DtHost::get_velocity);
  ClassDB::bind_method(D_METHOD("get_wheel", "index"), &DtHost::get_wheel);
  ClassDB::bind_method(D_METHOD("get_wheel_state", "index"), &DtHost::get_wheel_state);
  ClassDB::bind_method(D_METHOD("get_camera"), &DtHost::get_camera);
  ClassDB::bind_method(D_METHOD("get_camera_fov"), &DtHost::get_camera_fov);
  ClassDB::bind_method(D_METHOD("get_speed_kmh"), &DtHost::get_speed_kmh);
  ClassDB::bind_method(D_METHOD("get_rpm"), &DtHost::get_rpm);
  ClassDB::bind_method(D_METHOD("get_engine_load"), &DtHost::get_engine_load);
  ClassDB::bind_method(D_METHOD("get_gear"), &DtHost::get_gear);
  ClassDB::bind_method(D_METHOD("get_underbody_depth"), &DtHost::get_underbody_depth);
  ClassDB::bind_method(D_METHOD("get_suction"), &DtHost::get_suction);
  ClassDB::bind_method(D_METHOD("get_rumble"), &DtHost::get_rumble);

  ADD_SIGNAL(MethodInfo("frame_updated"));
  ADD_SIGNAL(MethodInfo("failed", PropertyInfo(Variant::STRING, "message")));

  BIND_BITFIELD_FLAG(BUTTON_LOW_RANGE);
  BIND_BITFIELD_FLAG(BUTTON_DIFF_LOCK);
  BIND_BITFIELD_FLAG(BUTTON_REVERSE);
  BIND_BITFIELD_FLAG(BUTTON_CAMERA);
  BIND_BITFIELD_FLAG(BUTTON_RESET);
}
