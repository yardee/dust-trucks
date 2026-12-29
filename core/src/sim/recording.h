#pragma once

#include <cstdint>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "dt/dt_api.h"
#include "sim/simulation.h"

namespace dt {

bool same_input(const dt_input& a, const dt_input& b);

// Everything that has gone into a simulation since it was created. Input stays in force until the next event.
struct History {
  struct Event {
    uint64_t tick;  // the first tick it applies to, counted from 0
    bool is_input;
    dt_input input;
    uint16_t tunable;
    float value;
  };
  std::string world, vehicle;
  uint32_t seed = 0;
  uint64_t fingerprint = 0;  // of the data files
  std::vector<std::pair<std::string, float>> tunables;  // in the order of the table, at the start
  std::vector<Event> events;
};

// `start` is the tick at which the recording was switched on; the events before it lead up to that state.
struct Recording {
  History history;
  uint64_t start = 0, end = 0;
};

// Writes as the game runs, so a crash loses at most the last second.
class RecordingFile {
 public:
  // Throws an error naming the file.
  RecordingFile(const std::string& path, const History& history, uint64_t start);

  void add(const History::Event& event);
  void add_progress(uint64_t tick);  // the recording lasts at least until this tick
  // False when something could not be written.
  bool close(uint64_t end);
  const std::string& path() const { return path_; }

 private:
  std::string path_;
  std::ofstream file_;
};

// Throws an error naming the file. A recording that was cut off ends at the last tick it is known to reach.
Recording load_recording(const std::string& path);

}  // namespace dt
