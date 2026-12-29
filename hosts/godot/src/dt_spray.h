#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>

#include "dt/dt_api.h"
#include "dt_dirt.h"
#include "dt_host.h"

// The fine part of what the wheels throw: drops, cards with a picture of torn mud, and dust. The path of every piece is known when it
// starts, so the shaders move it; what the path meets on the truck ends there and sticks to it.
//
// The multimeshes need colors: rgb and wetness. The columns of the transform hold the velocity at the start;
// time of the start, time of the end, size; drag (1/m of mud, 1/s of dust and mist), a number 0..1, kind (see Kind); position at
// the start.
class DtSpray : public godot::RefCounted {
  GDCLASS(DtSpray, godot::RefCounted)

 public:
  enum Kind { KIND_DROP, KIND_SHEET, KIND_DUST, KIND_MIST };

  void setup(const godot::Ref<godot::MultiMesh> &mud, const godot::Ref<godot::MultiMesh> &dust);
  void update(DtHost *host, const godot::Ref<DtDirt> &dirt);
  double get_time() const { return time_; }  // s, for the shaders
  // Height above the start and speed upwards of a piece of mud, `age` seconds after it started.
  static godot::Vector2 fall(const godot::Vector3 &velocity, float drag, float age);
  int get_count() const { return static_cast<int>(mud_.live.size() + dust_.live.size()); }

 protected:
  static void _bind_methods();

 private:
  struct Piece {
    godot::Vector3 position, velocity;
    float birth, death = 1e30f, size, drag, seed, kind;
    godot::Color color;
  };
  struct Cloud {
    godot::Ref<godot::MultiMesh> mesh;
    std::vector<Piece> live;
    godot::PackedFloat32Array buffer;
  };
  struct Step;  // what the parts of update share

  float random();
  float between(float a, float b) { return a + (b - a) * random(); }
  godot::Vector3 around(float spread);
  int count_of(float &owed, float rate, float dt);
  void throw_mud(Step &step, const dt_spray &emitter, size_t source, int wheel);
  void raise_dust(Step &step, const dt_spray &emitter, size_t source, int wheel);
  void splash(Step &step);
  void add_mud(Step &step, Piece piece, float stickiness);
  void show(Cloud &cloud);

  Cloud mud_, dust_;
  std::array<std::array<float, 4>, 12> owed_{};  // fractions of pieces not thrown yet
  std::array<float, 4> plough_{};
  float nose_ = 0;
  std::array<float, 4> sinkage_{};
  uint32_t state_ = 0x9e3779b9u;
  double time_ = -1;
};
