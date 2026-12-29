// Drives the truck by a script without a window and reports what happened, the cost of a tick and the state hash.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "dt/dt_api.h"

namespace {

constexpr const char* kUsage = R"(dt_run <script> [options]

<script> is a file, the name of a built-in drive, or - for the standard input.
  --csv <file>       one row per tick
  --every <n>        only every n-th tick in the file
  --record <file>    also write a recording that any host can replay
  --set <id>=<value> change a tunable before the start, may be repeated
  --seed <n>         seed of the world, 1 by default
  --data <folder>    data folder, "data" by default
  --list             print the built-in drives

A script has one command per line; # starts a comment.
  for <seconds> [controls]
  until <name><op><value> within <seconds> [controls]     op is < or >
  set <id> <value>
Names: x z speed (km/h) time (s, of this command) sinkage (m, deepest wheel) slip (m/s, rear axle).
Controls stay until the end of their command:
  throttle= brake= steer= handbrake= reverse=1 low=1 lock=1 digital=1
  speed=<km/h>       the throttle holds this speed, also by spinning the wheels
  slip=<m/s>         the throttle holds this slip of the rear wheels
  rock=1             changes direction whenever the truck loses its swing
  lane=<x>           steers along this line towards -z
)";

struct Drive {
  const char* name;
  const char* script;
};
constexpr Drive kDrives[] = {
    {"conformance", "for 1 throttle=0.5 steer=0.1\n"},
    {"mud_fast", "until z<100 within 30 speed=90 lane=0\nuntil z<38 within 20 throttle=1 lane=0\nfor 1 throttle=1 lane=0\n"},
    {"mud_slow", "until z<100 within 90 speed=10 lane=0\nuntil z<38 within 40 speed=10 lane=0\n"},
    {"bogged",
     "until z<75 within 30 speed=50 lane=0\nuntil speed<1 within 5 brake=1\nfor 1\n"
     "for 20 throttle=1\nfor 10 throttle=1 steer=1\n"},
    {"escape",
     "until z<100 within 90 speed=10 lane=0\nuntil speed<2 within 40 speed=10 lane=0\nfor 1\n"
     "until z>102 within 20 slip=0.8 reverse=1\n"},
    {"rocking",
     "until z<100 within 90 speed=10 lane=0\nuntil speed<2 within 40 speed=10 lane=0\nfor 1\n"
     "for 2 throttle=1\nfor 1\nuntil z>102 within 30 rock=1\n"},
    {"sand", "until z<-3 within 60 speed=60 lane=0\nuntil z<-52 within 20 speed=60 lane=0\n"},
    {"crests", "until z<180 within 40 speed=40 lane=-60\nuntil z<-260 within 40 speed=120 lane=-60\n"},
};

double number(const std::string& text) {
  char* end = nullptr;
  const double value = std::strtod(text.c_str(), &end);
  if (text.empty() || *end || !std::isfinite(value)) throw std::runtime_error("'" + text + "' is not a number");
  return value;
}

struct Controls {
  double throttle = 0, brake = 0, steer = 0, handbrake = 0, speed = 0, slip = 0, lane = 0;
  bool reverse = false, low = false, lock = false, digital = false, rock = false;
  bool hold_speed = false, hold_slip = false, hold_lane = false;

  void set(const std::string& word) {
    const size_t equals = word.find('=');
    if (equals == std::string::npos) throw std::runtime_error("'" + word + "' is not a control");
    const std::string name = word.substr(0, equals);
    const double value = number(word.substr(equals + 1));
    if (name == "throttle") throttle = value;
    else if (name == "brake") brake = value;
    else if (name == "steer") steer = value;
    else if (name == "handbrake") handbrake = value;
    else if (name == "reverse") reverse = value != 0;
    else if (name == "low") low = value != 0;
    else if (name == "lock") lock = value != 0;
    else if (name == "digital") digital = value != 0;
    else if (name == "rock") rock = value != 0;
    else if (name == "speed") speed = value, hold_speed = true;
    else if (name == "slip") slip = value, hold_slip = true;
    else if (name == "lane") lane = value, hold_lane = true;
    else throw std::runtime_error("unknown control '" + name + "'");
  }
};

struct Command {
  std::string text;
  double seconds = 0;
  std::string quantity, tunable;
  bool below = false;
  double limit = 0;
  Controls controls;
};

std::vector<Command> parse(std::istream& in) {
  std::vector<Command> commands;
  std::string line;
  for (int number_of_line = 1; std::getline(in, line); ++number_of_line) {
    line.resize(std::min(line.size(), line.find('#')));
    std::istringstream words(line);
    std::string verb, word;
    if (!(words >> verb)) continue;
    Command c{.text = line, .quantity = {}, .tunable = {}, .controls = {}};
    try {
      const auto next = [&] {
        if (!(words >> word)) throw std::runtime_error("the line ends too early");
        return word;
      };
      if (verb == "set") {
        c.tunable = next();
        c.limit = number(next());
      } else if (verb == "for") {
        c.seconds = number(next());
      } else if (verb == "until") {
        const std::string condition = next();
        const size_t op = condition.find_first_of("<>");
        if (op == std::string::npos) throw std::runtime_error("'" + condition + "' has no < or >");
        c.quantity = condition.substr(0, op);
        c.below = condition[op] == '<';
        c.limit = number(condition.substr(op + 1));
        const std::string known[] = {"x", "z", "speed", "time", "sinkage", "slip"};
        if (std::find(std::begin(known), std::end(known), c.quantity) == std::end(known)) {
          throw std::runtime_error("unknown name '" + c.quantity + "'");
        }
        if (next() != "within") throw std::runtime_error("'within <seconds>' is missing");
        c.seconds = number(next());
      } else {
        throw std::runtime_error("unknown command '" + verb + "'");
      }
      while (words >> word) {
        if (verb == "set") throw std::runtime_error("'" + word + "' is one word too many");
        c.controls.set(word);
      }
    } catch (const std::runtime_error& e) {
      throw std::runtime_error("line " + std::to_string(number_of_line) + ": " + e.what());
    }
    commands.push_back(std::move(c));
  }
  if (commands.empty()) throw std::runtime_error("the script has no commands");
  return commands;
}

struct Pose {
  double yaw, pitch, roll;  // rad; yaw grows to the left, pitch with the nose up, roll to the right
};
Pose pose_of(const dt_quat& q) {
  const double x = q.x, y = q.y, z = q.z, w = q.w;
  const double fx = -2 * (x * z + w * y), fy = -2 * (y * z - w * x), fz = -(1 - 2 * (x * x + y * y));
  const double ry = 2 * (x * y + w * z);
  return {std::atan2(-fx, -fz), std::asin(std::clamp(fy, -1.0, 1.0)), std::asin(std::clamp(-ry, -1.0, 1.0))};
}

// A driver who sees the speed and hears the wheels, but knows nothing about the soil.
class Driver {
 public:
  dt_input step(const Controls& c, const dt_frame& f) {
    constexpr double kDt = 1.0 / 240;
    const Pose pose = pose_of(f.body.rot);
    const double forward = -(f.velocity.x * std::sin(pose.yaw) + f.velocity.z * std::cos(pose.yaw));
    dt_input in{};
    in.brake = static_cast<float>(c.brake);
    in.handbrake = static_cast<float>(c.handbrake);
    in.digital = c.digital;
    bool reverse = c.reverse;
    if (c.rock) {
      const double swing = backwards_ ? -forward : forward;
      since_ += kDt;
      fastest_ = std::max(fastest_, swing);
      if (since_ > 0.4 && swing < 0.2 * std::max(fastest_, 0.1)) {
        backwards_ = !backwards_;
        since_ = fastest_ = 0;
      }
      reverse = backwards_;
    }
    double throttle = c.throttle;
    const double slip = std::max(f.wheel[2].slip_speed, f.wheel[3].slip_speed);
    if (c.rock || c.hold_slip) {
      throttle = 0.06 + 0.4 * ((c.hold_slip ? c.slip : 0.8) - slip);
    } else if (c.hold_speed) {
      const double missing = c.speed / 3.6 - (reverse ? -forward : forward);
      if (std::abs(missing) < 3) held_ = std::clamp(held_ + 0.15 * missing * kDt, 0.0, 1.0);
      throttle = held_ + 0.35 * missing;
      if (missing < -1 && !reverse) in.brake = static_cast<float>(std::clamp(-0.1 * missing, 0.0, 0.5));
    }
    in.throttle = static_cast<float>(std::clamp(throttle, 0.0, 1.0));
    in.steer = static_cast<float>(c.steer);
    if (c.hold_lane) {
      const double ahead = 6 + 0.5 * std::abs(forward);
      in.steer = static_cast<float>(std::clamp(2.0 * (std::atan2(c.lane - f.body.pos.x, ahead) + pose.yaw), -1.0, 1.0));
    }
    in.reverse = reverse;
    // Both are switches: each press changes them.
    in.low_range = c.low != low_ && !pressed_low_;
    pressed_low_ = in.low_range;
    if (in.low_range) low_ = c.low;
    in.diff_lock = c.lock != lock_ && !pressed_lock_;
    pressed_lock_ = in.diff_lock;
    if (in.diff_lock) lock_ = c.lock;
    return in;
  }

 private:
  double held_ = 0, since_ = 0, fastest_ = 0;
  bool backwards_ = false, low_ = false, lock_ = false, pressed_low_ = false, pressed_lock_ = false;
};

double value_of(const std::string& name, const dt_frame& f, double time) {
  if (name == "x") return f.body.pos.x;
  if (name == "z") return f.body.pos.z;
  if (name == "speed") return f.speed_kmh;
  if (name == "time") return time;
  if (name == "sinkage") {
    return std::max({f.wheel[0].sinkage, f.wheel[1].sinkage, f.wheel[2].sinkage, f.wheel[3].sinkage});
  }
  return std::max(f.wheel[2].slip_speed, f.wheel[3].slip_speed);
}

void write_header(std::ostream& csv) {
  csv << "time,command,x,y,z,speed_kmh,yaw_deg,pitch_deg,roll_deg,throttle,brake,steer,reverse,gear,rpm,engine_load,"
         "underbody_depth,suction,tick_ms";
  for (const char* wheel : {"fl", "fr", "rl", "rr"}) {
    for (const char* part : {"slip", "sinkage", "load", "tread_fill", "compression", "material", "contact"}) {
      csv << ',' << part << '_' << wheel;
    }
  }
  csv << '\n';
}

void write_row(std::ostream& csv, const dt_frame& f, const dt_input& in, size_t command, double ms) {
  constexpr double kDegrees = 180 / M_PI;
  const Pose p = pose_of(f.body.rot);
  csv << f.time << ',' << command << ',' << f.body.pos.x << ',' << f.body.pos.y << ',' << f.body.pos.z << ',' << f.speed_kmh
      << ',' << p.yaw * kDegrees << ',' << p.pitch * kDegrees << ',' << p.roll * kDegrees << ',' << in.throttle << ','
      << in.brake << ',' << in.steer << ',' << int{in.reverse} << ',' << f.gear << ',' << f.rpm << ',' << f.engine_load << ','
      << f.underbody_depth << ',' << f.suction << ',' << ms;
  for (const dt_wheel& w : f.wheel) {
    csv << ',' << w.slip_speed << ',' << w.sinkage << ',' << w.load << ',' << w.tread_fill << ',' << w.compression << ','
        << int{w.material} << ',' << int{w.contact};
  }
  csv << '\n';
}

struct Options {
  std::string script, csv, record, data = "data";
  std::vector<std::string> set;
  int every = 1;
  uint32_t seed = 1;
};

struct Destroy {
  void operator()(dt_sim* sim) const { dt_destroy(sim); }
};

int run(const Options& options) {
  std::vector<Command> commands;
  const auto built_in = std::find_if(std::begin(kDrives), std::end(kDrives),
                                     [&](const Drive& d) { return options.script == d.name; });
  if (built_in != std::end(kDrives)) {
    std::istringstream in(built_in->script);
    commands = parse(in);
  } else if (options.script == "-") {
    commands = parse(std::cin);
  } else {
    std::ifstream in(options.script);
    if (!in) throw std::runtime_error(options.script + ": cannot read the script, and no built-in drive has this name");
    commands = parse(in);
  }

  const auto require = [](int ok) {
    if (!ok) throw std::runtime_error(dt_last_error());
  };
  const dt_config config{options.data.c_str(), "test_area", "race_truck", options.seed};
  const std::unique_ptr<dt_sim, Destroy> owner(dt_create(&config));
  dt_sim* sim = owner.get();
  require(sim != nullptr);
  for (const std::string& change : options.set) {
    const size_t equals = change.find('=');
    if (equals == std::string::npos) throw std::runtime_error("--set needs <id>=<value>");
    require(dt_set_tunable(sim, change.substr(0, equals).c_str(), static_cast<float>(number(change.substr(equals + 1)))));
  }
  if (!options.record.empty()) require(dt_record(sim, options.record.c_str()));
  std::ofstream csv;
  if (!options.csv.empty()) {
    csv.open(options.csv);
    if (!csv) throw std::runtime_error(options.csv + ": cannot write the file");
    write_header(csv);
  }

  Driver driver;
  dt_frame frame;
  require(dt_get_frame(sim, &frame));
  std::vector<double> cost;
  std::printf("%8s %8s %8s %8s %8s %8s  %s\n", "time s", "took s", "z m", "km/h", "slowest", "sunk cm", "command");
  for (size_t i = 0; i < commands.size(); ++i) {
    const Command& c = commands[i];
    if (!c.tunable.empty()) {
      require(dt_set_tunable(sim, c.tunable.c_str(), static_cast<float>(c.limit)));
      continue;
    }
    double slowest = frame.speed_kmh, sunk = 0;
    int ticks = 0;
    const int most = static_cast<int>(std::lround(c.seconds * 240));
    bool reached = c.quantity.empty();
    for (; ticks < most; ++ticks) {
      if (!c.quantity.empty()) {
        const double value = value_of(c.quantity, frame, ticks / 240.0);
        reached = c.below ? value < c.limit : value > c.limit;
        if (reached) break;
      }
      const dt_input input = driver.step(c.controls, frame);
      dt_set_input(sim, &input);
      const auto begin = std::chrono::steady_clock::now();
      dt_step(sim, 1);
      cost.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
      require(dt_get_frame(sim, &frame));
      slowest = std::min<double>(slowest, frame.speed_kmh);
      sunk = std::max(sunk, value_of("sinkage", frame, 0));
      if (csv.is_open() && frame.tick % static_cast<uint64_t>(options.every) == 0) write_row(csv, frame, input, i, cost.back());
    }
    std::printf("%8.2f %8.2f %8.2f %8.1f %8.1f %8.1f  %s%s\n", frame.time, ticks / 240.0, frame.body.pos.z, frame.speed_kmh,
                slowest, 100 * sunk, c.text.c_str(), reached ? "" : "   (not reached)");
  }
  if (!options.record.empty()) require(dt_record(sim, nullptr));
  if (csv.is_open() && !csv.flush()) throw std::runtime_error(options.csv + ": cannot write the file");

  double sum = 0;
  for (const double ms : cost) sum += ms;
  std::sort(cost.begin(), cost.end());
  if (!cost.empty()) {
    const size_t late = std::min(cost.size() - 1, cost.size() * 99 / 100);
    std::printf("tick cost: average %.3f ms, 99 %% %.3f ms, longest %.2f ms\n", sum / static_cast<double>(cost.size()),
                cost[late], cost.back());
  }
  std::printf("state hash %016llx\n", static_cast<unsigned long long>(dt_state_hash(sim)));
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  try {
    Options options;
    for (int i = 1; i < argc; ++i) {
      const std::string word = argv[i];
      const auto next = [&]() -> std::string {
        if (++i >= argc) throw std::runtime_error(word + " needs a value");
        return argv[i];
      };
      if (word == "--list") {
        for (const Drive& d : kDrives) std::printf("%s\n%s\n", d.name, d.script);
        return 0;
      }
      if (word == "--csv") options.csv = next();
      else if (word == "--every") options.every = std::max(1, static_cast<int>(number(next())));
      else if (word == "--record") options.record = next();
      else if (word == "--set") options.set.push_back(next());
      else if (word == "--seed") options.seed = static_cast<uint32_t>(number(next()));
      else if (word == "--data") options.data = next();
      else if (options.script.empty() && (word == "-" || word[0] != '-')) options.script = word;
      else throw std::runtime_error("unknown option " + word + "\n\n" + kUsage);
    }
    if (options.script.empty()) {
      std::printf("%s", kUsage);
      return 2;
    }
    return run(options);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "dt_run: %s\n", e.what());
    return 1;
  }
}
