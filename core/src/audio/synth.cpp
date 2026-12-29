#include "audio/synth.h"

namespace dt {

using dsp::kControlSamples;

namespace {

// Fixed differences between cylinders, scaled by the unevenness of the engine.
constexpr float kCylinderPattern[EngineSound::kMostCylinders] = {1, -0.87f, -0.53f, 0.67f, -1, 0.87f, 0.6f, -0.73f,
                                                                 0.4f, -0.3f, 0.8f, -0.6f, 0.2f, -0.9f, 0.5f, -0.1f};
constexpr float kExhaustSoundSpeed = 480;  // m/s, hot gas

constexpr float kLugPitch = 0.11f;  // m
constexpr float kStaticWheelLoad = 4900;

struct RollSound {
  float hz, hz_per_mps, level, lug_depth;
};
constexpr RollSound kRoll[] = {
    {520, 14, 0.18f, 0.10f},   // sand
    {330, 5, 0.26f, 0.35f},    // wet mud
    {240, 7, 0.26f, 0.50f},    // firm mud
    {260, 5, 0.34f, 0.45f},    // gravel
};
constexpr int kWetMud = 1, kFirmMud = 2, kGravel = 3;

float clean(float value, float low, float high) {
  return value >= low ? std::min(value, high) : low;  // NaN becomes low
}

// Linear up to the knee, never reaches 1.
float soft_clip(float x) {
  constexpr float knee = 0.75f, room = 0.23f;
  const float size = std::abs(x);
  return size <= knee ? x : std::copysign(knee + room * std::tanh((size - knee) / room), x);
}

float fast_sine(float turns) {
  const float x = turns - std::floor(turns) - 0.5f;
  const float y = x * (8 - 16 * std::abs(x));
  return -y * (0.775f + 0.225f * std::abs(y));
}

}  // namespace

AudioLevels::AudioLevels(Tuning& tuning)
    : master_(tuning.add("audio.master", "Audio", 1, 0, 2)),
      engine_(tuning.add("audio.engine", "Audio", 1, 0, 2)),
      tire_(tuning.add("audio.tire", "Audio", 1, 0, 2)),
      mud_(tuning.add("audio.mud", "Audio", 1, 0, 2)),
      gravel_(tuning.add("audio.gravel", "Audio", 1, 0, 2)),
      wind_(tuning.add("audio.wind", "Audio", 1, 0, 2)),
      impacts_(tuning.add("audio.impacts", "Audio", 1, 0, 2)) {}

AudioMix AudioLevels::mix() const {
  return {*master_, *engine_, *tire_, *mud_, *gravel_, *wind_, *impacts_};
}

float Synth::share_after(float seconds) const { return 1 - std::exp(-kControlSamples / (seconds * rate_)); }

bool Synth::chance(float per_second) { return rng_.unit() < per_second * kControlSamples / rate_; }

void Synth::render(const AudioState& state, float* stereo, int frames, int rate) {
  if (frames <= 0) return;
  rate_ = static_cast<float>(std::clamp(rate, 8000, 384000));
  for (int i = 0; i < frames; ++i) {
    if (next_ == kControlSamples) {
      render_block(state);
      next_ = 0;
    }
    *stereo++ = block_[0][next_];
    *stereo++ = block_[1][next_++];
  }
}

void Synth::render_block(const AudioState& state) {
  const float dc_keep = 1 - 2 * std::numbers::pi_v<float> * 18 / rate_;
  const float attack = 1 - std::exp(-1 / (0.001f * rate_));
  const float release = 1 - std::exp(-1 / (0.25f * rate_));

  control(state);
  float side[2][kControlSamples] = {};
  add_engine(side[0], side[1]);
  for (int i = 0; i < 4; ++i) add_wheel(i, side[0], side[1]);
  add_wind(side[0], side[1]);
  add_grains(side[0], side[1]);

  for (int i = 0; i < kControlSamples; ++i) {
    const float master = master_.next();
    float out[2];
    for (int s = 0; s < 2; ++s) {
      dc_out_[s] = side[s][i] - dc_in_[s] + dc_keep * dc_out_[s];
      dc_in_[s] = side[s][i];
      out[s] = master * dc_out_[s];
    }
    const float level = std::max(std::abs(out[0]), std::abs(out[1]));
    limiter_ += (level - limiter_) * (level > limiter_ ? attack : release);
    const float gain = limiter_ > 0.6f ? 0.6f / limiter_ : 1;
    for (int s = 0; s < 2; ++s) block_[s][i] = soft_clip(gain * out[s]);
  }
}

void Synth::control(const AudioState& state) {
  master_.aim(clean(mix_.master, 0, 4), share_after(0.03f));
  control_engine(state);
  for (int i = 0; i < 4; ++i) control_wheel(i, state);

  const float speed = clean(std::abs(state.speed), 0, 120);
  const float rush = std::min(speed / 47, 1.4f);
  if (chance(2.5f)) wind_.gust_goal = rng_.range(-0.3f, 0.3f);
  wind_.gust += (wind_.gust_goal - wind_.gust) * share_after(0.25f);
  wind_.gain.aim(0.34f * rush * rush * (1 + wind_.gust) * mix_.wind, share_after(0.08f));
  wind_.hz += (220 + 700 * rush * (1 + 0.5f * wind_.gust) - wind_.hz) * share_after(0.08f);
  // A band filter alone falls so slowly that white noise still hisses far above its centre.
  for (dsp::Filter& filter : wind_.filter) filter.tune(wind_.hz, 0.6f, rate_);
  for (dsp::Filter& filter : wind_.dark) filter.tune(1.4f * wind_.hz, 0.7f, rate_);

  const float impact = clean(state.impacts, 0, 1);
  if (impact > seen_impact_ + 0.04f) {
    const float hit = (impact - seen_impact_) * mix_.impacts;
    start({62, -1.5f, 1, 0, 1, 0.002f, 0.075f, 0}, 0.75f * hit, 0, 0);
    start({148, -2, 1, 0, 1, 0.001f, 0.035f, 0}, 0.4f * hit, rng_.range(-0.4f, 0.4f), 0);
    start({420, 0, 0, 1, 0.8f, 0.001f, 0.022f, 0}, 0.9f * hit, rng_.range(-0.4f, 0.4f), 0);
    start({rng_.range(900, 1500), 0, 0.5f, 0.5f, 4, 0.001f, 0.045f, 0.012f}, 0.1f * hit, rng_.range(-0.6f, 0.6f), 0);
    seen_impact_ = impact;
  }
  seen_impact_ = std::max(impact, seen_impact_ - seen_impact_ * share_after(0.08f));

  control_grains();
  started_ = true;
}

void Synth::control_engine(const AudioState& state) {
  const float rpm = clean(state.rpm, 0, 12000), load = clean(state.load, 0, 1);
  const float revs = std::min(rpm / 6500, 1.2f);
  const float running = std::clamp((rpm - 150) / 350, 0.0f, 1.0f);
  const float hz = rpm / 120 * static_cast<float>(sound_.cylinders);
  if (!started_) {
    engine_.hz.jump(hz);
    engine_.sharpness.jump(1);
  }
  engine_.hz.aim(hz, share_after(0.015f));
  const float soon = share_after(0.03f);
  engine_.gain.aim(running * std::max(0.35f + 0.65f * revs, 0.55f) * (0.42f + 0.58f * load) * 0.48f * sound_.level *
                       mix_.engine,
                   soon);
  // The blow-down of a cylinder keeps its length in time, so slow running gives short separate beats.
  const float gap = 220 / std::max(hz, 30.0f);
  engine_.sharpness.aim(3 + 5 * load + std::min(gap * gap, 14.0f), soon);
  engine_.rasp.aim(2 * sound_.rasp * (0.1f + 0.9f * load) * (0.3f + 0.7f * revs), soon);
  engine_.drive.aim(1 + 1.2f * load, soon);
  engine_.cutoff += (sound_.brightness * (900 + 1200 * revs + 4200 * load) - engine_.cutoff) * soon;
  engine_.knock_keep = std::exp(-1 / (0.0016f * rate_));
  engine_.turbo_hz.aim(900 + 5200 * std::min(revs * (0.45f + 0.55f * load), 1.0f), share_after(0.35f));
  engine_.turbo_gain.aim(0.05f * sound_.turbo * running * load * revs, share_after(0.25f));
  for (int side = 0; side < 2; ++side) {
    // The two exhausts differ slightly in length, which spreads them apart.
    const float length = side == 0 ? 1.0f : 1.07f;
    Bank& bank = engine_.bank[side];
    engine_.pipe_delay[side] = std::clamp(2 * sound_.pipe_m * length / kExhaustSoundSpeed * rate_, 2.0f,
                                          static_cast<float>(bank.pipe.size() - 2));
    bank.echo_dark.tune(1800, 0.6f, rate_);
    bank.body.tune(sound_.body_hz * length, 0.9f, rate_);
    bank.throat.tune(sound_.throat_hz * length, 1.6f, rate_);
    bank.tone.tune(engine_.cutoff, 0.7f, rate_);
    bank.rasp.tune(sound_.rasp_hz * length, 0.8f, rate_);
    bank.intake.tune(320 + 0.5f * hz, 1.4f, rate_);
    bank.knock.tune(1500 * length, 1.1f, rate_);
  }
}

void Synth::control_wheel(int index, const AudioState& state) {
  const AudioState::Wheel& in = state.wheel[index];
  Wheel& wheel = wheel_[index];
  const float speed = clean(std::abs(state.speed), 0, 120), slip = clean(std::abs(in.slip), 0, 80);
  const float sinkage = clean(in.sinkage, 0, 1);
  const float press = std::sqrt(std::min(clean(in.load, 0, 1e6f) / kStaticWheelLoad, 2.0f));
  const float pan = index % 2 == 0 ? -0.5f : 0.5f;
  const float soon = share_after(0.03f);

  const int material = std::min<int>(in.material, kMaterials - 1);
  RollSound sound{};
  for (int m = 0; m < kMaterials; ++m) {
    const float goal = m == material ? 1.0f : 0.0f;
    wheel.share[m] = started_ ? wheel.share[m] + (goal - wheel.share[m]) * soon : goal;
    sound.hz += wheel.share[m] * kRoll[m].hz;
    sound.hz_per_mps += wheel.share[m] * kRoll[m].hz_per_mps;
    sound.level += wheel.share[m] * kRoll[m].level;
    sound.lug_depth += wheel.share[m] * kRoll[m].lug_depth;
  }
  const float mud = wheel.share[kWetMud] + 0.45f * wheel.share[kFirmMud];

  const float rub = std::min((speed + 0.5f * slip) / 30, 1.5f);
  wheel.roll.aim(sound.level * std::pow(rub, 0.8f) * press * mix_.tire, soon);
  wheel.hz += (sound.hz + sound.hz_per_mps * (speed + 0.5f * slip) - wheel.hz) * soon;
  wheel.roll_filter.tune(wheel.hz, 0.6f, rate_);
  wheel.roll_dark.tune(1.4f * wheel.hz, 0.7f, rate_);
  // Wheels of slightly different size keep their lugs from beating in step.
  wheel.lug_hz.aim((speed + slip) / (kLugPitch * (1 + 0.03f * static_cast<float>(index))), soon);
  wheel.lug_depth.aim(sound.lug_depth, soon);

  const float dig = std::min(slip / 8, 1.5f) + 0.35f * std::min(speed / 20, 1.5f);
  const float depth = std::min(sinkage / 0.25f, 1.3f);
  const float churn = mud * std::min(dig, 1.5f) * depth * std::min(press, 1.0f);
  wheel.churn.aim(0.6f * churn * mix_.mud, soon);
  wheel.churn_hz += (330 + 12 * slip - wheel.churn_hz) * soon;
  wheel.churn_filter.tune(wheel.churn_hz, 0.8f, rate_);
  wheel.wet_filter.tune(900, 0.7f, rate_);
  wheel.churn_dark.tune(2.2f * wheel.churn_hz, 0.7f, rate_);

  if (chance(26 * churn)) {
    const float hz = rng_.range(130, 420);
    start({hz, rng_.range(3, 9), 1, 0.15f, 2, 0.006f, 12 / hz, 0}, rng_.range(0.04f, 0.2f) * mix_.mud, pan, 16);
  }
  if (chance(12 * churn)) {
    start({rng_.range(260, 800), -4, 0, 1, 0.9f, 0.002f, rng_.range(0.012f, 0.035f), 0},
          rng_.range(0.15f, 0.55f) * mix_.mud, pan, 16);
  }

  const float stones = wheel.share[kGravel] * std::min(press, 1.0f);
  // Loose and packed patches follow each other.
  if (chance(4 + 0.35f * speed)) wheel.patch_goal = 0.25f + 1.9f * rng_.unit() * rng_.unit();
  wheel.patch += (wheel.patch_goal - wheel.patch) * share_after(0.035f);
  wheel.crunch.aim(0.75f * wheel.patch * stones * std::min(0.45f + slip / 14 + speed / 60, 1.2f) * mix_.gravel, soon);
  // More stones than this melt into plain noise.
  wheel.stones_per_sample = std::min(5 * speed + 12.5f * slip, 110.0f) / rate_;
  wheel.small_stones.tune(900, 0.8f, rate_);
  wheel.large_stones.tune(320, 0.9f, rate_);
  wheel.stones_dark.tune(1500, 0.7f, rate_);
  // Thrown stones hit the wheel arch.
  if (chance(stones * std::min(1.2f * std::max(slip - 1, 0.0f) + 0.25f * speed, 22.0f))) {
    start({rng_.range(300, 850), 0, 0.12f, 1, 0.9f, 0.0005f, rng_.range(0.004f, 0.011f), 0},
          rng_.range(0.08f, 0.4f) * mix_.gravel, pan, 16);
  }

  const float release = clean(in.suction_release, 0, 1);
  if (release > wheel.seen_release + 0.04f) {
    const float pull = (release - wheel.seen_release) * mix_.mud;
    start({190, 9, 0, 1, 2.2f, 0.06f, 0.09f, 0}, 1.5f * pull, pan, 0);
    start({115, 7, 1, 0.1f, 1, 0.008f, 0.07f, 0.1f}, 0.6f * pull, pan, 0);
    start({700, -5, 0, 1, 0.8f, 0.002f, 0.03f, 0.12f}, 0.7f * pull, pan, 0);
    wheel.seen_release = release;
  }
  wheel.seen_release = std::max(release, wheel.seen_release - wheel.seen_release * share_after(0.08f));
}

void Synth::start(const GrainShape& shape, float level, float pan, int reserve) {
  int free = 0;
  Grain* grain = nullptr;
  for (Grain& g : grains_) {
    if (g.active) continue;
    grain = &g;
    ++free;
  }
  // Common grains leave room for the rare loud ones; a playing one is never cut off.
  if (!(level > 0) || free <= reserve) return;
  const float right = 0.5f + 0.5f * std::clamp(pan, -1.0f, 1.0f);
  *grain = {};
  grain->active = true;
  grain->delay = static_cast<int>(shape.delay_s * rate_);
  grain->attack = std::max(1, static_cast<int>(shape.attack_s * rate_));
  grain->hz = shape.hz;
  grain->bend = std::exp2(shape.bend_octaves_per_s * kControlSamples / rate_);
  grain->tone = shape.tone;
  grain->noise = shape.noise;
  grain->q = shape.q;
  grain->level = level;
  grain->decay = std::exp(-1 / (shape.decay_s * rate_));
  grain->left = std::sqrt(1 - right);
  grain->right = std::sqrt(right);
}

void Synth::control_grains() {
  for (Grain& grain : grains_) {
    if (!grain.active) continue;
    if (grain.level < 2e-5f) {
      grain.active = false;
      continue;
    }
    if (grain.age > 0) grain.hz *= grain.bend;
    grain.filter.tune(grain.hz, grain.q, rate_);
  }
}

void Synth::add_engine(float* left, float* right) {
  for (int i = 0; i < kControlSamples; ++i) {
    engine_.phase += engine_.pace * engine_.hz.next() / rate_;
    if (engine_.phase >= 1) {
      engine_.phase -= 1;
      engine_.cylinder = (engine_.cylinder + 1) % sound_.cylinders;
      // Combustion varies from one cycle to the next, most when idling.
      const float unrest = sound_.unrest * (1.3f - 0.8f * std::min(engine_.rasp.goal(), 1.0f));
      engine_.strength =
          (1 + sound_.unevenness * kCylinderPattern[engine_.cylinder]) * (1 + rng_.range(-unrest, unrest));
      engine_.pace = 1 + 0.25f * rng_.range(-unrest, unrest);
      engine_.knock = sound_.knock * engine_.strength;
    }
    const float pulse = engine_.strength * dsp::hump(engine_.phase, 0.42f, engine_.sharpness.next());
    const float gain = engine_.gain.next(), rasp = engine_.rasp.next(), drive = engine_.drive.next();
    const float hiss = rng_.range(-1, 1);
    engine_.knock *= engine_.knock_keep;
    engine_.turbo_phase += engine_.turbo_hz.next() / rate_;
    engine_.turbo_phase -= std::floor(engine_.turbo_phase);
    const float turbo = engine_.turbo_gain.next() * fast_sine(engine_.turbo_phase);
    float side[2];
    for (int s = 0; s < 2; ++s) {
      Bank& bank = engine_.bank[s];
      // Each side also hears the other through the shared cross pipe.
      const float x = pulse * (sound_.bank[engine_.cylinder] == s ? 1.0f : sound_.cross);
      // The open end sends each pulse back upside down, which gives the engine its own voice at every speed.
      const int size = static_cast<int>(bank.pipe.size());
      const float at = static_cast<float>(engine_.pipe_at) - engine_.pipe_delay[s] + static_cast<float>(size);
      const int whole = static_cast<int>(at);
      const float part = at - static_cast<float>(whole);
      const float back = bank.pipe[whole % size] * (1 - part) + bank.pipe[(whole + 1) % size] * part;
      const float piped = x - sound_.pipe_echo * bank.echo_dark.low(back);
      bank.pipe[engine_.pipe_at] = piped;

      const float rough = x * hiss;
      float y = 0.8f * piped + 0.35f * bank.body.band(piped) + 0.7f * bank.throat.band(piped) + 0.25f * rough * rasp;
      y = std::tanh(drive * (y - 0.3f)) / std::sqrt(drive);
      const float intake = sound_.intake * (drive - 1) * bank.intake.band(x);
      const float knock = bank.knock.band(engine_.knock * hiss);
      side[s] = gain * (bank.tone.low(y + intake) + 0.5f * rasp * bank.rasp.band(rough) + 1.4f * knock + turbo);
    }
    engine_.pipe_at = (engine_.pipe_at + 1) % static_cast<int>(engine_.bank[0].pipe.size());
    left[i] += 0.8f * side[0] + 0.2f * side[1];
    right[i] += 0.2f * side[0] + 0.8f * side[1];
  }
}

void Synth::add_wheel(int index, float* left, float* right) {
  Wheel& wheel = wheel_[index];
  const float to_right = index % 2 == 0 ? 0.5f : 0.866f, to_left = index % 2 == 0 ? 0.866f : 0.5f;
  for (int i = 0; i < kControlSamples; ++i) {
    wheel.lug_phase += wheel.lug_hz.next() / rate_;
    if (wheel.lug_phase >= 1) {
      wheel.lug_phase -= std::floor(wheel.lug_phase);
      const float unit = rng_.unit();
      wheel.lug_strength = 0.5f + 0.9f * unit * unit;
    }
    const float lug = wheel.lug_strength * dsp::hump(wheel.lug_phase, 0.7f, 1.5f);
    const float hiss = rng_.range(-1, 1), depth = wheel.lug_depth.next();
    const float roll = wheel.roll.next() * (1 - depth + 2 * depth * lug) * wheel.roll_dark.low(wheel.roll_filter.band(hiss));
    const float slap = lug * hiss;
    const float churn = wheel.churn.next() * wheel.churn_dark.low(1.6f * wheel.churn_filter.band(slap + 0.15f * hiss) +
                                                                    0.18f * wheel.wet_filter.band(slap));
    // Always the same number of draws, so other wheels sound alike with and without stones.
    const float hit = rng_.unit(), size = rng_.unit(), side = rng_.unit() < 0.5f ? -1.0f : 1.0f;
    float small = 0, large = 0;
    if (hit < wheel.stones_per_sample) (size > 0.8f ? large : small) = side * (0.1f + 5 * size * size * size * size);
    const float stones =
        wheel.crunch.next() *
        wheel.stones_dark.low(wheel.small_stones.band(small) + 2.2f * wheel.large_stones.band(large));
    left[i] += to_left * (roll + churn + stones);
    right[i] += to_right * (roll + churn + stones);
  }
}

void Synth::add_wind(float* left, float* right) {
  for (int i = 0; i < kControlSamples; ++i) {
    const float gain = wind_.gain.next(), shared = 0.5f * rng_.range(-1, 1);
    left[i] += gain * wind_.dark[0].low(wind_.filter[0].band(shared + 0.8f * rng_.range(-1, 1)));
    right[i] += gain * wind_.dark[1].low(wind_.filter[1].band(shared + 0.8f * rng_.range(-1, 1)));
  }
}

void Synth::add_grains(float* left, float* right) {
  for (Grain& grain : grains_) {
    if (!grain.active) continue;
    for (int i = 0; i < kControlSamples; ++i) {
      if (grain.delay > 0) {
        --grain.delay;
        continue;
      }
      const float rise = std::min(1.0f, static_cast<float>(++grain.age) / static_cast<float>(grain.attack));
      if (rise >= 1) grain.level *= grain.decay;
      grain.phase += grain.hz / rate_;
      grain.phase -= std::floor(grain.phase);
      float x = grain.tone * fast_sine(grain.phase);
      if (grain.noise > 0) x += grain.noise * grain.filter.band(rng_.range(-1, 1));
      x *= grain.level * rise * rise * (3 - 2 * rise);
      left[i] += grain.left * x;
      right[i] += grain.right * x;
    }
  }
}

}  // namespace dt
