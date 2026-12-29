#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "base/json.h"
#include "base/tuning.h"

namespace dt {

// SI units; angles in radians.
struct Material {
  std::string name;
  float k = 0, n = 0;  // bearing pressure p = k * z^n
  float cohesion = 0, friction = 0, shear_k = 0;
  float density = 0;
  float repose = 0;
  float heap = 0;  // the same for soil that was churned up and lies on top of the ground
  float yield = 0, viscosity = 0;
};

// The index of a material is its id.
class Materials {
 public:
  int size() const { return static_cast<int>(list_.size()); }
  const Material& operator[](int id) const { return list_[static_cast<size_t>(id)]; }
  int find(std::string_view name) const;  // -1 when unknown

  // Sliders use the units of the JSON file. They change the materials only when apply_tuning is called.
  void add_tunables(Tuning& tuning);
  void apply_tuning();

 private:
  friend Materials load_materials(const Json& document);

  std::vector<Material> list_;
  std::vector<const float*> tuned_;
};

// Throws an error naming the key when a value is missing or outside its range.
Materials load_materials(const Json& document);
Materials load_materials(const std::string& path);

}  // namespace dt
