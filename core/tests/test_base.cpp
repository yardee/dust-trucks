#include "test.h"

#include <numbers>
#include <string>

#include "base/json.h"
#include "base/rng.h"
#include "base/tuning.h"
#include "base/vec.h"

using namespace dt;

namespace {

template <typename F>
std::string error_of(F&& f) {
  try {
    f();
  } catch (const std::exception& e) {
    return e.what();
  }
  return "";
}

bool contains(const std::string& text, const char* part) {
  const bool found = text.find(part) != std::string::npos;
  if (!found) std::printf("  \"%s\" does not contain \"%s\"\n", text.c_str(), part);
  return found;
}

}  // namespace

TEST(json_reads_values) {
  const Json j = parse_json(R"({"a": -1.5e2, "s": "x\n\u00e1\ud83d\ude00", "l": [true, null, {"b": 2}]})");
  CHECK_NEAR(j["a"].number(), -150.0, 0.0);
  CHECK(j["s"].string() == "x\n\xc3\xa1\xf0\x9f\x98\x80");
  CHECK(j["l"].size() == 3);
  CHECK(j["l"][0].boolean());
  CHECK(j["l"][1].is_null());
  CHECK_NEAR(j["l"][2]["b"].number(), 2.0, 0.0);
  CHECK(j.has("a") && !j.has("missing"));
  CHECK_NEAR(j.number_or("missing", 7.0), 7.0, 0.0);
}

TEST(json_reports_line_of_error) {
  try {
    parse_json("{\n  \"a\": 1,\n  \"b\": oops\n}", "x.json");
    CHECK(!"no error");
  } catch (const JsonError& e) {
    CHECK_NEAR(e.line(), 3, 0);
    CHECK(contains(e.what(), "x.json:3"));
  }
}

TEST(json_rejects_damaged_text) {
  for (const char* text : {"", "{", "[1,]", "{\"a\":1,}", "{\"a\" 1}", "\"abc", "01", "1.", "-", "1e999",
                           "nan", "{} {}", "{\"a\":1,\"a\":2}", "\"\\x\"", "\"\\ud800\"", "tru"}) {
    const std::string error = error_of([&] { parse_json(text); });
    if (!CHECK(!error.empty())) std::printf("  accepted: %s\n", text);
  }
  CHECK(!error_of([] { parse_json(std::string(100000, '[')); }).empty());
}

TEST(json_names_file_and_key_of_missing_or_wrong_value) {
  const Json j = parse_json("{\"wheels\": [\n{\"mass\": \"heavy\"}]}", "truck.json");
  std::string error = error_of([&] { j["wheels"][0]["radius"]; });
  CHECK(contains(error, "truck.json:2") && contains(error, "wheels[0].radius"));
  error = error_of([&] { j["wheels"][0]["mass"].number(); });
  CHECK(contains(error, "truck.json:2") && contains(error, "wheels[0].mass"));
  CHECK(contains(error_of([&] { j["wheels"][1]; }), "wheels[1]"));
}

TEST(tuning_clamps_to_range) {
  Tuning tuning;
  float* value = tuning.add("tire.lift", "Tyre", 1.0f, 0.5f, 2.0f);
  CHECK(tuning.set("tire.lift", 9.0f));
  CHECK_NEAR(*value, 2.0, 0.0);
  CHECK(tuning.set("tire.lift", -9.0f));
  CHECK_NEAR(*value, 0.5, 0.0);
  CHECK(!tuning.set("tire.lift", NAN));
  CHECK_NEAR(*value, 0.5, 0.0);
  CHECK(!tuning.set("tire.unknown", 1.0f));
}

TEST(tuning_pointers_stay_valid_and_ids_are_unique) {
  Tuning tuning;
  float* first = tuning.add("first", "g", 0.25f, 0.0f, 1.0f);
  for (int i = 0; i < 500; ++i) tuning.add("t" + std::to_string(i), "g", 0.0f, 0.0f, 1.0f);
  CHECK(tuning.set("first", 0.75f));
  CHECK_NEAR(*first, 0.75, 0.0);
  CHECK(tuning.count() == 501);
  CHECK(tuning.at(0).id == "first");
  CHECK(contains(error_of([&] { tuning.add("first", "g", 0.0f, 0.0f, 1.0f); }), "first"));
  CHECK(contains(error_of([&] { tuning.add("wide", "g", 5.0f, 0.0f, 1.0f); }), "wide"));
}

TEST(rng_same_seed_same_sequence) {
  Rng a(42), b(42), c(43);
  int different = 0;
  double sum = 0;
  for (int i = 0; i < 10000; ++i) {
    const float value = a.unit();
    if (!CHECK_IN_RANGE(value, 0.0, std::nextafter(1.0f, 0.0f))) return;
    if (!CHECK(value == b.unit())) return;
    different += value != c.unit();
    sum += value;
  }
  CHECK(different > 9900);
  CHECK_NEAR(sum / 10000, 0.5, 0.02);
}

TEST(quaternion_turns_vectors_right_handed) {
  const double quarter = std::numbers::pi / 2;
  const Quat yaw = Quat::from_axis_angle({0, 1, 0}, quarter);
  const Vec3 turned = yaw * Vec3{0, 0, -1};
  CHECK_NEAR(length(turned - Vec3{-1, 0, 0}), 0.0, 1e-12);
  CHECK_NEAR(length(conjugate(yaw) * turned - Vec3{0, 0, -1}), 0.0, 1e-12);

  const Quat pitch = Quat::from_axis_angle({1, 0, 0}, 0.3);
  const Vec3 v{1, 2, 3};
  CHECK_NEAR(length((yaw * pitch) * v - yaw * (pitch * v)), 0.0, 1e-12);

  Quat spun;
  for (int i = 0; i < 960; ++i) spun = integrate(spun, {0, quarter, 0}, 1.0 / 960);
  CHECK_NEAR(length(spun * Vec3{0, 0, -1} - turned), 0.0, 1e-9);
  CHECK_NEAR(length(slerp(Quat{}, yaw, 0.5) * Vec3{0, 0, -1} - Vec3{-std::sqrt(0.5), 0, -std::sqrt(0.5)}), 0.0,
             1e-12);
}
