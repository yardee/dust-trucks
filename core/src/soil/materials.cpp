#include "soil/materials.h"

#include <cmath>
#include <stdexcept>

namespace dt {

namespace {

constexpr float kDegree = static_cast<float>(M_PI / 180);

struct Property {
  const char* key;
  float Material::* member;
  float to_si, min, max;
};

constexpr Property kProperties[] = {
    {"k_kn", &Material::k, 1000, 10, 20000},
    {"n", &Material::n, 1, 0.3f, 1.5f},
    {"cohesion_kpa", &Material::cohesion, 1000, 0, 50},
    {"friction_deg", &Material::friction, kDegree, 0, 50},
    {"shear_k_m", &Material::shear_k, 1, 0.002f, 0.2f},
    {"density_kg_m3", &Material::density, 1, 800, 2500},
    {"repose_deg", &Material::repose, kDegree, 1, 80},
    {"heap_deg", &Material::heap, kDegree, 1, 80},
    {"yield_pa", &Material::yield, 1, 0, 10000},
    {"viscosity_pa_s", &Material::viscosity, 1, 0, 10000},
};

}  // namespace

int Materials::find(std::string_view name) const {
  for (int i = 0; i < size(); ++i) {
    if ((*this)[i].name == name) return i;
  }
  return -1;
}

void Materials::add_tunables(Tuning& tuning) {
  for (const Material& material : list_) {
    for (const Property& p : kProperties) {
      const float value = std::clamp(material.*p.member / p.to_si, p.min, p.max);
      tuned_.push_back(tuning.add(material.name + "." + p.key, material.name, value, p.min, p.max));
    }
  }
}

void Materials::apply_tuning() {
  size_t next = 0;
  for (Material& material : list_) {
    for (const Property& p : kProperties) {
      if (next < tuned_.size()) material.*p.member = *tuned_[next++] * p.to_si;
    }
  }
}

Materials load_materials(const Json& document) {
  Materials materials;
  const Json& list = document["materials"];
  if (list.size() == 0 || list.size() > 255) throw std::runtime_error("materials must hold 1 to 255 entries");
  for (size_t i = 0; i < list.size(); ++i) {
    Material material;
    material.name = list[i]["name"].string();
    const std::string path = "materials[" + std::to_string(i) + "].";
    if (materials.find(material.name) >= 0) throw std::runtime_error(path + "name repeats " + material.name);
    for (const Property& p : kProperties) {
      const double value = list[i][p.key].number();
      if (!(value >= p.min && value <= p.max)) {
        throw std::runtime_error(path + p.key + " must be from " + std::to_string(p.min) + " to " +
                                 std::to_string(p.max));
      }
      material.*p.member = static_cast<float>(value) * p.to_si;
    }
    materials.list_.push_back(std::move(material));
  }
  return materials;
}

Materials load_materials(const std::string& path) {
  const Json document = load_json_file(path);
  try {
    return load_materials(document);
  } catch (const JsonError&) {
    throw;
  } catch (const std::runtime_error& e) {
    throw std::runtime_error(path + ": " + e.what());
  }
}

}  // namespace dt
