// Include from exactly one source file per test binary; it defines main.
#pragma once

#include <unistd.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string_view>
#include <vector>

namespace test {

struct Case {
  const char* name;
  void (*run)();
};

inline std::vector<Case>& cases() {
  static std::vector<Case> list;
  return list;
}

inline int failed_checks = 0;

struct Registration {
  Registration(const char* name, void (*run)()) { cases().push_back({name, run}); }
};

inline bool check(bool ok, const char* text, const char* file, int line) {
  if (!ok) {
    ++failed_checks;
    std::printf("  %s:%d: failed: %s\n", file, line, text);
  }
  return ok;
}

inline bool check_near(double value, double expected, double tolerance, const char* text,
                       const char* file, int line) {
  const bool ok = std::abs(value - expected) <= tolerance;
  if (!ok) {
    ++failed_checks;
    std::printf("  %s:%d: failed: %s = %.9g, expected %.9g +- %.9g\n", file, line, text, value,
                expected, tolerance);
  }
  return ok;
}

inline bool check_in_range(double value, double low, double high, const char* text,
                           const char* file, int line) {
  const bool ok = value >= low && value <= high;
  if (!ok) {
    ++failed_checks;
    std::printf("  %s:%d: failed: %s = %.9g, expected %.9g to %.9g\n", file, line, text, value, low,
                high);
  }
  return ok;
}

}  // namespace test

#define TEST(name)                                                \
  static void test_##name();                                      \
  static const test::Registration register_##name(#name, test_##name); \
  static void test_##name()

// Checks do not stop the test; they return the result: if (!CHECK(p != nullptr)) return;
#define CHECK(...) test::check(static_cast<bool>(__VA_ARGS__), #__VA_ARGS__, __FILE__, __LINE__)
#define CHECK_NEAR(value, expected, tolerance) \
  test::check_near((value), (expected), (tolerance), #value, __FILE__, __LINE__)
#define CHECK_IN_RANGE(value, low, high) \
  test::check_in_range((value), (low), (high), #value, __FILE__, __LINE__)

int main(int argc, char** argv) {
  // A deadlocked test must fail instead of blocking the whole run.
  alarm(300);
  std::setvbuf(stdout, nullptr, _IOLBF, 0);
  const std::string_view filter = argc > 1 ? argv[1] : "";
  const auto start = std::chrono::steady_clock::now();
  int passed = 0, failed = 0;
  for (const test::Case& c : test::cases()) {
    if (std::string_view(c.name).find(filter) == std::string_view::npos) continue;
    test::failed_checks = 0;
    // Left as the last line of the log when the test crashes.
    std::printf("run  %s\n", c.name);
    try {
      c.run();
    } catch (const std::exception& e) {
      ++test::failed_checks;
      std::printf("  unexpected exception: %s\n", e.what());
    } catch (...) {
      ++test::failed_checks;
      std::printf("  unexpected exception\n");
    }
    const bool ok = test::failed_checks == 0;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", c.name);
    ++(ok ? passed : failed);
  }
  const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
  std::printf("%d passed, %d failed (%.2f s)\n", passed, failed, elapsed.count());
  return failed == 0 && passed > 0 ? 0 : 1;
}
