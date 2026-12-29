#pragma once

#include <string>
#include <string_view>

namespace dt {

// How one kind of engine sounds. The defaults are a cross-plane V8.
struct EngineSound {
  static constexpr int kMostCylinders = 16;

  int cylinders = 8;                                     // firings per two turns
  int bank[kMostCylinders] = {0, 1, 1, 0, 1, 0, 0, 1};  // exhaust side, in firing order
  float unevenness = 0.3f;                               // between cylinders
  float unrest = 0.12f;                                  // from one cycle to the next
  float pipe_m = 1.4f, pipe_echo = 0.5f, cross = 0.45f;
  float body_hz = 135, throat_hz = 540, rasp_hz = 1900;
  float rasp = 0.5f, brightness = 1, intake = 0.3f, knock = 0, turbo = 0, level = 1;
};

// Throws std::runtime_error naming the file and the key.
EngineSound load_engine_sound(const std::string& path, std::string_view name);

}  // namespace dt
