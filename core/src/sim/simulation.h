#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>

#include "audio/synth.h"
#include "base/tuning.h"
#include "fx/clods.h"
#include "game/camera.h"
#include "game/input_shaper.h"
#include "sim/snapshot.h"
#include "soil/materials.h"
#include "soil/soil_field.h"
#include "vehicle/vehicle.h"
#include "world/world.h"

namespace dt {

struct SimConfig {
  std::string data_dir, world, vehicle;
  uint32_t seed = 0;
};

// Identifies the contents of the data files that decide how the truck drives.
uint64_t data_fingerprint(const SimConfig& config);

// The whole game state on one thread. Equal calls give equal states, whatever the number of soil threads.
class Simulation {
 public:
  static constexpr int kRate = 240;
  static constexpr float kDt = 1.0f / kRate;
  static constexpr int kSoilInterval = 4;

  // Throws an error naming the file and the key.
  explicit Simulation(const SimConfig& config);
  Simulation(const Simulation&) = delete;
  Simulation& operator=(const Simulation&) = delete;

  void tick(const dt_input& input);
  uint64_t ticks() const { return ticks_; }

  // Takes effect at once; call between ticks.
  bool set_tunable(int index, float value);
  const Tuning& tuning() const { return tuning_; }

  void fill(Snapshot& out) const;
  AudioState audio() const;
  AudioMix audio_mix() const { return audio_levels_.mix(); }
  const EngineSound& engine_sound() const { return engine_sound_; }

  uint64_t hash() const;
  // Soil in the field, in the air and on the truck compared with the untouched ground; 0 when none was lost.
  double soil_balance() const;
  double thrown_mass() const { return thrown_; }

  SoilField& soil() { return soil_; }
  const SoilField& soil() const { return soil_; }
  const Materials& materials() const { return materials_; }
  const Clods& clods() const { return clods_; }
  const VehicleState& truck() const { return vehicle_.state(); }
  // Outlives the simulation when a reader on another thread still holds it.
  const std::shared_ptr<const World>& world() const { return world_; }

 private:
  void press_reset();
  void put_truck(Vec3 pos, float heading);
  double ground_under_truck(const Vec3& at) const;
  void return_soil();
  void update_effects();

  Tuning tuning_;
  Materials materials_;
  std::shared_ptr<const World> world_;
  SoilField soil_;
  Vehicle vehicle_;
  Clods clods_;
  InputShaper shaper_;
  Camera camera_;
  AudioLevels audio_levels_;
  EngineSound engine_sound_;
  const float *rumble_low_strength_, *rumble_high_strength_;

  uint64_t ticks_ = 0;
  uint64_t last_reset_ = 0;
  bool was_reset_ = false, cut_ = false;
  CameraPose camera_pose_;
  std::array<SprayEmitter, 12> spray_{};
  std::array<float, 4> suction_release_{};
  float rumble_low_ = 0, rumble_high_ = 0;
  double thrown_ = 0;
};

}  // namespace dt
