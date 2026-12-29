#include "tire/tire.h"

namespace dt {

namespace {

struct Slider {
  const char* id;
  float TireParams::* member;
  float to_si, min, max;
};

constexpr Slider kSliders[] = {
    {"tire.pressure_bar", &TireParams::pressure, 1e5f, 0.5f, 4},
    {"tire.carcass", &TireParams::carcass, 1, 10, 60},
    {"tire.damping", &TireParams::damping, 1, 0, 0.01f},
    {"tire.rolling_resistance", &TireParams::rolling_resistance, 1, 0, 0.1f},
    {"tire.base_friction", &TireParams::base_friction, 1, 0, 1.5f},
    {"tire.rock_friction", &TireParams::rock_friction, 1, 0, 1.5f},
    {"tire.lug_height", &TireParams::lug_height, 1, 0, 0.05f},
    {"tire.void_share", &TireParams::void_share, 1, 0, 0.7f},
    {"tire.lug_grip", &TireParams::lug_grip, 1, 0, 3},
    {"tire.wet_grip", &TireParams::wet_grip, 1, 0, 8},
    {"tire.cohesion_share", &TireParams::cohesion_share, 1, 0, 2},
    {"tire.bearing", &TireParams::bearing, 1, 0.2f, 5},
    {"tire.fresh_strength", &TireParams::fresh_strength, 1, 0, 8},
    {"tire.settle_time", &TireParams::settle_time, 1, 0.02f, 5},
    {"tire.sink_damping", &TireParams::sink_damping, 1, 100, 20000},
    {"tire.sink_viscosity", &TireParams::sink_viscosity, 1, 0, 100},
    {"tire.slip_sinkage", &TireParams::slip_sinkage, 1, 0, 2},
    {"tire.churn_speed", &TireParams::churn_speed, 1, 0, 10},
    {"tire.lift", &TireParams::lift, 1, 0, 0.5f},
    {"tire.plough_drag", &TireParams::plough_drag, 1, 0, 0.5f},
    {"tire.plough_speed", &TireParams::plough_speed, 1, 3, 60},
    {"tire.bow_share", &TireParams::bow_share, 1, 0, 0.6f},
    {"tire.splash_share", &TireParams::splash_share, 1, 0, 0.6f},
    {"tire.dig_efficiency", &TireParams::dig_efficiency, 1, 0, 3},
    {"tire.dig_cohesion", &TireParams::dig_cohesion, 1, 500, 50000},
    {"tire.dig_threshold", &TireParams::dig_threshold, 1, 0.05f, 5},
    {"tire.tread_stick", &TireParams::tread_stick, 1, 0, 3},
    {"tire.tread_clear", &TireParams::tread_clear, 1, 0, 20},
    {"tire.packed_loss", &TireParams::packed_loss, 1, 0, 1},
    {"tire.wall_grip", &TireParams::wall_grip, 1, 0, 4},
    {"tire.wall_speed", &TireParams::wall_speed, 1, 0.5f, 10},
    {"tire.suction", &TireParams::suction, 1, 0, 10},
    {"tire.suction_time", &TireParams::suction_time, 1, 0.1f, 20},
    {"tire.suction_release", &TireParams::suction_release, 1, 0.01f, 0.3f},
};

}  // namespace

void TireParams::add_tunables(Tuning& tuning) {
  tuned_.clear();
  for (const Slider& s : kSliders) {
    tuned_.push_back(tuning.add(s.id, "tire", this->*s.member / s.to_si, s.min, s.max));
  }
}

void TireParams::apply_tuning() {
  for (size_t i = 0; i < tuned_.size(); ++i) this->*kSliders[i].member = *tuned_[i] * kSliders[i].to_si;
}

double TireParams::tread_capacity_kg() const {
  constexpr double kPackedDensity = 1700;
  return 2 * M_PI * radius * width * lug_height * void_share * kPackedDensity;
}

}  // namespace dt
