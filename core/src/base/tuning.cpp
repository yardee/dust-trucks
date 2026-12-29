#include "base/tuning.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace dt {

Tunable* Tuning::find(std::string_view id) {
  const auto it = std::find_if(items_.begin(), items_.end(), [&](const Tunable& t) { return t.id == id; });
  return it == items_.end() ? nullptr : &*it;
}

float* Tuning::add(std::string id, std::string group, float value, float min, float max) {
  if (find(id)) throw std::invalid_argument("tunable " + id + " is registered twice");
  if (!(min <= value && value <= max)) {
    throw std::invalid_argument("tunable " + id + ": " + std::to_string(value) + " is outside " +
                                std::to_string(min) + " to " + std::to_string(max));
  }
  return &items_.emplace_back(Tunable{std::move(id), std::move(group), value, min, max}).value;
}

bool Tuning::set(std::string_view id, float value) {
  Tunable* tunable = find(id);
  if (!tunable || std::isnan(value)) return false;
  tunable->value = std::clamp(value, tunable->min, tunable->max);
  return true;
}

}  // namespace dt
