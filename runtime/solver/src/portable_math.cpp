#include "vecto/core/portable_math.hpp"

#include <array>
#include <cmath>
#include <cstddef>

// Portable sin, cos and atan2 (see the header). The algorithms are the textbook ones:
// Cody-Waite reduction by pi / 2 with Taylor kernels on [-pi / 4, pi / 4], and an
// arctangent reduced to |u| <= 1 / 16 around a table of atan(i / 8). All constants are
// written as hexadecimal literals, so every compiler reads the same bits; they were
// computed with exact rational arithmetic (the nearest double, ties to even).

namespace vecto::core::portable {
namespace {

// pi / 2 in three parts. The first two have 33 significant bits, so k * part is exact for
// |k| < 2^20; the third holds the next 53 bits.
constexpr double kPio2Part1 = 0x1.921fb54400000p+0;
constexpr double kPio2Part2 = 0x1.0b4611a600000p-34;
constexpr double kPio2Part3 = 0x1.3198a2e037073p-69;
constexpr double kTwoOverPi = 0x1.45f306dc9c883p-1;

// pi, pi / 2 and pi / 4 as the nearest double (Hi) plus the nearest double to the rest (Lo).
constexpr double kPiHi = 0x1.921fb54442d18p+1;
constexpr double kPiLo = 0x1.1a62633145c07p-53;
constexpr double kPio2Hi = 0x1.921fb54442d18p+0;
constexpr double kPio2Lo = 0x1.1a62633145c07p-54;
constexpr double kPio4 = 0x1.921fb54442d18p-1;
constexpr double k3Pio4 = 0x1.2d97c7f3321d2p+1;

// Below this size sin(x) rounds to x and cos(x) to 1.
constexpr double kTiny = 0x1p-27;

// Taylor coefficients: sin r = r + r^3 (S3 + r^2 (S5 + ...)), (-1)^n / (2n + 1)! up to 1/17!.
// The first omitted term, r^19 / 19!, is below 1e-19 for |r| <= pi / 4.
constexpr std::array<double, 8> kSin{
    -0x1.5555555555555p-3, 0x1.1111111111111p-7,  -0x1.a01a01a01a01ap-13, 0x1.71de3a556c734p-19,
    -0x1.ae64567f544e4p-26, 0x1.6124613a86d09p-33, -0x1.ae7f3e733b81fp-41, 0x1.952c77030ad4ap-49,
};
// cos r = 1 - r^2 / 2 + r^4 (C4 + r^2 (C6 + ...)), (-1)^n / (2n)! from 1/4! up to 1/18!.
constexpr std::array<double, 8> kCos{
    0x1.5555555555555p-5,  -0x1.6c16c16c16c17p-10, 0x1.a01a01a01a01ap-16, -0x1.27e4fb7789f5cp-22,
    0x1.1eed8eff8d898p-29, -0x1.93974a8c07c9dp-37, 0x1.ae7f3e733b81fp-45, -0x1.6827863b97d97p-53,
};
// atan u = u + u^3 (A3 + u^2 (A5 + ...)), (-1)^n / (2n + 1) up to 1/15. The first omitted
// term, u^17 / 17, is below 2^-72 for |u| <= 1 / 16.
constexpr std::array<double, 7> kAtan{
    -0x1.5555555555555p-2, 0x1.999999999999ap-3,  -0x1.2492492492492p-3, 0x1.c71c71c71c71cp-4,
    -0x1.745d1745d1746p-4, 0x1.3b13b13b13b14p-4, -0x1.1111111111111p-4,
};
// atan(i / 8) for i = 0 .. 8 as Hi + Lo.
constexpr std::array<double, 9> kAtanHi{
    0.0,
    0x1.fd5ba9aac2f6ep-4,
    0x1.f5b75f92c80ddp-3,
    0x1.6f61941e4def1p-2,
    0x1.dac670561bb4fp-2,
    0x1.1e00babdefeb4p-1,
    0x1.4978fa3269ee1p-1,
    0x1.700a7c5784634p-1,
    0x1.921fb54442d18p-1,
};
constexpr std::array<double, 9> kAtanLo{
    0.0,
    -0x1.cd37686760c17p-59,
    0x1.8ab6e3cf7afbdp-57,
    -0x1.c63aae6f6e918p-56,
    0x1.a2b7f222f65e2p-56,
    -0x1.928df287a668fp-58,
    0x1.2419a87f2a458p-56,
    -0x1.8c34d25aadef6p-56,
    0x1.1a62633145c07p-55,
};

// Horner evaluation of c[0] + z (c[1] + z (c[2] + ...)), last coefficient first.
template <std::size_t N>
double horner(const std::array<double, N>& c, double z) noexcept {
  double p = c[N - 1];
  for (std::size_t i = N - 1; i > 0; --i) p = p * z + c[i - 1];
  return p;
}

// sin and cos of r + lo, |r| <= pi / 4 (a little more is harmless), |lo| <= ulp(r): the
// first-order term of lo, lo * cos r and -lo * sin r, keeps the reduction's rounding out.
double sin_kernel(double r, double lo) noexcept {
  const double z = r * r;
  return r + ((r * z) * horner(kSin, z) + lo * (1.0 - 0.5 * z));
}
double cos_kernel(double r, double lo) noexcept {
  const double z = r * r;
  return 1.0 - (0.5 * z - ((z * z) * horner(kCos, z) - r * lo));
}

// a + b as the rounded sum and its exact rounding error (Knuth's two-sum).
struct Sum {
  double value;
  double error;
};
Sum two_sum(double a, double b) noexcept {
  const double s = a + b;
  const double v = s - a;
  return {s, (a - (s - v)) + (b - v)};
}

// x = k * pi / 2 + r + lo with k the nearest integer to x * 2 / pi; quadrant is k mod 4.
// While |k| < 2^20, x - k * part1 and k * part2 are exact, and the two-sums keep the
// rounding of the remaining subtractions in lo.
struct Reduced {
  double r;
  double lo;
  int quadrant;
};
Reduced reduce(double x) noexcept {
  const double k = std::floor(x * kTwoOverPi + 0.5);
  const Sum first = two_sum(x - k * kPio2Part1, -(k * kPio2Part2));
  const Sum second = two_sum(first.value, first.error - k * kPio2Part3);
  // Exact for any integer-valued k: k / 4 is a power-of-two scaling, floor is exact.
  const double quadrant = k - 4.0 * std::floor(k * 0.25);
  return {second.value, second.error, static_cast<int>(quadrant)};
}

// atan(t) for 0 <= t <= 1: atan(t) = atan(c) + atan(u), c = i / 8 nearest to t,
// u = (t - c) / (1 + t c), |u| <= 1 / 16. t - c is exact (Sterbenz) for i >= 1.
double atan_unit(double t) noexcept {
  const int i = static_cast<int>(std::floor(t * 8.0 + 0.5));
  const double c = double(i) * 0.125;
  const double u = (t - c) / (1.0 + t * c);
  const double z = u * u;
  const double tail = u + (u * z) * horner(kAtan, z);
  return kAtanHi[std::size_t(i)] + (kAtanLo[std::size_t(i)] + tail);
}

}  // namespace

double sin(double x) noexcept {
  if (!std::isfinite(x)) return x - x;  // NaN for infinities and NaN
  if (std::fabs(x) < kTiny) return x;   // keeps the sign of zero
  const Reduced at = reduce(x);
  switch (at.quadrant) {
    case 0: return sin_kernel(at.r, at.lo);
    case 1: return cos_kernel(at.r, at.lo);
    case 2: return -sin_kernel(at.r, at.lo);
    default: return -cos_kernel(at.r, at.lo);
  }
}

double cos(double x) noexcept {
  if (!std::isfinite(x)) return x - x;
  if (std::fabs(x) < kTiny) return 1.0;
  const Reduced at = reduce(x);
  switch (at.quadrant) {
    case 0: return cos_kernel(at.r, at.lo);
    case 1: return -sin_kernel(at.r, at.lo);
    case 2: return -cos_kernel(at.r, at.lo);
    default: return sin_kernel(at.r, at.lo);
  }
}

double atan2(double y, double x) noexcept {
  if (std::isnan(x) || std::isnan(y)) return x + y;
  const double ax = std::fabs(x), ay = std::fabs(y);
  const bool left = std::signbit(x);  // -0 counts as left, as in C99 Annex F
  double angle = 0;
  if (ay == 0) {
    angle = left ? kPiHi : 0.0;
  } else if (ax == 0) {
    angle = kPio2Hi;
  } else if (std::isinf(ax) && std::isinf(ay)) {
    angle = left ? k3Pio4 : kPio4;
  } else if (std::isinf(ax)) {
    angle = left ? kPiHi : 0.0;
  } else if (std::isinf(ay)) {
    angle = kPio2Hi;
  } else if (ay <= ax) {
    const double a = atan_unit(ay / ax);
    angle = left ? kPiHi - (a - kPiLo) : a;
  } else {
    const double a = atan_unit(ax / ay);
    angle = left ? kPio2Hi + (a + kPio2Lo) : kPio2Hi - (a - kPio2Lo);
  }
  return std::signbit(y) ? -angle : angle;
}

double length(double x, double y) noexcept { return std::sqrt(x * x + y * y); }

}  // namespace vecto::core::portable
