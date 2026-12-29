#include "test.h"

#include <filesystem>
#include <fstream>
#include <string>

#include "dt/dt_api.h"

namespace fs = std::filesystem;

namespace {

struct TempData {
  fs::path dir = fs::temp_directory_path() / ("dt_api_" + std::to_string(getpid()));
  TempData() {
    fs::remove_all(dir);
    fs::copy(DT_DATA_DIR, dir, fs::copy_options::recursive);
  }
  ~TempData() { fs::remove_all(dir); }
  void write(const char* file, const char* text) const { std::ofstream(dir / file) << text; }
};

std::string create_error(const std::string& data_dir, const char* world, const char* vehicle) {
  const dt_config config{data_dir.c_str(), world, vehicle, 1};
  dt_sim* sim = dt_create(&config);
  CHECK(sim == nullptr);
  dt_destroy(sim);
  return dt_last_error();
}

bool contains(const std::string& text, const char* part) {
  const bool found = text.find(part) != std::string::npos;
  if (!found) std::printf("  \"%s\" does not contain \"%s\"\n", text.c_str(), part);
  return found;
}

}  // namespace

TEST(create_with_missing_vehicle_returns_null_and_names_file) {
  CHECK(contains(create_error(DT_DATA_DIR, "test_area", "no_such_truck"), "vehicles/no_such_truck.json"));
  CHECK(contains(create_error(DT_DATA_DIR, "no_such_world", "race_truck"), "worlds/no_such_world.json"));
  CHECK(contains(create_error("/no/such/dir", "test_area", "race_truck"), "/no/such/dir"));
}

TEST(create_with_damaged_file_names_file_and_key) {
  const TempData data;
  data.write("vehicles/broken.json", "{\n\"mass_kg\": 20,,\n}");
  CHECK(contains(create_error(data.dir, "test_area", "broken"), "vehicles/broken.json:2"));
  data.write("vehicles/no_mass.json", "{\"name\": \"x\"}");
  const std::string error = create_error(data.dir, "test_area", "no_mass");
  CHECK(contains(error, "vehicles/no_mass.json") && contains(error, "mass_kg"));
}

TEST(create_without_config_fails_cleanly) {
  CHECK(dt_create(nullptr) == nullptr);
  CHECK(*dt_last_error() != '\0');
  const dt_config empty{};
  CHECK(dt_create(&empty) == nullptr);
  CHECK(*dt_last_error() != '\0');
}

TEST(create_with_shipped_data_succeeds) {
  const dt_config config{DT_DATA_DIR, "test_area", "race_truck", 1};
  dt_sim* sim = dt_create(&config);
  if (!CHECK(sim != nullptr)) {
    std::printf("  %s\n", dt_last_error());
    return;
  }
  dt_step(sim, 24);
  dt_frame frame;
  CHECK(dt_get_frame(sim, &frame) == 1);
  CHECK(frame.tick == 24);
  CHECK_NEAR(frame.time, 0.1, 1e-9);
  dt_destroy(sim);
}
