// Checks of the portable sin, cos, atan2 and length (vecto/core/portable_math.hpp).
//
// 1. Exact results at special arguments: zeros and their signs, multiples of pi / 2 as
//    far as a double can hold them, the axis, diagonal and infinite cases of atan2, NaN.
// 2. A dense sweep against the C library, which must agree within 2 units in the last
//    place (ulp) for sin and cos and 3 for atan2. Measured against exact values, the
//    portable functions are within 1 ulp (sin, cos) and 2 ulp (atan2), and the C
//    libraries within about 1 ulp. The limits leave room for another platform's C
//    library without hiding a broken kernel, which is off by far more.
//
//   vecto-runtime-solver-portable-math-tests

#include "vecto/core/portable_math.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <limits>

namespace {
namespace pm = vecto::core::portable;

constexpr double kPi = 0x1.921fb54442d18p+1;
constexpr double kPio2 = 0x1.921fb54442d18p+0;
constexpr double kPio4 = 0x1.921fb54442d18p-1;
constexpr double k3Pio4 = 0x1.2d97c7f3321d2p+1;
constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

int g_failures = 0;

// Same bits, so +0 and -0 differ and NaN equals NaN.
bool same(double a, double b) {
  if (std::isnan(a) && std::isnan(b)) return true;
  return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b);
}

void expect(const char* what, double got, double want) {
  if (same(got, want)) return;
  ++g_failures;
  std::printf("FAIL %s: got %a, want %a\n", what, got, want);
}

// Distance in representable doubles between a and b (0 when equal, also across zero).
std::uint64_t ulps(double a, double b) {
  const auto ordered = [](double v) {
    const auto bits = std::bit_cast<std::int64_t>(v);
    return bits < 0 ? std::numeric_limits<std::int64_t>::min() - bits : bits;
  };
  const std::int64_t x = ordered(a), y = ordered(b);
  return x > y ? std::uint64_t(x) - std::uint64_t(y) : std::uint64_t(y) - std::uint64_t(x);
}

struct Sweep {
  const char* name;
  std::uint64_t limit;
  std::uint64_t worst = 0;
  double worst_x = 0, worst_y = 0;
  long long count = 0;

  void add(double got, double want, double x, double y = 0) {
    ++count;
    const auto d = ulps(got, want);
    if (d > worst) {
      worst = d;
      worst_x = x;
      worst_y = y;
    }
  }
  void report() {
    const bool ok = worst <= limit;
    if (!ok) ++g_failures;
    std::printf("%s %s: %lld values, largest difference from the C library %llu ulp (limit %llu) at (%a, %a)\n",
                ok ? "ok" : "FAIL", name, count, static_cast<unsigned long long>(worst),
                static_cast<unsigned long long>(limit), worst_x, worst_y);
  }
};

void check_special_values() {
  expect("sin(+0)", pm::sin(0.0), 0.0);
  expect("sin(-0)", pm::sin(-0.0), -0.0);
  expect("cos(+0)", pm::cos(0.0), 1.0);
  expect("cos(-0)", pm::cos(-0.0), 1.0);
  expect("sin(tiny)", pm::sin(0x1p-40), 0x1p-40);
  expect("sin(-tiny)", pm::sin(-0x1p-40), -0x1p-40);
  expect("sin(denormal)", pm::sin(0x1p-1070), 0x1p-1070);
  expect("cos(tiny)", pm::cos(0x1p-40), 1.0);
  // Multiples of pi / 2 held in a double; sin(pi) and cos(pi / 2) are the correctly
  // rounded values of the double's distance from the true multiple.
  expect("sin(pi/2)", pm::sin(kPio2), 1.0);
  expect("sin(-pi/2)", pm::sin(-kPio2), -1.0);
  expect("cos(pi)", pm::cos(kPi), -1.0);
  expect("cos(-pi)", pm::cos(-kPi), -1.0);
  expect("cos(2pi)", pm::cos(2 * kPi), 1.0);
  expect("sin(3pi/2)", pm::sin(3 * kPio2), -1.0);
  expect("sin(pi)", pm::sin(kPi), 0x1.1a62633145c07p-53);
  expect("sin(-pi)", pm::sin(-kPi), -0x1.1a62633145c07p-53);
  expect("cos(pi/2)", pm::cos(kPio2), 0x1.1a62633145c07p-54);
  expect("cos(-pi/2)", pm::cos(-kPio2), 0x1.1a62633145c07p-54);
  expect("sin(+inf)", pm::sin(kInf), kNaN);
  expect("cos(-inf)", pm::cos(-kInf), kNaN);
  expect("sin(nan)", pm::sin(kNaN), kNaN);
  expect("cos(nan)", pm::cos(kNaN), kNaN);

  expect("atan2(+0, +1)", pm::atan2(0.0, 1.0), 0.0);
  expect("atan2(-0, +1)", pm::atan2(-0.0, 1.0), -0.0);
  expect("atan2(+0, -1)", pm::atan2(0.0, -1.0), kPi);
  expect("atan2(-0, -1)", pm::atan2(-0.0, -1.0), -kPi);
  expect("atan2(+0, +0)", pm::atan2(0.0, 0.0), 0.0);
  expect("atan2(-0, +0)", pm::atan2(-0.0, 0.0), -0.0);
  expect("atan2(+0, -0)", pm::atan2(0.0, -0.0), kPi);
  expect("atan2(-0, -0)", pm::atan2(-0.0, -0.0), -kPi);
  expect("atan2(+1, +0)", pm::atan2(1.0, 0.0), kPio2);
  expect("atan2(+1, -0)", pm::atan2(1.0, -0.0), kPio2);
  expect("atan2(-1, +0)", pm::atan2(-1.0, 0.0), -kPio2);
  expect("atan2(+1, +1)", pm::atan2(1.0, 1.0), kPio4);
  expect("atan2(-1, +1)", pm::atan2(-1.0, 1.0), -kPio4);
  expect("atan2(+1, -1)", pm::atan2(1.0, -1.0), k3Pio4);
  expect("atan2(-1, -1)", pm::atan2(-1.0, -1.0), -k3Pio4);
  expect("atan2(+5, +5)", pm::atan2(5.0, 5.0), kPio4);
  expect("atan2(+inf, +inf)", pm::atan2(kInf, kInf), kPio4);
  expect("atan2(+inf, -inf)", pm::atan2(kInf, -kInf), k3Pio4);
  expect("atan2(-inf, -inf)", pm::atan2(-kInf, -kInf), -k3Pio4);
  expect("atan2(+1, +inf)", pm::atan2(1.0, kInf), 0.0);
  expect("atan2(-1, +inf)", pm::atan2(-1.0, kInf), -0.0);
  expect("atan2(+1, -inf)", pm::atan2(1.0, -kInf), kPi);
  expect("atan2(+inf, +1)", pm::atan2(kInf, 1.0), kPio2);
  expect("atan2(-inf, -1)", pm::atan2(-kInf, -1.0), -kPio2);
  expect("atan2(tiny, +1)", pm::atan2(0x1p-60, 1.0), 0x1p-60);
  expect("atan2(tiny, +huge)", pm::atan2(1e-300, 1e300), 0.0);
  expect("atan2(nan, +1)", pm::atan2(kNaN, 1.0), kNaN);
  expect("atan2(+1, nan)", pm::atan2(1.0, kNaN), kNaN);

  expect("length(3, 4)", pm::length(3.0, 4.0), 5.0);
  expect("length(-3, -4)", pm::length(-3.0, -4.0), 5.0);
  expect("length(0, 0)", pm::length(0.0, 0.0), 0.0);
  expect("length(-0, 0)", pm::length(-0.0, 0.0), 0.0);
}

// Deterministic pseudo-random doubles in [0, 1).
struct Random {
  std::uint64_t state = 0x9E3779B97F4A7C15ULL;
  double next() {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return double(state >> 11) * 0x1p-53;
  }
};

void check_against_library() {
  // sin and cos: a dense grid over [-8 pi, 8 pi], random arguments up to 2^20 * pi / 2
  // (the accurate range; pin rotations in degrees times pi / 180 stay far below it),
  // and every pin rotation in whole and tenth degrees from -7200 to 7200, the way the
  // solver forms them.
  Sweep sine{"sin", 2}, cosine{"cos", 2};
  const auto both = [&](double x) {
    sine.add(pm::sin(x), std::sin(x), x);
    cosine.add(pm::cos(x), std::cos(x), x);
  };
  constexpr int kGrid = 2000000;
  for (int i = -kGrid; i <= kGrid; ++i) both(double(i) * (8 * kPi / kGrid));
  Random random;
  for (int i = 0; i < 2000000; ++i) {
    const double magnitude = std::ldexp(1.0, int(random.next() * 22) - 2);  // 0.25 .. 2^20
    both((random.next() * 2 - 1) * magnitude * kPio2);
  }
  for (int tenth = -72000; tenth <= 72000; ++tenth) both(double(tenth) / 10 * kPi / 180);
  sine.report();
  cosine.report();

  // atan2: a dense circle of directions at several lengths, and random pairs whose
  // exponents span 2^-40 .. 2^40, in all four quadrants.
  Sweep arc{"atan2", 3};
  constexpr int kDirections = 1000000;
  for (const double radius : {1e-6, 0.5, 1.0, 3.0, 1000.0, 1e9}) {
    for (int i = 0; i < kDirections; ++i) {
      const double angle = (double(i) / kDirections * 2 - 1) * kPi;
      const double y = radius * std::sin(angle), x = radius * std::cos(angle);
      arc.add(pm::atan2(y, x), std::atan2(y, x), y, x);
    }
  }
  for (int i = 0; i < 2000000; ++i) {
    const double y = (random.next() * 2 - 1) * std::ldexp(1.0, int(random.next() * 80) - 40);
    const double x = (random.next() * 2 - 1) * std::ldexp(1.0, int(random.next() * 80) - 40);
    arc.add(pm::atan2(y, x), std::atan2(y, x), y, x);
  }
  arc.report();

  // length is sqrt(x * x + y * y), so it equals that expression exactly.
  long long length_differences = 0;
  for (int i = 0; i < 1000000; ++i) {
    const double x = (random.next() * 2 - 1) * 1e4, y = (random.next() * 2 - 1) * 1e4;
    if (!same(pm::length(x, y), std::sqrt(x * x + y * y))) ++length_differences;
  }
  if (length_differences != 0) ++g_failures;
  std::printf("%s length: %lld of 1000000 differ from sqrt(x * x + y * y)\n", length_differences ? "FAIL" : "ok",
              length_differences);
}
}  // namespace

int main() {
  check_special_values();
  check_against_library();
  std::printf("%d failures\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
