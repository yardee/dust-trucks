#pragma once

#include <array>
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "audio/synth.h"
#include "sim/ground_view.h"
#include "sim/session.h"

namespace dt {

// Carries the sound of the latest tick to the audio thread without locks. Values of two neighbouring ticks may mix.
class AudioLink {
 public:
  void publish(const AudioState& state, const AudioMix& mix);
  void set_engine(const EngineSound& sound);
  void render(float* stereo, int frames, int rate);

 private:
  static constexpr int kSteady = 3 + 4 * 4, kEvents = 5, kLevels = 7;
  std::array<std::atomic<float>, kSteady> steady_{};
  std::array<std::atomic<float>, kEvents> events_{};  // the highest since the last render
  std::array<std::atomic<float>, kLevels> levels_{};
  std::deque<EngineSound> engines_;
  std::atomic<const EngineSound*> next_engine_{nullptr};
  Synth synth_;
};

// A session with its own thread, or driven tick by tick, and what the host sees of it.
class Runtime {
 public:
  explicit Runtime(const SimConfig& config);
  ~Runtime();

  // All of these may throw, with a message for the host.
  void start();
  void stop();
  void step(int ticks);
  void set_input(const dt_input& input);
  void frame(dt_frame* out);
  int tiles(const dt_vec3& viewer, dt_tile* out, int max);
  int clods(dt_clod* out, int max);
  int spray(dt_spray* out, int max);
  int rocks(dt_rock* out, int max) const;
  float ground_height(float x, float z);
  int tunable_count() const { return static_cast<int>(sliders_.size()); }
  dt_tunable tunable(int index);
  void set_tunable(const char* id, float value);
  void record(const char* path);
  void replay(const std::string& path);
  uint64_t hash();
  void render_audio(float* stereo, int frames, int rate) { audio_.render(stereo, frames, rate); }

 private:
  struct Moment {
    std::shared_ptr<const Snapshot> snapshot;
    double progress;  // 0 at the tick before the snapshot, 1 at the snapshot
    float late;       // s
  };

  void loop();
  void tick(bool real_time);
  void publish(double planned);
  void begin_session();
  void require_stopped(const char* what) const;
  template <class F>
  auto between_ticks(F&& f);
  Moment moment(dt_frame* before = nullptr);
  void check_running();

  std::mutex session_mutex_;
  std::atomic<int> waiting_{0};
  Session session_;
  GroundView ground_;
  AudioLink audio_;
  std::set<std::string> names_;

  std::mutex mutex_;  // for the members up to the thread, held only for moments
  dt_input input_{};
  dt_input pressed_{};  // buttons that went down since the last tick
  double input_time_ = 0;
  std::vector<std::pair<int, float>> changed_sliders_;
  std::vector<dt_tunable> sliders_;
  bool replaying_ = false;
  std::array<std::shared_ptr<Snapshot>, 4> pool_;
  std::shared_ptr<const Snapshot> latest_;
  dt_frame before_{};
  double planned_ = 0;
  std::string failure_;

  std::thread thread_;
  std::atomic<bool> stopping_{false};
};

}  // namespace dt
