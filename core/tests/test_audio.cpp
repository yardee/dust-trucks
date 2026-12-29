#include "test.h"

#include <cstdlib>
#include <limits>
#include <new>
#include <numbers>
#include <vector>

#include "audio/synth.h"

using namespace dt;

namespace {

int allocations = 0;

}  // namespace

void* operator new(std::size_t size) {
  ++allocations;
  if (void* p = std::malloc(size ? size : 1)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {

enum : uint8_t { kSand, kWetMud, kFirmMud, kGravel };

AudioState driving(float rpm, float load, float speed, uint8_t material) {
  AudioState state;
  state.rpm = rpm;
  state.load = load;
  state.speed = speed;
  for (auto& wheel : state.wheel) {
    wheel.load = 4900;
    wheel.material = material;
  }
  return state;
}

AudioState bogged(float rpm, float load, float slip, float sinkage, uint8_t material) {
  AudioState state = driving(rpm, load, 0.3f, material);
  for (auto& wheel : state.wheel) {
    wheel.slip = slip;
    wheel.sinkage = sinkage;
  }
  return state;
}

// Appends interleaved stereo.
void render(Synth& synth, const AudioState& state, double seconds, std::vector<float>& out, int rate = 48000,
            int block = 480) {
  int left = static_cast<int>(seconds * rate);
  while (left > 0) {
    const int frames = std::min(left, block);
    out.resize(out.size() + 2 * frames);
    synth.render(state, out.data() + out.size() - 2 * frames, frames, rate);
    left -= frames;
  }
}

std::vector<float> mono(const std::vector<float>& stereo) {
  std::vector<float> out(stereo.size() / 2);
  for (size_t i = 0; i < out.size(); ++i) out[i] = 0.5f * (stereo[2 * i] + stereo[2 * i + 1]);
  return out;
}

// Amplitude of one frequency in a Hann window.
double amplitude(const std::vector<float>& x, size_t from, size_t count, double hz, int rate) {
  const double w = 2 * std::numbers::pi * hz / rate, c = 2 * std::cos(w);
  const double turn = 2 * std::numbers::pi / static_cast<double>(count);
  double a = 0, b = 0;
  for (size_t i = 0; i < count; ++i) {
    const double s = x[from + i] * (0.5 - 0.5 * std::cos(turn * static_cast<double>(i))) + c * a - b;
    b = a;
    a = s;
  }
  return 4 * std::sqrt(std::max(0.0, a * a + b * b - c * a * b)) / static_cast<double>(count);
}

double dominant_frequency(const std::vector<float>& x, int rate) {
  const size_t count = static_cast<size_t>(rate) / 4;
  double best = 0, best_hz = 0;
  for (double hz = 30; hz < 3000; hz *= 1.004) {
    const double a = amplitude(x, x.size() - count, count, hz, rate);
    if (a > best) best = a, best_hz = hz;
  }
  return best_hz;
}

double band_db(const std::vector<float>& x, double low, double high, int rate = 48000) {
  const size_t count = static_cast<size_t>(rate) / 10;
  double power = 1e-20;
  for (size_t from = static_cast<size_t>(rate) / 2; from + count <= x.size(); from += count) {
    for (double hz = low; hz <= high; hz += 10) {
      const double a = amplitude(x, from, count, hz, rate);
      power += a * a;
    }
  }
  return 10 * std::log10(power / (static_cast<double>(x.size()) / static_cast<double>(count)));
}

// A step or a corner stands out in the third difference, smooth sound does not.
double roughest(const std::vector<float>& x, size_t from, size_t to) {
  double worst = 0;
  for (size_t i = std::max<size_t>(from, 3); i < std::min(to, x.size()); ++i) {
    worst = std::max(worst, std::abs(double{x[i]} - 3 * double{x[i - 1]} + 3 * double{x[i - 2]} - x[i - 3]));
  }
  return worst;
}

double peak(const std::vector<float>& x) {
  double worst = 0;
  for (const float v : x) worst = std::isfinite(v) ? std::max(worst, double{std::abs(v)}) : 1e9;
  return worst;
}

}  // namespace

TEST(engine_pitch_follows_rpm) {
  for (const int rate : {48000, 44100}) {
    for (const float rpm : {1500.0f, 3500.0f, 6000.0f}) {
      for (const float load : {0.1f, 1.0f}) {
        Synth synth;
        std::vector<float> out;
        render(synth, driving(rpm, load, 0, kGravel), 0.8, out, rate);
        const double firing = rpm / 60 * 4;
        if (!CHECK_NEAR(dominant_frequency(mono(out), rate), firing, 0.03 * firing)) {
          std::printf("  %d Hz, %g rpm, load %g\n", rate, rpm, load);
        }
      }
    }
  }
}

TEST(engine_brighter_under_load) {
  double brightness[2];
  for (const int loaded : {0, 1}) {
    Synth synth;
    std::vector<float> out;
    render(synth, driving(3500, static_cast<float>(loaded), 0, kGravel), 1.5, out);
    brightness[loaded] = band_db(mono(out), 1000, 4000) - band_db(mono(out), 200, 260);
  }
  CHECK(brightness[1] > brightness[0] + 3);
}

TEST(no_clicks_on_state_change) {
  struct Change {
    const char* name;
    AudioState from, to;
  };
  AudioState airborne = driving(6500, 0.2f, 30, kGravel);
  for (auto& wheel : airborne.wheel) wheel.load = 0;
  const Change changes[] = {
      {"rpm", driving(900, 0.1f, 0, kGravel), driving(6500, 0.1f, 0, kGravel)},
      {"load", driving(3000, 0, 0, kGravel), driving(3000, 1, 0, kGravel)},
      {"engine start", AudioState{}, driving(3000, 1, 0, kGravel)},
      {"speed", driving(3000, 0.5f, 0, kSand), driving(3000, 0.5f, 47, kSand)},
      {"sand to wet mud", driving(3000, 0.5f, 25, kSand), driving(3000, 0.5f, 25, kWetMud)},
      {"wet to firm mud", driving(3000, 0.5f, 25, kWetMud), driving(3000, 0.5f, 25, kFirmMud)},
      {"wheelspin", bogged(5000, 1, 0, 0, kWetMud), bogged(5000, 1, 14, 0.35f, kWetMud)},
      {"take-off", driving(5000, 0.8f, 30, kGravel), airborne},
  };
  constexpr size_t second = 48000;
  for (const Change& change : changes) {
    for (const bool forward : {true, false}) {
      Synth synth;
      std::vector<float> stereo;
      render(synth, forward ? change.from : change.to, 2, stereo);
      render(synth, forward ? change.to : change.from, 2, stereo);
      std::vector<float> x = mono(stereo);
      const double steady = std::max(roughest(x, second, 2 * second), roughest(x, 3 * second, 4 * second));
      const double at_change = roughest(x, 2 * second - 50, 2 * second + second / 10);
      if (!CHECK(steady > 0) || !CHECK(at_change <= 1.25 * steady + 1e-3)) {
        std::printf("  %s %s: %g, steady %g\n", change.name, forward ? "on" : "off", at_change, steady);
      }
    }
  }

  // The same measure must see a real click.
  Synth synth;
  std::vector<float> stereo;
  render(synth, driving(3000, 1, 0, kSand), 2, stereo);
  std::vector<float> x = mono(stereo);
  const double steady = roughest(x, second, 2 * second);
  for (size_t i = second + second / 2; i < x.size(); ++i) x[i] += 0.05f;
  CHECK(roughest(x, second, 2 * second) > 1.25 * steady + 1e-3);
}

TEST(never_clips) {
  constexpr float inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
  AudioState worst = bogged(7000, 1, 25, 0.5f, kGravel);
  worst.speed = 47;
  worst.wheel[0].material = worst.wheel[1].material = kWetMud;
  Synth synth;
  std::vector<float> out;
  size_t loud = 0;
  for (int i = 0; i < 100; ++i) {
    worst.impacts = i % 5 == 0 ? 1.0f : 0.0f;
    worst.wheel[i % 4].suction_release = i % 7 == 0 ? 1.0f : 0.0f;
    render(synth, worst, 0.03, out);
  }
  CHECK_IN_RANGE(peak(out), 0.2, 0.999);
  for (const float v : out) loud += std::abs(v) > 0.9f;
  // Staying below 1 by squashing everything flat would sound clipped too.
  CHECK(loud < out.size() / 200);

  for (const float bad : {inf, -inf, nan, 1e30f, -1e30f}) {
    AudioState state;
    state.rpm = state.load = state.speed = state.impacts = bad;
    for (auto& wheel : state.wheel) {
      wheel.slip = wheel.sinkage = wheel.suction_release = wheel.load = bad;
      wheel.material = 255;
    }
    out.clear();
    render(synth, state, 0.3, out);
    CHECK(peak(out) < 0.999);
  }
  out.clear();
  render(synth, driving(3000, 0.5f, 10, kGravel), 1, out);
  CHECK_IN_RANGE(peak(out), 0.02, 0.999);
}

TEST(bogged_wheel_louder_in_mud_band) {
  const auto mud_band = [](const AudioState& state) {
    Synth synth;
    std::vector<float> out;
    render(synth, state, 3, out);
    return band_db(mono(out), 150, 700);
  };
  const double deep = mud_band(bogged(0, 0, 8, 0.3f, kWetMud));
  CHECK(deep > mud_band(bogged(0, 0, 8, 0.02f, kWetMud)) + 6);
  CHECK(deep > mud_band(bogged(0, 0, 8, 0.3f, kGravel)) + 6);
  CHECK(deep > mud_band(bogged(0, 0, 0, 0.3f, kWetMud)) + 20);
  // Still audible over the engine that spins the wheel.
  CHECK(mud_band(bogged(4500, 1, 8, 0.3f, kWetMud)) > mud_band(bogged(4500, 1, 8, 0.02f, kWetMud)) + 2);
}

TEST(events_sound_once) {
  const auto energy = [](const std::vector<float>& x, size_t from, size_t to) {
    double sum = 0;
    for (size_t i = from; i < to; ++i) sum += double{x[i]} * x[i];
    return sum;
  };
  for (const bool suction : {true, false}) {
    AudioState state;
    Synth synth;
    std::vector<float> out;
    render(synth, state, 0.5, out);
    CHECK(peak(out) < 1e-4);
    (suction ? state.wheel[2].suction_release : state.impacts) = 0.8f;
    render(synth, state, 2, out);
    const std::vector<float> x = mono(out);
    const double first = energy(x, 24000, 48000);
    CHECK(first > 1);
    CHECK(energy(x, 72000, 120000) < 1e-3 * first);
  }
}

TEST(sound_does_not_depend_on_block_size) {
  std::vector<float> reference, other;
  AudioState state = bogged(4000, 1, 8, 0.2f, kGravel);
  state.wheel[1].material = kWetMud;
  Synth a, b;
  render(a, state, 0.5, reference, 48000, 512);
  render(b, state, 0.5, other, 48000, 37);
  CHECK(reference == other);
}

TEST(one_second_renders_under_50_ms) {
  AudioState state = bogged(6500, 1, 20, 0.4f, kGravel);
  state.speed = 45;
  state.wheel[0].material = state.wheel[1].material = kWetMud;
  Synth synth;
  std::vector<float> block(2 * 512);
  double best = 1e9;
  // Best of five: other work on the machine must not decide the result.
  for (int attempt = 0; attempt < 5; ++attempt) {
    const auto start = std::chrono::steady_clock::now();
    for (int frames = 0; frames < 48000; frames += 512) {
      state.impacts = frames % 4096 == 0 ? 1.0f : 0.0f;
      synth.render(state, block.data(), 512, 48000);
    }
    const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - start;
    best = std::min(best, elapsed.count());
  }
  std::printf("  1 s of sound in %.2f ms\n", best);
  CHECK(best < 50);
}

TEST(render_does_not_allocate) {
  AudioState state = bogged(6500, 1, 20, 0.4f, kGravel);
  Synth synth;
  std::vector<float> block(2 * 512);
  const int before = allocations;
  for (int i = 0; i < 200; ++i) {
    state.impacts = state.wheel[0].suction_release = i % 3 == 0 ? 1.0f : 0.0f;
    state.wheel[1].material = static_cast<uint8_t>(i / 50);
    synth.render(state, block.data(), 512, i < 100 ? 48000 : 44100);
  }
  CHECK(allocations == before);
}

TEST(levels_come_from_tuning) {
  Tuning tuning;
  AudioLevels levels(tuning);
  Synth synth;
  std::vector<float> out;
  CHECK(tuning.set("audio.engine", 0));
  synth.set_mix(levels.mix());
  render(synth, driving(3000, 1, 0, kGravel), 0.5, out);
  CHECK(peak(out) < 1e-4);
  CHECK(tuning.set("audio.engine", 1));
  synth.set_mix(levels.mix());
  render(synth, driving(3000, 1, 0, kGravel), 0.5, out);
  CHECK(peak(out) > 0.05);
}
