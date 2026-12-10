#pragma once

// Elementary functions that return the same bits on every IEEE 754 platform.
//
// The C standard does not say how std::sin, std::cos, std::atan2 or std::hypot round, and
// the C libraries of Windows, Linux, macOS, Android, iOS and the Web differ in the last
// bit. These versions use only +, -, *, / and sqrt on doubles (all correctly rounded by
// IEEE 754), std::floor, std::fabs and sign tests (exact), in a fixed order. They give the
// same result everywhere as long as the translation unit that defines them is compiled
// without contraction of a * b + c and without fast-math, which runtime/solver/CMakeLists.txt
// guarantees for this library in Vecto and in the runtime (decision D8). The definitions
// live in src/portable_math.cpp, not inline, so a caller compiled with other flags still
// gets these bits.
//
// Accuracy, measured against exact values: sin and cos within about 1 unit in the last place
// for |x| <= 2^20 * pi / 2 (about 1.6e6 radians); beyond that the argument reduction loses
// accuracy, but the result is still deterministic. atan2 within 2 units in the last place
// for all finite arguments, with the C99 Annex F results for zeros, infinities and NaN.
// runtime/solver/tests/portable_math_test.cpp checks the special values exactly and a
// dense sweep against the C library.

namespace vecto::core::portable {

double sin(double x) noexcept;
double cos(double x) noexcept;
double atan2(double y, double x) noexcept;

// sqrt(x * x + y * y), computed in that order. Unlike std::hypot it has no guard against
// overflow or underflow of the squares, so it is meant for lengths in document units
// (squares overflow beyond about 1e154 and lose precision below about 1e-154).
double length(double x, double y) noexcept;

}  // namespace vecto::core::portable
