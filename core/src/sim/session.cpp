#include "sim/session.h"

#include <stdexcept>
#include <utility>

namespace dt {

History Session::begin(const SimConfig& config, const Simulation& simulation) {
  History history{.world = config.world, .vehicle = config.vehicle, .seed = config.seed,
                  .fingerprint = data_fingerprint(config), .tunables = {}, .events = {}};
  const Tuning& tuning = simulation.tuning();
  for (int i = 0; i < tuning.count(); ++i) history.tunables.emplace_back(tuning.at(i).id, tuning.at(i).value);
  return history;
}

Session::Session(const SimConfig& config)
    : config_(config), simulation_(std::make_unique<Simulation>(config)), history_(begin(config, *simulation_)) {}

void Session::log(const History::Event& event) {
  history_.events.push_back(event);
  if (file_) file_->add(event);
}

void Session::set_tunable(int index, float value) {
  if (!simulation_->set_tunable(index, value)) return;
  log({.tick = simulation_->ticks(), .is_input = false, .input = {}, .tunable = static_cast<uint16_t>(index),
       .value = simulation_->tuning().at(index).value});
}

void Session::apply_events(Simulation& simulation, const History& from, size_t& next, dt_input& input) {
  for (; next < from.events.size() && from.events[next].tick == simulation.ticks(); ++next) {
    const History::Event& event = from.events[next];
    if (event.is_input) input = event.input;
    else simulation.set_tunable(event.tunable, event.value);
  }
}

void Session::tick(const dt_input& host) {
  if (replay_) {
    const size_t before = replay_->next;
    const History& from = replay_->recording.history;
    apply_events(*simulation_, from, replay_->next, replay_->input);
    for (size_t i = before; i < replay_->next; ++i) log(from.events[i]);
    input_ = replay_->input;
  } else if (!same_input(host, input_)) {
    input_ = host;
    log({.tick = simulation_->ticks(), .is_input = true, .input = host, .tunable = 0, .value = 0});
  }
  simulation_->tick(input_);
  const uint64_t done = simulation_->ticks();
  if (file_ && done % Simulation::kRate == 0) file_->add_progress(done);
  if (replay_ && done >= replay_->recording.end) replay_.reset();
}

void Session::record(const std::string& path) {
  if (file_) stop_recording();
  file_.emplace(path, history_, simulation_->ticks());
}

void Session::stop_recording() {
  if (!file_) return;
  const std::string path = file_->path();
  const bool written = file_->close(simulation_->ticks());
  file_.reset();
  if (!written) throw std::runtime_error(path + ": cannot write the recording");
}

void Session::replay(const std::string& path) {
  if (file_ && file_->path() == path) stop_recording();
  Recording recording = load_recording(path);
  const History& history = recording.history;
  SimConfig config = config_;
  config.world = history.world;
  config.vehicle = history.vehicle;
  config.seed = history.seed;
  auto simulation = std::make_unique<Simulation>(config);
  History fresh = begin(config, *simulation);
  bool fits = fresh.fingerprint == history.fingerprint && fresh.tunables.size() == history.tunables.size();
  for (size_t i = 0; fits && i < fresh.tunables.size(); ++i) {
    fits = fresh.tunables[i].first == history.tunables[i].first;
    simulation->set_tunable(static_cast<int>(i), history.tunables[i].second);
  }
  if (!fits) throw std::runtime_error(path + ": was recorded with other data files or another version of the game");
  fresh.tunables = history.tunables;

  Replay replay{.recording = std::move(recording), .next = 0, .input = {}};
  while (simulation->ticks() < replay.recording.start) {
    apply_events(*simulation, replay.recording.history, replay.next, replay.input);
    simulation->tick(replay.input);
  }
  const auto& events = replay.recording.history.events;
  fresh.events.assign(events.begin(), events.begin() + static_cast<std::ptrdiff_t>(replay.next));

  if (file_) stop_recording();
  config_ = std::move(config);
  simulation_ = std::move(simulation);
  history_ = std::move(fresh);
  input_ = replay.input;
  replay_.reset();
  if (replay.recording.end > replay.recording.start) replay_ = std::move(replay);
}

}  // namespace dt
