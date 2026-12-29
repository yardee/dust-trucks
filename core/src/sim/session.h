#pragma once

#include <memory>
#include <optional>
#include <string>

#include "sim/recording.h"
#include "sim/simulation.h"

namespace dt {

// A simulation together with everything that went into it, so that it can be recorded at any time and played again.
class Session {
 public:
  explicit Session(const SimConfig& config);

  // While a recording plays, `host` is not used.
  void tick(const dt_input& host);
  // Applies from the next tick on. The caller must not change sliders while a recording plays.
  void set_tunable(int index, float value);

  // Both throw an error naming the file.
  void record(const std::string& path);
  void stop_recording();
  // Goes to the state in which the recording was switched on, which takes a while when that was long after the
  // start of the game. Leaves the session unchanged on failure.
  void replay(const std::string& path);
  bool replaying() const { return replay_.has_value(); }

  Simulation& simulation() { return *simulation_; }
  const Simulation& simulation() const { return *simulation_; }

 private:
  static History begin(const SimConfig& config, const Simulation& simulation);
  static void apply_events(Simulation& simulation, const History& from, size_t& next, dt_input& input);
  void log(const History::Event& event);

  SimConfig config_;
  std::unique_ptr<Simulation> simulation_;
  History history_;
  dt_input input_{};  // of the last tick
  std::optional<RecordingFile> file_;

  struct Replay {
    Recording recording;
    size_t next = 0;
    dt_input input{};
  };
  std::optional<Replay> replay_;
};

}  // namespace dt
