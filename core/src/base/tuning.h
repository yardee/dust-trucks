#pragma once

#include <deque>
#include <string>
#include <string_view>

namespace dt {

struct Tunable {
  std::string id, group;
  float value, min, max;
};

// Not synchronised: apply changes between simulation steps.
class Tuning {
 public:
  Tuning() = default;
  Tuning(const Tuning&) = delete;
  Tuning& operator=(const Tuning&) = delete;

  // The pointer stays valid as long as the table. Throws on a repeated id or a value outside the range.
  float* add(std::string id, std::string group, float value, float min, float max);
  // Clamps to the range; false for an unknown id or NaN.
  bool set(std::string_view id, float value);

  int count() const { return static_cast<int>(items_.size()); }
  const Tunable& at(int index) const { return items_.at(static_cast<size_t>(index)); }

 private:
  Tunable* find(std::string_view id);

  std::deque<Tunable> items_;
};

}  // namespace dt
