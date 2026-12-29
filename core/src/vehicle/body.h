#pragma once

#include <array>
#include <span>

#include "base/vec.h"
#include "soil/soil_field.h"
#include "tire/rock.h"
#include "vehicle/params.h"

namespace dt {

struct Body {
  Vec3 position, velocity;  // of the centre of mass
  Quat rotation;
  Vec3 spin;  // rad/s, world axes

  Vec3 to_world(const Vec3& local) const { return position + rotation * local; }
  Vec3 velocity_at(const Vec3& world) const { return velocity + cross(spin, world - position); }

  void move(double dt) {
    position += velocity * dt;
    rotation = integrate(rotation, spin, dt);
  }
  // The wheels move on their own along the struts, so the body alone answers a force in that direction.
  void push(const Vec3& force, const Vec3& moment, const VehicleParams& params, double dt);
};

struct UnderbodyLoad {
  Vec3 force, moment;    // about the centre of mass
  float carried = 0;     // N, vertical
  float depth = 0;       // m, deepest point below the surface
  float strike = 0;      // N, force of the hardest new contact
};

// Points of the floor, sills, bumpers, suspension arms and the body above, each a small round plate.
class Underbody {
 public:
  static constexpr int kPoints = 32;

  explicit Underbody(const VehicleParams& params);

  // `arm_drop[wheel]` is how far the wheel hangs below its place at rest.
  UnderbodyLoad step(const VehicleParams& params, const Body& body, const std::array<float, 4>& arm_drop,
                     SoilField& soil, std::span<const Rock> rocks, float dt);
  void clear();

 private:
  struct Point {
    Vec3 at;
    float radius;
    int wheel = -1;
    Vec3 shear;
    float pressed = 0;  // m, how far the soil under the plate has given way
    float load = 0;
  };
  struct Touched {
    Vec3 rock, shear;
    bool used = false, now = false;
  };

  void touch_soil(const VehicleParams& params, const Body& body, Point& point, const Vec3& at, SoilField& soil,
                  float dt, UnderbodyLoad& load);
  void touch_rock(const Body& body, const Rock& rock, float dt, UnderbodyLoad& load);

  std::array<Point, kPoints> points_;
  std::array<Touched, 8> touched_;
  Vec3 box_low_, box_high_;  // hull that meets rocks
};

}  // namespace dt
