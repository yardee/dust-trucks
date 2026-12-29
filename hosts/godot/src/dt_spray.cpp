#include "dt_spray.h"

#include <algorithm>
#include <cmath>

#include <godot_cpp/core/class_db.hpp>

#include "convert.h"

using namespace godot;

namespace {

constexpr int kMostSpray = 64;
constexpr float kGravity = 9.81f;
constexpr int kFloats = 16;
constexpr float kLongestGap = 0.05f;  // s of a frame that are filled with spray

// In the order of the materials. Mud in the air is lighter than the same mud on the ground, because light passes the drops.
const Color kWetColor[DT_MATERIAL_COUNT] = {{0.17f, 0.125f, 0.08f}, {0.080f, 0.058f, 0.041f}, {0.103f, 0.074f, 0.050f}, {0.09f, 0.075f, 0.06f}};
const Color kDustColor[DT_MATERIAL_COUNT] = {{0.60f, 0.47f, 0.31f}, {0.30f, 0.22f, 0.15f}, {0.38f, 0.28f, 0.19f}, {0.47f, 0.42f, 0.35f}};
// It has rained, only the sand has dried.
constexpr float kDustiness[DT_MATERIAL_COUNT] = {1.0f, 0.0f, 0.0f, 0.0f};
// PUDDLES in soil.gdshaderinc, and how clearly they show.
constexpr float kPuddles[DT_MATERIAL_COUNT] = {0.0f, 0.42f, 0.34f, 0.33f};
constexpr float kFilled[DT_MATERIAL_COUNT] = {0.0f, 1.0f, 0.4f, 1.0f};
const Color kWater(0.27f, 0.245f, 0.21f);

float saturate(float v) { return std::clamp(v, 0.0f, 1.0f); }

float smooth(float from, float to, float v) {
  const float t = saturate((v - from) / (to - from));
  return t * t * (3 - 2 * t);
}

// As the filter of a repeating texture.
Color sample(const Image &image, float u, float v) {
  const int width = image.get_width(), height = image.get_height();
  const float x = (u - std::floor(u)) * static_cast<float>(width) - 0.5f, y = (v - std::floor(v)) * static_cast<float>(height) - 0.5f;
  const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
  const auto at = [&](int i, int k) { return image.get_pixel((i + width) % width, (k + height) % height); };
  const float fx = x - static_cast<float>(x0), fy = y - static_cast<float>(y0);
  return at(x0, y0).lerp(at(x0 + 1, y0), fx).lerp(at(x0, y0 + 1).lerp(at(x0 + 1, y0 + 1), fx), fy);
}

// 1/m, the air resistance of a drop of mud: a share of its speed lost per metre. A drop of 5 mm falls at up to 14 m/s.
float drag_of(float radius) { return 2.4e-4f / radius; }

// Time until a piece has fallen by `drop` below its start.
float flight(const Vector3 &velocity, float drag, float drop, float longest) {
  for (float t = 0.08f; t < longest; t += 0.06f) {
    if (DtSpray::fall(velocity, drag, t).x < -drop) return t;
  }
  return longest;
}

}  // namespace

Vector2 DtSpray::fall(const Vector3 &velocity, float drag, float age) {
  const float speed = std::max(static_cast<float>(velocity.length()), 0.01f), slowed = 1 + drag * speed * age;
  const float terminal = std::sqrt(kGravity / drag), late = kGravity * age / terminal;
  return Vector2(velocity.y * std::log(slowed) / (drag * speed) - std::log(std::cosh(late)) / drag,
                 velocity.y / slowed - terminal * std::tanh(late));
}

int DtSpray::get_count_of(int kind) const {
  const auto same = [&](const Piece &p) { return p.kind == static_cast<float>(kind); };
  return static_cast<int>(std::count_if(mud_.live.begin(), mud_.live.end(), same) +
                          std::count_if(dust_.live.begin(), dust_.live.end(), same));
}

struct DtSpray::Step {
  const dt_frame &frame;
  DtDirt *dirt;
  Transform3D body, to_body;
  Vector3 velocity;
  float dt, speed;
};

float DtSpray::random() {
  state_ ^= state_ << 13;
  state_ ^= state_ >> 17;
  state_ ^= state_ << 5;
  return static_cast<float>(state_ >> 8) / 16777216.0f;
}

Vector3 DtSpray::around(float spread) {
  return Vector3(random() + random() - 1, random() + random() - 1, random() + random() - 1) * spread;
}

int DtSpray::count_of(float &owed, float rate, float dt) {
  owed += rate * dt;
  const int count = static_cast<int>(owed);
  owed -= static_cast<float>(count);
  return count;
}

void DtSpray::setup(const Ref<MultiMesh> &mud, const Ref<MultiMesh> &dust) {
  ERR_FAIL_COND(mud.is_null() || dust.is_null());
  mud_.mesh = mud;
  dust_.mesh = dust;
}

void DtSpray::set_noise(const Ref<Image> &noise) {
  noise_ = noise.is_valid() && !noise->is_empty() && !noise->is_compressed() ? noise : Ref<Image>();
}

void DtSpray::set_ground(const Ref<Image> &map, const Vector2i &origin, float cell) {
  map_ = map.is_valid() && !map->is_empty() && cell > 0 ? map : Ref<Image>();
  map_origin_ = origin;
  map_cell_ = cell;
}

float DtSpray::puddle(const Vector3 &at, int material) const {
  if (noise_.is_null()) return 0;
  const Color patches = sample(**noise_, at.x / 11, at.z / 11);
  const Color regions = sample(**noise_, (0.788f * at.x - 0.616f * at.z) / 83, (0.616f * at.x + 0.788f * at.z) / 83);
  float lane = 1;
  if (map_.is_valid()) {
    const float x = at.x + 2.6f * (patches.b - 0.5f) + 2.0f * (regions.b - 0.5f), z = at.z + 2.6f * (patches.a - 0.5f) + 2.0f * (regions.a - 0.5f);
    const Color found = map_->get_pixel(
        std::clamp(static_cast<int>(std::lround(x / map_cell_)) - map_origin_.x, 0, map_->get_width() - 1),
        std::clamp(static_cast<int>(std::lround(z / map_cell_)) - map_origin_.y, 0, map_->get_height() - 1));
    material = std::clamp(static_cast<int>(std::lround(found.r * 255)), 0, DT_MATERIAL_COUNT - 1);
    lane = smooth(0.3f, 0.6f, found.b) * (1 - smooth(0.78f, 0.95f, found.b));
  }
  // The shader adds the relief of a few centimetres, here at its mean.
  const float hollow = 0.45f * patches.b + 0.25f * regions.b + 0.15f;
  const float filling = kPuddles[material] * (material == DT_MATERIAL_GRAVEL ? lane : 1);
  return kFilled[material] * smooth(0, 0.035f, filling - hollow);
}

void DtSpray::update(DtHost *host, const Ref<DtDirt> &dirt) {
  ERR_FAIL_COND(host == nullptr || mud_.mesh.is_null());
  const dt_frame &frame = host->frame();
  const float passed = time_ < 0 ? 0 : static_cast<float>(frame.time - time_);
  if (passed < 0) {
    mud_.live.clear();
    dust_.live.clear();
  }
  time_ = frame.time;
  if (passed > 0) {
    Step step{frame, dirt.ptr(), to_godot(frame.body), {}, to_godot(frame.velocity), std::min(passed, kLongestGap), 0};
    step.to_body = step.body.affine_inverse();
    step.speed = step.velocity.length();
    dt_spray emitters[kMostSpray];
    const int count = dt_get_spray(host->sim(), emitters, kMostSpray);
    std::array<int, 4> of_wheel{};
    for (int i = 0; i < count; ++i) {
      const Vector3 at = to_godot(emitters[i].pos);
      int wheel = 0;
      for (int w = 1; w < 4; ++w) {
        if (at.distance_squared_to(to_godot(frame.wheel[w].pose.pos)) <
            at.distance_squared_to(to_godot(frame.wheel[wheel].pose.pos))) wheel = w;
      }
      const size_t source = static_cast<size_t>(3 * wheel + std::min(of_wheel[static_cast<size_t>(wheel)]++, 2));
      const bool mud = emitters[i].kind != DT_SPRAY_DUST || frame.wheel[wheel].material == DT_MATERIAL_WET_MUD;
      if (mud) throw_mud(step, emitters[i], source, wheel);
      else raise_dust(step, emitters[i], source, wheel);
    }
    splash(step);
  }
  show(mud_);
  show(dust_);
}

void DtSpray::throw_mud(Step &step, const dt_spray &emitter, size_t source, int wheel) {
  const Vector3 thrown = to_godot(emitter.vel), at = to_godot(emitter.pos);
  const Vector3 relative = thrown - step.velocity;
  const bool water = emitter.kind == DT_SPRAY_WATER;
  const Vector3 across = step.body.basis.get_column(0);
  // The core gives the tread one source that throws back and one at each side.
  const bool sideways = std::abs(relative.dot(across)) > 0.35f * relative.length();
  const Color wet = water ? kWater : kWetColor[step.frame.wheel[wheel].material];
  const float amount = emitter.amount, sunk = saturate(step.frame.wheel[wheel].sinkage / 0.35f);
  auto &owed = owed_[source];

  const auto start = [&](float spread) {
    Piece p;
    p.birth = static_cast<float>(time_) - step.dt * random();
    p.position = at - step.velocity * (static_cast<float>(time_) - p.birth) + around(emitter.size * spread);
    p.seed = random();
    const float shade = between(0.75f, 1.25f);
    p.color = Color(wet.r * shade, wet.g * shade, wet.b * shade, between(0.75f, 1.0f));
    return p;
  };
  // Lug after lug tears off another portion, which makes strands in the fan.
  const auto strand = [&](float birth) {
    const float t = birth * 23 + static_cast<float>(source) * 2.4f;
    return Vector3(std::sin(1.7f * t) + 0.6f * std::sin(4.1f * t + 1), 0.8f * std::sin(2.3f * t + 2) + 0.5f * std::sin(5.3f * t), 0) * 0.075f;
  };
  const auto direction = [&](const Piece &p, float strength, float spread) {
    // The tread lets go anywhere between the ground and the back of the wheel. What leaves a hole leaves it steeply.
    Vector3 v = relative * Math::lerp(strength, 0.25f + 0.8f * strength, sunk);
    if (!sideways) v.y *= between(0.25f, Math::lerp(1.0f, 1.25f, sunk));
    // Fine mud loses its speed at once and never gets as high as the lumps.
    v.y = std::min(v.y, 5 + 0.35f * (v.y - 5));
    return step.velocity + v + (step.body.basis.xform(strand(p.birth)) + around(spread)) * v.length();
  };

  for (int n = count_of(owed[0], std::min(12 * amount, sideways ? 420.0f : 620.0f), step.dt); n > 0; --n) {
    Piece p = start(1.0f);
    const float fine = random();
    p.size = Math::lerp(0.016f, 0.0035f, std::pow(fine, 0.35f));
    p.drag = drag_of(p.size);
    p.velocity = direction(p, between(0.3f, 0.95f), 0.13f);
    p.kind = KIND_DROP;
    add_mud(step, p, water ? 0 : 0.022f);
  }
  for (int n = count_of(owed[1], std::min(9 * amount, sideways ? 230.0f : 280.0f), step.dt); n > 0; --n) {
    Piece p = start(0.5f);
    p.size = between(0.16f, 0.34f) * (0.7f + 0.5f * saturate(amount / 40));
    p.drag = between(0.045f, 0.09f);
    // A good part hardly gets away from the wheel and makes a dense skirt behind it.
    const float far = random();
    p.velocity = direction(p, far < 0.45f ? between(0.10f, 0.35f) : Math::lerp(0.35f, 0.95f, random() * random()), 0.05f);
    p.kind = KIND_SHEET;
    // What gets far comes apart on the way and would hang in the sky as a swarm of its own.
    if (far >= 0.45f) p.death = p.birth + between(0.35f, 0.7f);
    add_mud(step, p, water ? 0 : 0.25f);
  }
  for (int n = count_of(owed[2], std::min(0.9f * amount, sideways ? 12.0f : 26.0f), step.dt); n > 0; --n) {
    Piece p = start(1.0f);
    p.size = between(0.20f, 0.40f);
    p.drag = 2.6f;
    p.velocity = direction(p, between(0.1f, 0.6f), 0.12f);
    p.death = p.birth + between(0.3f, 0.6f);
    p.kind = KIND_MIST;
    p.color = Color(wet.r * 1.2f, wet.g * 1.2f, wet.b * 1.25f, 0.42f * saturate(amount / 25));
    dust_.live.push_back(p);
  }

  // Air that whirls along the sides and behind the tail carries mud back to the body, and the truck drives into what it
  // has thrown ahead.
  if (!step.dirt) return;
  const float side = wheel % 2 ? 1.0f : -1.0f, strong = saturate(relative.length() / 18);
  const Vector3 local = step.to_body.xform(at), box = step.dirt->get_box_position(), size = step.dirt->get_box_size();
  for (int n = count_of(owed[3], std::min(16 * amount, 700.0f), step.dt); n > 0; --n) {
    DtDirt::Hit hit;
    const float way = random(), low = random() * random();
    // Many fine drops and a few big ones.
    float mud = 0.03f + 0.4f * std::pow(random(), 5.0f);
    Vector3 from, to;
    if (way > 0.65f) {
      // The turning tread flings mud into its arch.
      const float angle = between(0, 2 * static_cast<float>(M_PI));
      const Vector3 hub = step.to_body.xform(to_godot(step.frame.wheel[wheel].pose.pos));
      const Vector3 out(0, std::cos(angle), std::sin(angle));
      from = hub + out * 0.42f + Vector3(between(-0.17f, 0.17f), 0, 0);
      to = out * between(1, 5) + Vector3(-side * between(-1, 3), -out.z * 6, out.y * 6) * (0.3f + strong);
      mud *= 1.6f;
    } else if (wheel >= 2 && way < 0.2f) {
      from = Vector3(between(-1.15f, 1.15f), local.y + 0.1f + 1.7f * low * (0.4f + 0.6f * strong), box.z + size.z);
      to = Vector3(between(-1, 1), between(-1, 2), -8);
    } else if (wheel < 2 && way < 0.13f) {
      from = Vector3(side * between(0.0f, 1.2f), local.y + 0.2f + 1.7f * random() * strong, box.z);
      to = Vector3(between(-1, 1), between(-1.5f, 1.5f), 14);
      mud *= 0.5f * strong;
    } else {
      from = local + Vector3(side * between(0.15f, 0.75f), 1.6f * low * (0.35f + 0.65f * strong), between(0.1f, 0.7f));
      to = Vector3(-side * between(0.8f, 5.0f), between(-2, 4), between(3, 14));
    }
    if (step.dirt->strike(from, to, 0.6f, &hit)) step.dirt->stick(hit.cell, water ? 0 : mud, 0, water ? 0.05f : 0);
  }
}

void DtSpray::add_mud(Step &step, Piece p, float stickiness) {
  p.death = std::min(p.death, p.birth + flight(p.velocity, p.drag, 0.45f, p.kind == static_cast<float>(KIND_SHEET) || p.kind == static_cast<float>(KIND_WATER_SHEET) ? 1.5f : 4.0f));
  DtDirt::Hit hit;
  if (step.dirt && step.dirt->strike(step.to_body.xform(p.position), step.to_body.basis.xform(p.velocity - step.velocity), 0.45f, &hit)) {
    step.dirt->stick(hit.cell, stickiness, 0, 0);
    const float born = p.birth;
    p.death = std::min(p.death, born + hit.time);
    mud_.live.push_back(p);
    if (random() > 0.45f) return;
    // Part of it splashes off and falls out of the arch.
    p.position = step.body.xform(hit.position) + step.velocity * (hit.time - (static_cast<float>(time_) - born));
    p.birth = born + hit.time;
    p.velocity = step.velocity * between(0.75f, 0.95f) + Vector3(0, between(-3, -0.5f), 0) + around(2.5f);
    p.size *= 0.7f;
    p.death = p.birth + flight(p.velocity, p.drag, 1.0f, 1.0f);
  }
  mud_.live.push_back(p);
}

void DtSpray::raise_dust(Step &step, const dt_spray &emitter, size_t source, int wheel) {
  const Vector3 thrown = to_godot(emitter.vel), at = to_godot(emitter.pos);
  const int material = step.frame.wheel[wheel].material;
  const Color tint = kDustColor[material];
  auto &owed = owed_[source];
  const float strength = kDustiness[material] * std::min(emitter.amount, 24.0f);
  // By the way driven, or the plume would get thinner the faster the truck is. What a wheel on the spot digs up comes on
  // top. The front wheels hide behind the body.
  const float slip = std::abs(step.frame.wheel[wheel].slip_speed);
  const float per_meter = (wheel < 2 ? 0.8f : 5.5f) * std::sqrt(saturate(strength / 9));
  const float full = 0.35f + 0.65f * saturate(step.speed / 22);
  for (int n = count_of(owed[0], std::min(per_meter * (step.speed + 0.3f * slip), 110.0f), step.dt); n > 0; --n) {
    Piece p;
    p.birth = static_cast<float>(time_) - step.dt * random();
    p.position = at - step.velocity * (static_cast<float>(time_) - p.birth) + around(emitter.size) + Vector3(0, 0.15f, 0);
    if (wheel >= 2 && random() < 0.6f) {
      // The air closes behind the tail and pulls the dust of both sides together.
      p.position += step.body.basis.xform(Vector3((wheel % 2 ? -1.0f : 1.0f) * between(0.3f, 1.3f), between(0, 0.35f), between(0.2f, 1.1f)));
    }
    // The wake drags the dust along and lifts it.
    p.velocity = step.velocity * between(0.15f, 0.5f) + (thrown - step.velocity) * between(0.02f, 0.15f) + around(1 + 0.10f * step.speed);
    p.velocity.y = between(0.6f, 1.6f + 0.17f * step.speed);
    p.size = between(0.34f, 0.60f) * (0.6f + 0.4f * full);
    p.drag = between(1.4f, 2.6f);
    p.death = p.birth + between(1.2f, 2.8f);
    p.seed = random();
    p.kind = KIND_DUST;
    const float shade = between(0.85f, 1.15f);
    p.color = Color(tint.r * shade, tint.g * shade, tint.b * shade, between(0.45f, 0.70f) * full * (0.25f + 0.75f * saturate(strength / 8)));
    dust_.live.push_back(p);
  }
  // Grains and crumbs, too small for the clods of the core.
  const Color crumb = kWetColor[material];
  for (int n = count_of(owed[1], std::min(6 * emitter.amount, 220.0f), step.dt); n > 0; --n) {
    Piece p;
    p.birth = static_cast<float>(time_) - step.dt * random();
    p.position = at - step.velocity * (static_cast<float>(time_) - p.birth) + around(emitter.size);
    Vector3 relative = (thrown - step.velocity) * between(0.3f, 0.95f);
    relative.y *= between(0.1f, 0.8f);
    p.velocity = step.velocity + relative + around(0.1f * relative.length());
    p.size = between(0.004f, 0.012f);
    p.drag = drag_of(p.size);
    p.seed = random();
    p.kind = KIND_DROP;
    p.color = Color(crumb.r * 1.6f, crumb.g * 1.6f, crumb.b * 1.6f, 0.12f);
    add_mud(step, p, material == DT_MATERIAL_FIRM_MUD ? 0.02f : 0.0f);
  }
  if (!step.dirt) return;
  for (int n = count_of(owed[3], std::min(4 * strength, 40.0f), step.dt); n > 0; --n) {
    DtDirt::Hit hit;
    const Vector3 box = step.dirt->get_box_position(), size = step.dirt->get_box_size();
    const Vector3 from = box + Vector3(size.x * random(), size.y * between(0, 1), size.z * between(0.2f, 1));
    if (step.dirt->strike(from, Vector3(between(-1, 1), between(-1.5f, 0.3f), between(-1, 0.6f)), 1.0f, &hit)) {
      step.dirt->stick(hit.cell, 0, 0.05f, 0);
    }
  }
}

// Where a wheel or the underside is pushed into mud at speed, the mud leaves in sheets to the front and the sides.
void DtSpray::splash(Step &step) {
  const Vector3 ahead = -step.body.basis.get_column(2), across = step.body.basis.get_column(0);
  const auto burst = [&](const Vector3 &at, float width, float side, float strength, float &owed) {
    const Color wet = kWetColor[DT_MATERIAL_WET_MUD];
    for (int n = count_of(owed, strength, step.dt); n > 0; --n) {
      Piece p;
      p.birth = static_cast<float>(time_) - step.dt * random();
      p.position = at - step.velocity * (static_cast<float>(time_) - p.birth) + across * between(-width, width) +
                   Vector3(0, between(0, 0.1f), 0);
      const float v = std::min(step.speed, 24.0f);
      const float out = side != 0 ? side * between(0.15f, 0.65f) : between(-0.45f, 0.45f);
      p.velocity = ahead * v * between(0.7f, 1.15f) + across * v * out + Vector3(0, std::min(v, 16.0f) * between(0.10f, 0.42f) + 0.5f, 0) + around(0.06f * v);
      const bool sheet = random() < 0.35f;
      p.kind = sheet ? KIND_SHEET : KIND_DROP;
      p.size = sheet ? between(0.16f, 0.36f) : between(0.004f, 0.018f);
      p.drag = sheet ? between(0.045f, 0.09f) : drag_of(p.size);
      if (sheet) p.death = p.birth + between(0.35f, 0.65f);
      p.seed = random();
      const float shade = between(0.8f, 1.3f);
      p.color = Color(wet.r * shade, wet.g * shade, wet.b * shade, 1);
      add_mud(step, p, sheet ? 0.2f : 0.04f);
    }
  };
  for (size_t i = 0; i < 4; ++i) {
    const dt_wheel &w = step.frame.wheel[i];
    const bool wet = w.contact && w.material == DT_MATERIAL_WET_MUD;
    const float sunk = wet ? w.sinkage : 0;
    const float deeper = std::max(0.0f, sunk - sinkage_[i]);
    sinkage_[i] += (sunk - sinkage_[i]) * saturate(step.dt / 0.18f);
    if (sunk < 0.004f || step.speed < 3) continue;
    const Vector3 at = to_godot(w.pose.pos) + Vector3(0, -0.40f, 0) + ahead * 0.35f;
    burst(at, 0.16f, i % 2 ? 1.0f : -1.0f, std::min((1600 * deeper + (i < 2 ? 150 : 40) * sunk) * step.speed, 1800.0f), plough_[i]);
  }
  // A tyre drives the water of a puddle out to both sides, low and flat when it is slow, as a wall when it is fast.
  for (size_t i = 0; i < 4; ++i) {
    const dt_wheel &w = step.frame.wheel[i];
    const Vector3 ground = to_godot(w.pose.pos) + Vector3(0, -0.42f, 0);
    const float filled = w.contact && step.speed > 1 ? puddle(ground, w.material) : 0;
    if (filled < 0.1f) continue;
    const float v = std::min(step.speed, 20.0f), wall = saturate(step.speed / 14);
    const float per_meter = (i < 2 ? 280.0f : 140.0f) * filled * (0.35f + 0.65f * wall);
    for (int n = count_of(splashed_[i], std::min(per_meter * step.speed, 3200.0f), step.dt); n > 0; --n) {
      Piece p;
      p.birth = static_cast<float>(time_) - step.dt * random();
      const float side = random() < 0.5f ? -1.0f : 1.0f, strong = 1 - random() * random();
      p.position = ground - step.velocity * (static_cast<float>(time_) - p.birth) + across * side * between(0.10f, 0.20f) +
                   ahead * between(-0.15f, 0.25f) + Vector3(0, between(0, 0.05f), 0);
      p.velocity = ahead * v * between(0.25f, 0.7f) + across * side * v * strong * between(0.25f, 0.45f + 0.25f * wall) +
                   Vector3(0, v * strong * between(0.10f, 0.16f + 0.24f * wall) + 0.4f, 0) + around(0.05f * v);
      const bool sheet = random() < 0.22f;
      p.kind = sheet ? KIND_WATER_SHEET : KIND_WATER;
      p.size = sheet ? between(0.12f, 0.22f + 0.14f * wall) : between(0.0025f, 0.0085f);
      p.drag = sheet ? between(0.045f, 0.09f) : drag_of(p.size);
      if (sheet) p.death = p.birth + between(0.25f, 0.55f);
      p.seed = random();
      const float shade = between(0.8f, 1.3f);
      p.color = Color(kWater.r * shade, kWater.g * shade, kWater.b * shade, 1);
      add_mud(step, p, 0);
    }
  }
  if (step.frame.underbody_depth > 0.01f && step.speed > 1.5f && step.dirt) {
    const Vector3 nose(0, -0.25f, step.dirt->get_box_position().z + 0.25f);
    burst(step.body.xform(nose), 0.75f, 0, std::min(step.frame.underbody_depth * step.speed * 700, 1200.0f), nose_);
  }
}

void DtSpray::show(Cloud &cloud) {
  const float now = static_cast<float>(time_);
  std::erase_if(cloud.live, [&](const Piece &p) { return p.death <= now; });
  const int room = cloud.mesh->get_instance_count();
  if (static_cast<int>(cloud.live.size()) > room) cloud.live.erase(cloud.live.begin(), cloud.live.end() - room);
  const int count = static_cast<int>(cloud.live.size());
  cloud.mesh->set_visible_instance_count(count);
  if (count == 0) return;
  cloud.buffer.resize(room * kFloats);
  float *to = cloud.buffer.ptrw();
  for (const Piece &p : cloud.live) {
    const float rows[3][4] = {{p.velocity.x, p.birth, p.drag, p.position.x},
                              {p.velocity.y, p.death, p.seed, p.position.y},
                              {p.velocity.z, p.size, p.kind, p.position.z}};
    to = std::copy_n(&rows[0][0], 12, to);
    *to++ = p.color.r;
    *to++ = p.color.g;
    *to++ = p.color.b;
    *to++ = p.color.a;
  }
  cloud.mesh->set_buffer(cloud.buffer);
}

void DtSpray::_bind_methods() {
  ClassDB::bind_method(D_METHOD("setup", "mud", "dust"), &DtSpray::setup);
  ClassDB::bind_method(D_METHOD("set_noise", "noise"), &DtSpray::set_noise);
  ClassDB::bind_method(D_METHOD("set_ground", "map", "origin", "cell"), &DtSpray::set_ground);
  ClassDB::bind_method(D_METHOD("puddle", "at", "material"), &DtSpray::puddle);
  ClassDB::bind_method(D_METHOD("update", "host", "dirt"), &DtSpray::update);
  ClassDB::bind_method(D_METHOD("get_time"), &DtSpray::get_time);
  ClassDB::bind_static_method("DtSpray", D_METHOD("fall", "velocity", "drag", "age"), &DtSpray::fall);
  ClassDB::bind_method(D_METHOD("get_count"), &DtSpray::get_count);
  ClassDB::bind_method(D_METHOD("get_count_of", "kind"), &DtSpray::get_count_of);
}
