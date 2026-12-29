#include "sim/runtime.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>
#ifdef __APPLE__
#include <pthread/qos.h>
#endif

#include "sim/pacer.h"

namespace dt {

namespace {

using Clock = std::chrono::steady_clock;

constexpr double kTick = 1.0 / Simulation::kRate;
constexpr double kInputTimeout = 0.5;    // s without dt_set_input after which a running game lets go of everything
constexpr double kMostProgress = 1.5;    // ticks, bridges a tick that comes late
constexpr float kFarthestQuery = 1e6f;   // m

double now() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }

void raise(std::atomic<float>& peak, float value) {
  float seen = peak.load(std::memory_order_relaxed);
  while (value > seen && !peak.compare_exchange_weak(seen, value, std::memory_order_relaxed)) {
  }
}

}  // namespace

void AudioLink::publish(const AudioState& state, const AudioMix& mix) {
  const auto set = [](std::atomic<float>& to, float value) { to.store(value, std::memory_order_relaxed); };
  set(steady_[0], state.rpm);
  set(steady_[1], state.load);
  set(steady_[2], state.speed);
  for (size_t i = 0; i < 4; ++i) {
    const AudioState::Wheel& wheel = state.wheel[i];
    set(steady_[3 + 4 * i], wheel.slip);
    set(steady_[4 + 4 * i], wheel.sinkage);
    set(steady_[5 + 4 * i], wheel.load);
    set(steady_[6 + 4 * i], wheel.material);
    raise(events_[i], wheel.suction_release);
  }
  raise(events_[4], state.impacts);
  const float levels[kLevels] = {mix.master, mix.engine, mix.tire, mix.mud, mix.gravel, mix.wind, mix.impacts};
  for (size_t i = 0; i < kLevels; ++i) set(levels_[i], levels[i]);
}

void AudioLink::set_engine(const EngineSound& sound) {
  engines_.push_back(sound);
  next_engine_.store(&engines_.back(), std::memory_order_release);
}

void AudioLink::render(float* stereo, int frames, int rate) {
  if (const EngineSound* sound = next_engine_.exchange(nullptr, std::memory_order_acquire)) synth_.set_engine(*sound);
  const auto get = [](const std::atomic<float>& from) { return from.load(std::memory_order_relaxed); };
  AudioState state;
  state.rpm = get(steady_[0]);
  state.load = get(steady_[1]);
  state.speed = get(steady_[2]);
  for (size_t i = 0; i < 4; ++i) {
    state.wheel[i] = {get(steady_[3 + 4 * i]), get(steady_[4 + 4 * i]), events_[i].exchange(0, std::memory_order_relaxed),
                      get(steady_[5 + 4 * i]), static_cast<uint8_t>(get(steady_[6 + 4 * i]))};
  }
  state.impacts = events_[4].exchange(0, std::memory_order_relaxed);
  synth_.set_mix({get(levels_[0]), get(levels_[1]), get(levels_[2]), get(levels_[3]), get(levels_[4]), get(levels_[5]),
                  get(levels_[6])});
  synth_.render(state, stereo, frames, rate);
}

Runtime::Runtime(const SimConfig& config) : session_(config) { begin_session(); }

Runtime::~Runtime() {
  stop();
  try {
    session_.stop_recording();
  } catch (const std::exception&) {
    // Nobody is left to hear about a full disk.
  }
}

void Runtime::begin_session() {
  const Simulation& simulation = session_.simulation();
  ground_.restart(simulation);
  {
    const std::lock_guard lock(mutex_);
    input_ = pressed_ = {};
    changed_sliders_.clear();
    sliders_.clear();
    const Tuning& tuning = simulation.tuning();
    for (int i = 0; i < tuning.count(); ++i) {
      const Tunable& t = tuning.at(i);
      // The host may keep the names although a replay makes a new table.
      sliders_.push_back({names_.insert(t.id).first->c_str(), names_.insert(t.group).first->c_str(), t.value, t.min, t.max});
    }
  }
  audio_.set_engine(simulation.engine_sound());
  audio_.publish(simulation.audio(), simulation.audio_mix());
  publish(0);
}

void Runtime::require_stopped(const char* what) const {
  if (thread_.joinable()) throw std::logic_error(std::string(what) + " works only while the game is stopped");
}

void Runtime::check_running() {
  const std::lock_guard lock(mutex_);
  if (!failure_.empty()) throw std::runtime_error("the simulation has stopped: " + failure_);
}

template <class F>
auto Runtime::between_ticks(F&& f) {
  // A mutex alone would let the simulation run many ticks in a row while it catches up.
  waiting_.fetch_add(1);
  const std::lock_guard lock(session_mutex_);
  waiting_.fetch_sub(1);
  return f();
}

void Runtime::tick(bool real_time) {
  dt_input input;
  std::vector<std::pair<int, float>> sliders;
  {
    const std::lock_guard lock(mutex_);
    input = input_;
    if (real_time && now() - input_time_ > kInputTimeout) {
      input = {};
      input.digital = input_.digital;
    }
    input.low_range |= pressed_.low_range;
    input.diff_lock |= pressed_.diff_lock;
    input.reverse |= pressed_.reverse;
    input.next_camera |= pressed_.next_camera;
    input.reset |= pressed_.reset;
    pressed_ = {};
    sliders.swap(changed_sliders_);
  }
  const bool replaying = session_.replaying();
  if (!replaying) {
    for (const auto& [index, value] : sliders) session_.set_tunable(index, value);
  }
  session_.tick(input);
  const Simulation& simulation = session_.simulation();
  audio_.publish(simulation.audio(), simulation.audio_mix());
  if (replaying) {
    const std::lock_guard lock(mutex_);
    for (size_t i = 0; i < sliders_.size(); ++i) sliders_[i].value = simulation.tuning().at(static_cast<int>(i)).value;
  }
}

void Runtime::publish(double planned) {
  std::shared_ptr<Snapshot> next;
  {
    const std::lock_guard lock(mutex_);
    for (std::shared_ptr<Snapshot>& candidate : pool_) {
      if (!candidate) candidate = std::make_shared<Snapshot>();
      if (candidate.use_count() > 1) continue;
      next = candidate;
      break;
    }
  }
  if (!next) next = std::make_shared<Snapshot>();
  session_.simulation().fill(*next);

  const std::lock_guard lock(mutex_);
  before_ = latest_ && !next->cut ? latest_->frame : next->frame;
  latest_ = std::move(next);
  planned_ = planned;
  replaying_ = session_.replaying();
}

void Runtime::loop() {
#ifdef __APPLE__
  pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
  try {
    Pacer pacer(now(), kTick);
    while (!stopping_) {
      while (!stopping_ && pacer.due(now())) {
        const double planned = pacer.take();
        while (waiting_.load() > 0) std::this_thread::sleep_for(std::chrono::microseconds(20));
        const std::lock_guard lock(session_mutex_);
        tick(true);
        publish(planned);
        if (session_.simulation().ticks() % Simulation::kSoilInterval == 0) ground_.follow(session_.simulation(), false);
      }
      const std::chrono::duration<double> next(pacer.next());
      std::this_thread::sleep_until(Clock::time_point(std::chrono::duration_cast<Clock::duration>(next)));
    }
  } catch (const std::exception& e) {
    const std::lock_guard lock(mutex_);
    failure_ = e.what();
  } catch (...) {
    const std::lock_guard lock(mutex_);
    failure_ = "unknown error";
  }
}

void Runtime::start() {
  check_running();
  if (thread_.joinable()) return;
  {
    const std::lock_guard lock(mutex_);
    before_ = latest_->frame;
    planned_ = input_time_ = now();
  }
  stopping_ = false;
  thread_ = std::thread([this] { loop(); });
}

void Runtime::stop() {
  if (!thread_.joinable()) return;
  stopping_ = true;
  thread_.join();
}

void Runtime::step(int ticks) {
  require_stopped("dt_step");
  if (ticks <= 0) return;
  for (int i = 0; i < ticks; ++i) tick(false);
  publish(0);
}

void Runtime::set_input(const dt_input& input) {
  const std::lock_guard lock(mutex_);
  if (replaying_) return;
  input_ = input;
  input_time_ = now();
  // Kept until the next tick, or a short press between two ticks would be lost.
  pressed_.low_range |= input.low_range;
  pressed_.diff_lock |= input.diff_lock;
  pressed_.reverse |= input.reverse;
  pressed_.next_camera |= input.next_camera;
  pressed_.reset |= input.reset;
}

Runtime::Moment Runtime::moment(dt_frame* before) {
  const std::lock_guard lock(mutex_);
  Moment m{latest_, 1, 0};
  if (before) *before = before_;
  if (thread_.joinable()) {
    m.progress = std::clamp((now() - planned_) / kTick, 0.0, kMostProgress);
    m.late = static_cast<float>((1 - m.progress) * kTick);
  }
  return m;
}

void Runtime::frame(dt_frame* out) {
  check_running();
  dt_frame before;
  Moment m = moment(&before);
  *out = m.progress == 1 ? m.snapshot->frame : interpolate(before, m.snapshot->frame, m.progress);
  const std::lock_guard lock(mutex_);
  m.snapshot.reset();
}

int Runtime::clods(dt_clod* out, int max) {
  Moment m = moment();
  const std::vector<Clod>& clods = m.snapshot->clods;
  const int count = std::min(static_cast<int>(clods.size()), max);
  for (int i = 0; i < count; ++i) out[i] = clod_before(clods[static_cast<size_t>(i)], m.late);
  // The simulation reuses a snapshot once nobody holds it; the lock orders this read before that write.
  const std::lock_guard lock(mutex_);
  m.snapshot.reset();
  return count;
}

int Runtime::spray(dt_spray* out, int max) {
  Moment m = moment();
  int count = 0;
  for (const SprayEmitter& emitter : m.snapshot->spray) {
    if (count < max && spray_before(emitter, m.late, out + count)) ++count;
  }
  const std::lock_guard lock(mutex_);
  m.snapshot.reset();
  return count;
}

int Runtime::rocks(dt_rock* out, int max) const {
  const std::span<const Rock> rocks = session_.simulation().world()->rocks();
  const int count = std::min(static_cast<int>(rocks.size()), max);
  for (int i = 0; i < count; ++i) {
    const Rock& rock = rocks[static_cast<size_t>(i)];
    out[i] = {to_api(rock.pos), to_api(rock.radii), to_api(rock.rot)};
  }
  return count;
}

int Runtime::tiles(const dt_vec3& viewer, dt_tile* out, int max) {
  if (!std::isfinite(viewer.x) || !std::isfinite(viewer.y) || !std::isfinite(viewer.z)) {
    throw std::invalid_argument("the position of the viewer is not a number");
  }
  const auto bounded = [](float v) { return std::clamp(v, -kFarthestQuery, kFarthestQuery); };
  ground_.look_from({bounded(viewer.x), viewer.y, bounded(viewer.z)});
  if (!thread_.joinable()) ground_.follow(session_.simulation(), true);
  return ground_.take(out, max);
}

float Runtime::ground_height(float x, float z) {
  if (!std::isfinite(x) || !std::isfinite(z)) throw std::invalid_argument("the position is not a number");
  const float cx = std::clamp(x, -kFarthestQuery, kFarthestQuery), cz = std::clamp(z, -kFarthestQuery, kFarthestQuery);
  return between_ticks([&] { return session_.simulation().soil().height(cx, cz); });
}

dt_tunable Runtime::tunable(int index) {
  if (index < 0 || index >= tunable_count()) throw std::out_of_range("there is no tunable " + std::to_string(index));
  const std::lock_guard lock(mutex_);
  return sliders_[static_cast<size_t>(index)];
}

void Runtime::set_tunable(const char* id, float value) {
  const std::lock_guard lock(mutex_);
  const auto it = std::find_if(sliders_.begin(), sliders_.end(), [&](const dt_tunable& t) { return std::string_view(t.id) == id; });
  if (it == sliders_.end()) throw std::invalid_argument(std::string("there is no tunable ") + id);
  if (std::isnan(value)) throw std::invalid_argument(std::string("the value for ") + id + " is not a number");
  if (replaying_) throw std::logic_error(std::string(id) + " cannot be changed while a recording plays");
  it->value = std::clamp(value, it->min, it->max);
  changed_sliders_.emplace_back(static_cast<int>(it - sliders_.begin()), it->value);
}

void Runtime::record(const char* path) {
  between_ticks([&] {
    if (path) session_.record(path);
    else session_.stop_recording();
  });
}

void Runtime::replay(const std::string& path) {
  require_stopped("dt_replay");
  session_.replay(path);
  begin_session();
}

uint64_t Runtime::hash() {
  return between_ticks([&] { return session_.simulation().hash(); });
}

}  // namespace dt
