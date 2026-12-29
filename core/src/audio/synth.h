#pragma once

#include <array>
#include <cstdint>

#include "audio/dsp.h"
#include "audio/engine_sound.h"
#include "base/rng.h"
#include "base/tuning.h"

namespace dt {

struct AudioState {
  float rpm = 0;
  float load = 0;   // engine load 0..1
  float speed = 0;  // m/s
  struct Wheel {
    float slip = 0;             // m/s
    float sinkage = 0;          // m
    float suction_release = 0;  // 0..1, sounds when it rises
    float load = 0;             // N, 0 in the air
    uint8_t material = 0;       // order of data/materials.json
  } wheel[4];                   // front left, front right, rear left, rear right
  float impacts = 0;            // suspension and underbody hits 0..1, sounds when it rises
};

struct AudioMix {
  float master = 1, engine = 1, tire = 1, mud = 1, gravel = 1, wind = 1, impacts = 1;
};

class AudioLevels {
 public:
  explicit AudioLevels(Tuning& tuning);
  AudioMix mix() const;

 private:
  float *master_, *engine_, *tire_, *mud_, *gravel_, *wind_, *impacts_;
};

// Neither allocates nor locks after construction. Calls must not overlap.
class Synth {
 public:
  void set_mix(const AudioMix& mix) { mix_ = mix; }
  // Before the first render.
  void set_engine(const EngineSound& sound) { sound_ = sound; }
  void render(const AudioState& state, float* stereo, int frames, int rate);

 private:
  static constexpr int kMaterials = 4;

  struct Bank {
    dsp::Filter body, throat, tone, rasp, echo_dark, intake, knock;
    std::array<float, 8192> pipe{};
  };
  struct Engine {
    float phase = 0, strength = 0, pace = 1;
    int cylinder = 0;
    dsp::Smooth hz, gain, sharpness, rasp, drive;
    float cutoff = 0, knock = 0, knock_keep = 0, turbo_phase = 0;
    dsp::Smooth turbo_hz, turbo_gain;
    float pipe_delay[2] = {1, 1};
    int pipe_at = 0;
    Bank bank[2];
  };
  struct Wheel {
    std::array<float, kMaterials> share{};
    dsp::Smooth roll, churn, crunch, lug_hz, lug_depth;
    float hz = 0, churn_hz = 0, lug_phase = 0, lug_strength = 0;
    dsp::Filter roll_filter, roll_dark, churn_filter, wet_filter, churn_dark;
    dsp::Filter small_stones, large_stones, stones_dark;
    float patch = 1, patch_goal = 1;
    float stones_per_sample = 0;
    float seen_release = 0;
  };
  struct Wind {
    dsp::Smooth gain;
    float gust = 0, gust_goal = 0, hz = 0;
    dsp::Filter filter[2], dark[2];
  };
  // A short sound of its own: a tone, filtered noise or both.
  struct Grain {
    bool active = false;
    int delay = 0, attack = 1, age = 0;
    float hz = 0, bend = 1, phase = 0, tone = 0, noise = 0, q = 1;
    float level = 0, decay = 0, left = 0, right = 0;
    dsp::Filter filter;
  };
  struct GrainShape {
    float hz, bend_octaves_per_s, tone, noise, q, attack_s, decay_s, delay_s;
  };

  void render_block(const AudioState& state);
  void control(const AudioState& state);
  void control_engine(const AudioState& state);
  void control_wheel(int index, const AudioState& state);
  void control_grains();
  void add_engine(float* left, float* right);
  void add_wheel(int index, float* left, float* right);
  void add_wind(float* left, float* right);
  void add_grains(float* left, float* right);
  void start(const GrainShape& shape, float level, float pan, int reserve);
  float share_after(float seconds) const;
  bool chance(float per_second);

  AudioMix mix_;
  EngineSound sound_;
  Rng rng_{0x7472756b};
  float rate_ = 0;
  bool started_ = false;

  Engine engine_;
  Wheel wheel_[4];
  Wind wind_;
  std::array<Grain, 64> grains_{};
  float seen_impact_ = 0;

  dsp::Smooth master_;
  float dc_in_[2] = {}, dc_out_[2] = {};
  float limiter_ = 0;

  // Always made in whole blocks, so the size of the caller's buffer has no influence on the sound.
  float block_[2][dsp::kControlSamples] = {};
  int next_ = dsp::kControlSamples;
};

}  // namespace dt
