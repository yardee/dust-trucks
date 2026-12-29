#pragma once

#include <memory>

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include "dt/dt_api.h"
#include "dt_sound.h"

// Owns the simulation and shows its latest frame to the scene.
//
// Once per picture the scene calls set_input and then refresh; frame_updated follows when the getters hold the new
// frame. The core lets go of the controls when set_input stays away for half a second.
class DtHost : public godot::Node {
  GDCLASS(DtHost, godot::Node)

 public:
  enum Button { BUTTON_LOW_RANGE = 1, BUTTON_DIFF_LOCK = 2, BUTTON_REVERSE = 4, BUTTON_CAMERA = 8, BUTTON_RESET = 16 };

  ~DtHost() override { close(); }

  // All of these return false on failure, see get_last_error.
  bool open(const godot::String &data_dir, const godot::String &world, const godot::String &vehicle, int64_t seed);
  bool start();
  bool record(const godot::String &path);  // an empty path stops
  bool replay(const godot::String &path);  // only while stopped
  bool set_tunable(const godot::String &id, float value);

  void close();
  void stop();
  void step(int ticks);  // only while stopped
  void set_input(float throttle, float brake, float steer, float handbrake, const godot::Vector2 &look,
                 godot::BitField<Button> held, bool digital);
  void refresh();

  godot::String get_last_error() const { return error_; }
  godot::String get_state_hash() const;
  godot::Ref<DtSound> make_sound() const;
  godot::TypedArray<godot::Transform3D> get_rocks() const;      // of unit spheres
  godot::TypedArray<godot::Dictionary> get_spray() const;       // pos, vel, amount, size, kind
  godot::TypedArray<godot::Dictionary> get_tunables() const;    // id, group, value, min, max

  double get_time() const { return frame_.time; }               // s
  int64_t get_tick() const { return static_cast<int64_t>(frame_.tick); }
  godot::Transform3D get_body() const;
  godot::Vector3 get_velocity() const;
  godot::Transform3D get_wheel(int index) const;                // front left, front right, rear left, rear right
  godot::Dictionary get_wheel_state(int index) const;
  godot::Transform3D get_camera() const;
  float get_camera_fov() const { return frame_.camera_fov_deg; }
  float get_speed_kmh() const { return frame_.speed_kmh; }
  float get_rpm() const { return frame_.rpm; }
  float get_engine_load() const { return frame_.engine_load; }
  int get_gear() const { return frame_.gear; }
  float get_underbody_depth() const { return frame_.underbody_depth; }
  float get_suction() const { return frame_.suction; }
  godot::Vector2 get_rumble() const { return {frame_.rumble_low, frame_.rumble_high}; }

  dt_sim *sim() const { return source_->sim; }
  const dt_frame &frame() const { return frame_; }

 protected:
  static void _bind_methods();

 private:
  bool succeeded(int result);

  std::shared_ptr<SoundSource> source_ = std::make_shared<SoundSource>();
  dt_frame frame_{};
  godot::String error_;
  bool failed_ = false;
};

VARIANT_BITFIELD_CAST(DtHost::Button);
