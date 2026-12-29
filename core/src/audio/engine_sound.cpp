#include "audio/engine_sound.h"

#include <stdexcept>

#include "base/json.h"

namespace dt {

EngineSound load_engine_sound(const std::string& path, std::string_view name) {
  const Json file = load_json_file(path);
  const Json& sounds = file["engine_sounds"];
  for (size_t i = 0; i < sounds.size(); ++i) {
    const Json& in = sounds[i];
    if (in["name"].string() != name) continue;
    const auto read = [&](const char* key, float low, float high) {
      const double value = in[key].number();
      if (!(value >= low && value <= high)) {
        throw std::runtime_error(path + ": " + std::string(name) + "." + key + " must be " + std::to_string(low) +
                                 " to " + std::to_string(high));
      }
      return static_cast<float>(value);
    };
    EngineSound out;
    const std::string firing(in["firing"].string());
    if (firing.empty() || firing.size() > EngineSound::kMostCylinders ||
        firing.find_first_not_of("AB") != std::string::npos) {
      throw std::runtime_error(path + ": " + std::string(name) + ".firing must be 1 to 16 letters A or B");
    }
    out.cylinders = static_cast<int>(firing.size());
    for (size_t c = 0; c < firing.size(); ++c) out.bank[c] = firing[c] == 'B';
    out.unevenness = read("unevenness", 0, 0.8f);
    out.unrest = read("unrest", 0, 0.5f);
    out.pipe_m = read("pipe_m", 0.2f, 4);
    out.pipe_echo = read("pipe_echo", 0, 0.9f);
    out.cross = read("cross", 0, 1);
    out.body_hz = read("body_hz", 30, 2000);
    out.throat_hz = read("throat_hz", 50, 6000);
    out.rasp_hz = read("rasp_hz", 100, 8000);
    out.rasp = read("rasp", 0, 2);
    out.brightness = read("brightness", 0.2f, 3);
    out.intake = read("intake", 0, 2);
    out.knock = read("knock", 0, 2);
    out.turbo = read("turbo", 0, 2);
    out.level = read("level", 0, 2);
    return out;
  }
  throw std::runtime_error(path + ": no engine sound named " + std::string(name));
}

}  // namespace dt
