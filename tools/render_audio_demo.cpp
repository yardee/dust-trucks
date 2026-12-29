// Renders a scripted 12 s drive with the vehicle synthesizer: render_audio_demo <out.wav>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "audio/synth.h"

namespace {

constexpr int kRate = 48000, kSeconds = 12, kTicksPerSecond = 240;
constexpr uint8_t kWetMud = 1, kGravel = 3;

struct Key {
  float time, value;
};

// Straight lines between keys; two keys at the same time make a step.
float curve(const std::vector<Key>& keys, float time) {
  for (size_t i = 1; i < keys.size(); ++i) {
    const Key &a = keys[i - 1], &b = keys[i];
    if (time < b.time) return a.value + (b.value - a.value) * std::max(0.0f, (time - a.time) / (b.time - a.time));
  }
  return keys.back().value;
}

dt::AudioState drive(float t) {
  static const std::vector<Key> rpm = {{0, 850},     {1.9f, 850},   {2.2f, 3800}, {3.6f, 6700},  {3.75f, 4500},
                                       {5.0f, 6600}, {5.15f, 4700}, {5.6f, 5200}, {7.2f, 2900},  {7.8f, 4300},
                                       {8.6f, 5600}, {9.2f, 4900},  {10, 5800},   {10.5f, 1300}, {10.8f, 1500},
                                       {11.2f, 2600}, {12, 2200}};
  static const std::vector<Key> load = {{0, 0.08f},  {1.9f, 0.08f}, {2, 1},     {3.58f, 1},      {3.6f, 0.05f},
                                        {3.72f, 1},  {4.98f, 1},    {5, 0.05f}, {5.12f, 1},      {10.1f, 1},
                                        {10.2f, 0},  {10.7f, 0.1f}, {11, 0.5f}, {12, 0.35f}};
  static const std::vector<Key> speed = {{0, 0},    {2, 0},       {3.6f, 13},   {5.6f, 28},    {6.4f, 13}, {7.6f, 1},
                                         {8, 0.2f}, {10.9f, 0.1f}, {11.2f, 1.5f}, {12, 2.5f}};
  static const std::vector<Key> slip = {{0, 0},     {1.95f, 0}, {2.2f, 9}, {3.6f, 3}, {5.6f, 1.5f}, {7.4f, 5}, {8.4f, 11},
                                        {10.1f, 11}, {10.4f, 0}, {11, 0},   {11.2f, 1}, {12, 0.5f}};
  static const std::vector<Key> sinkage = {{0, 0.01f},  {5.6f, 0.01f}, {5.7f, 0.12f},  {7.6f, 0.2f},
                                           {9.8f, 0.36f}, {10.9f, 0.36f}, {11.2f, 0.12f}, {12, 0.12f}};
  dt::AudioState state;
  state.rpm = curve(rpm, t);
  state.load = curve(load, t);
  state.speed = curve(speed, t);
  const float release_at[4] = {11.02f, 11.10f, 10.90f, 10.95f};
  for (int i = 0; i < 4; ++i) {
    // The rear axle reaches the mud a wheelbase later.
    const bool in_mud = t > (i < 2 ? 5.6f : 5.7f);
    dt::AudioState::Wheel& wheel = state.wheel[i];
    wheel.slip = curve(slip, t);
    wheel.sinkage = in_mud ? curve(sinkage, t) : 0.01f;
    wheel.load = 4900;
    wheel.material = in_mud ? kWetMud : kGravel;
    if (t >= release_at[i] && t < release_at[i] + 0.05f) wheel.suction_release = i < 2 ? 0.6f : 0.9f;
  }
  const Key hits[] = {{3.0f, 0.2f}, {4.3f, 0.3f}, {5.6f, 0.8f}, {5.7f, 0.6f}, {6.3f, 0.35f}, {11.05f, 0.35f}};
  for (const Key& hit : hits) {
    if (t >= hit.time && t < hit.time + 0.02f) state.impacts = hit.value;
  }
  return state;
}

void put(std::FILE* file, uint32_t value, int bytes) {
  for (int i = 0; i < bytes; ++i) std::fputc(static_cast<int>(value >> (8 * i) & 255), file);
}

bool write_wav(const char* path, const std::vector<float>& samples) {
  std::FILE* file = std::fopen(path, "wb");
  if (!file) return false;
  const uint32_t bytes = static_cast<uint32_t>(samples.size() * 2);
  std::fputs("RIFF", file);
  put(file, 36 + bytes, 4);
  std::fputs("WAVEfmt ", file);
  put(file, 16, 4);
  put(file, 1, 2);
  put(file, 2, 2);
  put(file, kRate, 4);
  put(file, kRate * 4, 4);
  put(file, 4, 2);
  put(file, 16, 2);
  std::fputs("data", file);
  put(file, bytes, 4);
  for (const float s : samples) put(file, static_cast<uint32_t>(std::lround(std::clamp(s, -1.0f, 1.0f) * 32767)), 2);
  const bool ok = !std::ferror(file);
  return std::fclose(file) == 0 && ok;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: render_audio_demo <out.wav>\n");
    return 2;
  }
  dt::Synth synth;
  std::vector<float> samples(size_t{2} * kRate * kSeconds);
  constexpr int frames = kRate / kTicksPerSecond;
  for (int tick = 0; tick < kSeconds * kTicksPerSecond; ++tick) {
    synth.render(drive(static_cast<float>(tick) / kTicksPerSecond), &samples[size_t{2} * frames * tick], frames, kRate);
  }
  if (!write_wav(argv[1], samples)) {
    std::perror(argv[1]);
    return 1;
  }
  const struct { const char* name; float from, to; } parts[] = {
      {"idle", 0, 1.9f}, {"acceleration on gravel", 2, 5.5f}, {"entering mud", 5.6f, 7.6f},
      {"bogged wheelspin", 7.8f, 10.1f}, {"suction release", 10.85f, 11.4f}};
  for (const auto& part : parts) {
    double sum = 0, peak = 0;
    const size_t from = static_cast<size_t>(part.from * kRate) * 2, to = static_cast<size_t>(part.to * kRate) * 2;
    for (size_t i = from; i < to; ++i) {
      sum += double{samples[i]} * samples[i];
      peak = std::max(peak, double{std::abs(samples[i])});
    }
    std::printf("%5.2f-%5.2f s  %-24s rms %.3f  peak %.3f\n", part.from, part.to, part.name,
                std::sqrt(sum / static_cast<double>(to - from)), peak);
  }
  return 0;
}
