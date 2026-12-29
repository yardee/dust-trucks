#include "test.h"

#include <algorithm>
#include <cstdlib>
#include <iterator>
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

double rms(const std::vector<float>& x) {
  double sum = 0;
  for (const float v : x) sum += double{v} * v;
  return std::sqrt(sum / static_cast<double>(x.size()));
}

struct Layer {
  const char* name;
  float AudioMix::* level;
};
constexpr Layer kLayers[] = {{"engine", &AudioMix::engine}, {"tire", &AudioMix::tire}, {"mud", &AudioMix::mud},
                             {"gravel", &AudioMix::gravel}, {"wind", &AudioMix::wind}, {"impacts", &AudioMix::impacts}};
constexpr double kAudible = 1e-3;
constexpr double kClick = 0.1;  // of the level

// How steeply a change sets in: 1 = the sound departs by its own level within one control block.
struct Onset {
  double level;  // of the louder of the two sounds
  double plain, with_click;
};

// Two equal synths play one layer and only one gets the change, so what both play cannot hide a click.
Onset onset(const Layer& layer, const AudioState& from, const AudioState& to) {
  constexpr int kBlock = dsp::kControlSamples, kRate = 48000, kMoments = 15;
  constexpr double kBlockSeconds = double{kBlock} / kRate;
  AudioMix mix{1, 0, 0, 0, 0, 0, 0};
  mix.*layer.level = 1;
  Synth synth;
  synth.set_mix(mix);
  std::vector<float> settling, before, after;
  render(synth, from, 0.5, settling, kRate, kBlock);
  Synth changed = synth;
  render(synth, from, 0.5, before, kRate, kBlock);
  render(changed, to, 0.5, after, kRate, kBlock);
  Onset result{std::max(rms(before), rms(after)), 0, 0};
  if (result.level < kAudible) return result;

  std::vector<double> plain, with_click;
  for (int moment = 0; moment < kMoments; ++moment) {
    render(synth, from, 37 * kBlockSeconds, settling, kRate, kBlock);
    changed = synth;
    before.clear();
    after.clear();
    render(synth, from, kBlockSeconds, before, kRate, kBlock);
    render(changed, to, kBlockSeconds, after, kRate, kBlock);
    const std::vector<float> a = mono(before), b = mono(after);
    double steepest = 0, steepest_with_click = 0;
    for (size_t i = 0; i < a.size(); ++i) {
      const double departure = (double{b[i]} - a[i]) / result.level;
      const double blocks = static_cast<double>(i + 1) / kBlock;
      steepest = std::max(steepest, std::abs(departure) / blocks);
      steepest_with_click = std::max(steepest_with_click, std::abs(departure + kClick) / blocks);
    }
    plain.push_back(steepest);
    with_click.push_back(steepest_with_click);
  }
  // The median, because now and then the change also starts or drops a grain and the noise of the two parts ways.
  std::sort(plain.begin(), plain.end());
  std::sort(with_click.begin(), with_click.end());
  result.plain = plain[kMoments / 2];
  result.with_click = with_click[kMoments / 2];
  return result;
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
  constexpr double kSteepest = 0.25;
  int heard[std::size(kLayers)] = {};
  for (const Change& change : changes) {
    for (const bool forward : {true, false}) {
      for (size_t i = 0; i < std::size(kLayers); ++i) {
        const Onset o = onset(kLayers[i], forward ? change.from : change.to, forward ? change.to : change.from);
        if (o.level < kAudible) continue;
        ++heard[i];
        if (!CHECK(o.plain < kSteepest) || !CHECK(o.with_click > 2 * kSteepest)) {
          std::printf("  %s %s, %s: %.3f, with a click %.3f\n", change.name, forward ? "on" : "off", kLayers[i].name,
                      o.plain, o.with_click);
        }
      }
    }
  }
  for (size_t i = 0; i < std::size(kLayers); ++i) {
    // Impacts only sound as events, see below.
    CHECK(heard[i] > 0 || kLayers[i].level == &AudioMix::impacts);
  }
}

TEST(events_start_without_a_click) {
  const AudioState held = bogged(2000, 0.3f, 0, 0.3f, kWetMud), driven = driving(4000, 0.6f, 20, kGravel);
  AudioState released = held, hit = driven;
  released.wheel[2].suction_release = 0.8f;
  hit.impacts = 0.8f;
  const Onset suction = onset(kLayers[2], held, released), impact = onset(kLayers[5], driven, hit);
  std::printf("  suction %.3f, impact %.3f, with a click %.3f and %.3f\n", suction.plain, impact.plain,
              suction.with_click, impact.with_click);
  CHECK(suction.level > kAudible && impact.level > kAudible);
  CHECK(suction.plain < 0.25);
  // A knock has to rise within a millisecond.
  CHECK(impact.plain < 2.5);
  CHECK(suction.with_click > 0.5);
  CHECK(impact.with_click > 2.5);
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

TEST(noise_layers_do_not_hiss) {
  const auto hiss = [](float AudioMix::*layer, const AudioState& state) {
    AudioMix mix{1, 0, 0, 0, 0, 0, 0};
    mix.*layer = 1;
    Synth synth;
    synth.set_mix(mix);
    std::vector<float> out;
    render(synth, state, 3, out);
    const std::vector<float> x = mono(out);
    return band_db(x, 2000, 14000) - band_db(x, 60, 2000);
  };
  CHECK(hiss(&AudioMix::mud, bogged(5000, 1, 11, 0.36f, kWetMud)) < -16);
  CHECK(hiss(&AudioMix::tire, driving(5000, 1, 25, kWetMud)) < -16);
  CHECK(hiss(&AudioMix::tire, driving(5000, 1, 15, kGravel)) < -10);
  CHECK(hiss(&AudioMix::tire, driving(5000, 1, 25, kSand)) < -8);
  CHECK(hiss(&AudioMix::wind, driving(5000, 1, 45, kGravel)) < -14);
}

// Low bass is left out because the ear hardly weighs it.
TEST(mud_does_not_drown_the_engine) {
  const auto level = [](float AudioMix::*layer) {
    AudioMix mix{1, 0, 0, 0, 0, 0, 0};
    mix.*layer = 1;
    Synth synth;
    synth.set_mix(mix);
    std::vector<float> out;
    render(synth, bogged(5000, 1, 11, 0.36f, kWetMud), 3, out);
    return band_db(mono(out), 300, 14000);
  };
  CHECK(level(&AudioMix::mud) < level(&AudioMix::engine) + 2);
}

constexpr const char* kEngines[] = {"v12_petrol", "v8_petrol", "boxer4_petrol", "inline6_diesel"};

TEST(every_engine_fires_at_its_own_rate) {
  for (const char* name : kEngines) {
    const EngineSound sound = load_engine_sound(DT_DATA_DIR "/engine_sounds.json", name);
    for (const float rpm : {900.0f, 2000.0f, 4000.0f, 6000.0f}) {
      AudioMix mix{1, 1, 0, 0, 0, 0, 0};
      Synth synth;
      synth.set_mix(mix);
      synth.set_engine(sound);
      std::vector<float> out;
      render(synth, driving(rpm, 1, 0, kGravel), 2, out);
      const std::vector<float> x = mono(out);
      CHECK(peak(out) < 0.98);
      // Everything periodic lies on multiples of one engine cycle, the firing rate among the strong ones.
      const double cycle = rpm / 120, firing = cycle * sound.cylinders;
      double strongest = 0, at_firing = 0;
      for (int k = 1; k <= 3 * sound.cylinders; ++k) {
        const double a = amplitude(x, 48000, 48000, k * cycle, 48000);
        strongest = std::max(strongest, a);
        if (k % sound.cylinders == 0) at_firing = std::max(at_firing, a);
      }
      if (!CHECK(at_firing > 0.3 * strongest)) std::printf("  %s at %.0f rpm, %.0f Hz\n", name, double{rpm}, firing);
    }
  }
}

TEST(v12_runs_smoother_than_v8) {
  const auto roughness = [](const char* name) {
    AudioMix mix{1, 1, 0, 0, 0, 0, 0};
    Synth synth;
    synth.set_mix(mix);
    synth.set_engine(load_engine_sound(DT_DATA_DIR "/engine_sounds.json", name));
    std::vector<float> out;
    render(synth, driving(3000, 0.7f, 0, kGravel), 2, out);
    const std::vector<float> x = mono(out);
    double below = 0, all = 0;
    const int cylinders = load_engine_sound(DT_DATA_DIR "/engine_sounds.json", name).cylinders;
    for (int k = 1; k <= 4 * cylinders; ++k) {
      const double a = amplitude(x, 48000, 48000, k * 25.0, 48000);
      all += a * a;
      if (k % (cylinders / 2) != 0) below += a * a;
    }
    return below / all;
  };
  CHECK(roughness("v12_petrol") < 0.3 * roughness("v8_petrol"));
}

TEST(broken_engine_sound_names_the_key) {
  std::string message;
  try {
    load_engine_sound(DT_DATA_DIR "/engine_sounds.json", "steam");
  } catch (const std::exception& e) {
    message = e.what();
  }
  CHECK(message.find("engine_sounds.json") != std::string::npos);
  CHECK(message.find("steam") != std::string::npos);
}

// Short decaying tones at random moments are heard as drops of water, too many small stones as plain noise.
TEST(gravel_sounds_like_stones) {
  for (const float speed : {5.0f, 15.0f, 30.0f}) {
    AudioMix mix{1, 0, 0, 0, 0, 0, 0};
    mix.gravel = 1;
    Synth synth;
    synth.set_mix(mix);
    std::vector<float> out;
    render(synth, driving(3000, 0.5f, speed, kGravel), 3, out);
    const std::vector<float> x = mono(out);

    constexpr size_t kWindow = 256;
    double flatness = 0, weight = 0, square = 0, fourth = 0;
    for (size_t i = 24000; i + kWindow <= x.size(); i += kWindow) {
      double log_sum = 0, sum = 0;
      int count = 0;
      for (double hz = 375; hz < 3100; hz += 375) {
        const double a = amplitude(x, i, kWindow, hz, 48000), power = a * a + 1e-16;
        log_sum += std::log(power);
        sum += power;
        ++count;
      }
      flatness += count * std::exp(log_sum / count);
      weight += sum;
    }
    for (const float v : x) {
      square += double{v} * v;
      fourth += double{v} * v * v * v;
    }
    const double even = flatness / weight, spiky = fourth * static_cast<double>(x.size()) / (square * square);
    const double hiss = band_db(x, 2000, 14000) - band_db(x, 60, 2000);
    std::printf("  %2.0f m/s: flatness %.3f, kurtosis %.1f, hiss %.1f dB\n", double{speed}, even, spiky, hiss);
    CHECK(even > 0.15);
    CHECK(spiky > 10);  // 3 is an even hiss
    CHECK(hiss < -8);
  }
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
