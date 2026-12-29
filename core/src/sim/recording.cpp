#include "sim/recording.h"

#include <bit>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <string_view>

namespace dt {

namespace {

constexpr std::string_view kMagic = "DUSTREC\n";
constexpr uint32_t kVersion = 1;
constexpr uint64_t kLatestStart = 24ull * 3600 * Simulation::kRate;  // a later one is damage, not a long game
static_assert(std::endian::native == std::endian::little);

enum Tag : uint8_t { kInput = 'I', kTunable = 'T', kStart = 'S', kProgress = 'P', kEnd = 'E' };

template <class T>
void put(std::string& out, T value) {
  char bytes[sizeof(T)];
  std::memcpy(bytes, &value, sizeof(T));
  out.append(bytes, sizeof(T));
}
void put_text(std::string& out, const std::string& text) {
  put(out, static_cast<uint32_t>(text.size()));
  out += text;
}

struct CutOff {};

struct Reader {
  std::string_view left;

  std::string_view take(size_t bytes) {
    if (left.size() < bytes) throw CutOff{};
    const std::string_view part = left.substr(0, bytes);
    left.remove_prefix(bytes);
    return part;
  }
  template <class T>
  T get() {
    T value;
    std::memcpy(&value, take(sizeof(T)).data(), sizeof(T));
    return value;
  }
  std::string text() { return std::string(take(get<uint32_t>())); }
};

constexpr float dt_input::* kAxes[] = {&dt_input::throttle, &dt_input::brake, &dt_input::steer, &dt_input::handbrake,
                                       &dt_input::look_x, &dt_input::look_y};
constexpr uint8_t dt_input::* kButtons[] = {&dt_input::digital, &dt_input::low_range, &dt_input::diff_lock,
                                            &dt_input::reverse, &dt_input::next_camera, &dt_input::reset};

std::string encode(const History::Event& e) {
  std::string out;
  put(out, e.is_input ? kInput : kTunable);
  put(out, e.tick);
  if (e.is_input) {
    for (const auto axis : kAxes) put(out, e.input.*axis);
    for (const auto button : kButtons) put(out, e.input.*button);
  } else {
    put(out, e.tunable);
    put(out, e.value);
  }
  return out;
}

std::string encode(Tag tag, uint64_t tick) {
  std::string out;
  put(out, tag);
  put(out, tick);
  return out;
}

}  // namespace

bool same_input(const dt_input& a, const dt_input& b) {
  for (const auto axis : kAxes) {
    if (std::bit_cast<uint32_t>(a.*axis) != std::bit_cast<uint32_t>(b.*axis)) return false;
  }
  for (const auto button : kButtons) {
    if (a.*button != b.*button) return false;
  }
  return true;
}

RecordingFile::RecordingFile(const std::string& path, const History& history, uint64_t start)
    : path_(path), file_(path, std::ios::binary | std::ios::trunc) {
  std::string out(kMagic);
  put(out, kVersion);
  put_text(out, history.world);
  put_text(out, history.vehicle);
  put(out, history.seed);
  put(out, history.fingerprint);
  put(out, static_cast<uint32_t>(history.tunables.size()));
  for (const auto& [id, value] : history.tunables) {
    put_text(out, id);
    put(out, value);
  }
  out += encode(kStart, start);
  for (const History::Event& event : history.events) out += encode(event);
  file_ << out << std::flush;
  if (!file_) throw std::runtime_error(path + ": cannot write the recording");
}

void RecordingFile::add(const History::Event& event) { file_ << encode(event); }

void RecordingFile::add_progress(uint64_t tick) { file_ << encode(kProgress, tick) << std::flush; }

bool RecordingFile::close(uint64_t end) {
  file_ << encode(kEnd, end);
  file_.close();
  return !file_.fail();
}

Recording load_recording(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
  if (!file) throw std::runtime_error(path + ": cannot read the recording");
  Reader in{text};
  const auto damaged = [&](const char* problem) { return std::runtime_error(path + ": " + problem); };

  Recording recording;
  History& history = recording.history;
  try {
    if (in.take(kMagic.size()) != kMagic) throw damaged("is not a recording");
    if (in.get<uint32_t>() != kVersion) throw damaged("was recorded by another version of the game");
    history.world = in.text();
    history.vehicle = in.text();
    history.seed = in.get<uint32_t>();
    history.fingerprint = in.get<uint64_t>();
    for (uint32_t left = in.get<uint32_t>(); left > 0; --left) {
      std::string id = in.text();
      history.tunables.emplace_back(std::move(id), in.get<float>());
    }
  } catch (const CutOff&) {
    throw damaged("the recording is damaged at its beginning");
  }

  bool ended = false;
  uint64_t last = 0;
  try {
    while (!in.left.empty() && !ended) {
      const Tag tag = in.get<Tag>();
      const uint64_t tick = in.get<uint64_t>();
      if (tag == kStart) {
        if (tick > kLatestStart) throw damaged("the recording is damaged");
        recording.start = recording.end = tick;
        continue;
      }
      if (tick < last) throw damaged("the recording is damaged");
      if (tag == kProgress || tag == kEnd) {
        recording.end = std::max(recording.end, tick);
        ended = tag == kEnd;
      } else if (tag == kInput || tag == kTunable) {
        History::Event event{};
        event.tick = tick;
        event.is_input = tag == kInput;
        if (event.is_input) {
          for (const auto axis : kAxes) event.input.*axis = in.get<float>();
          for (const auto button : kButtons) event.input.*button = in.get<uint8_t>();
        } else {
          event.tunable = in.get<uint16_t>();
          event.value = in.get<float>();
          if (event.tunable >= history.tunables.size()) throw damaged("the recording is damaged");
        }
        history.events.push_back(event);
        recording.end = std::max(recording.end, tick);
      } else {
        throw damaged("the recording is damaged");
      }
      last = tick;
    }
  } catch (const CutOff&) {
  }
  while (!history.events.empty() && history.events.back().tick >= recording.end) history.events.pop_back();
  return recording;
}

}  // namespace dt
