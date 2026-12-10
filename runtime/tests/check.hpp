#pragma once

// Plain checks for the runtime tests: no framework. Each failed check prints its
// location and counts; main() returns the count.

#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

namespace vecto_runtime::test {

inline int failures = 0;

inline void report_failure(const char* file, int line, const std::string& message) {
  std::fprintf(stderr, "%s:%d: check failed: %s\n", file, line, message.c_str());
  ++failures;
}

inline std::string read_text(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

inline int finish(const char* suite) {
  if (failures == 0) {
    std::printf("%s: all checks passed\n", suite);
    return 0;
  }
  std::fprintf(stderr, "%s: %d checks failed\n", suite, failures);
  return 1;
}

}  // namespace vecto_runtime::test

#define VR_CHECK(condition)                                                     \
  do {                                                                          \
    if (!(condition)) {                                                         \
      ::vecto_runtime::test::report_failure(__FILE__, __LINE__, #condition);    \
    }                                                                           \
  } while (false)

#define VR_CHECK_NEAR(actual, expected, tolerance)                                                   \
  do {                                                                                               \
    const double vr_actual = static_cast<double>(actual);                                            \
    const double vr_expected = static_cast<double>(expected);                                        \
    if (!(std::fabs(vr_actual - vr_expected) <= (tolerance))) {                                      \
      ::vecto_runtime::test::report_failure(                                                         \
          __FILE__, __LINE__,                                                                        \
          std::string(#actual) + " = " + std::to_string(vr_actual) + ", expected " +                 \
              std::to_string(vr_expected));                                                          \
    }                                                                                                \
  } while (false)
