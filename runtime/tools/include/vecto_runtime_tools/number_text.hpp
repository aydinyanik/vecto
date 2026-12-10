#pragma once

// Decimal text to float and double, correctly rounded and independent of the locale.
// std::from_chars everywhere except on Apple platforms: their C++ library has no
// floating-point std::from_chars before macOS 26, so strtod reads the same decimal
// grammar there, in the C locale.

#include <charconv>
#include <concepts>
#include <system_error>

#if defined(__APPLE__)
#include <cmath>
#include <cstdlib>
#include <string>
#include <type_traits>

#include <xlocale.h>
#endif

namespace vecto_runtime::tools {

#if defined(__APPLE__)

namespace detail {

inline const char* skip_digits(const char* at, const char* end) noexcept {
  while (at != end && *at >= '0' && *at <= '9') {
    ++at;
  }
  return at;
}

// The end of the decimal number at `begin`, or `begin` when there is none. No leading
// space, '+', hexadecimal, infinity or NaN.
inline const char* decimal_end(const char* begin, const char* end) noexcept {
  const char* digits = begin != end && *begin == '-' ? begin + 1 : begin;
  const char* at = skip_digits(digits, end);
  auto count = at - digits;
  if (at != end && *at == '.') {
    const char* fraction = at + 1;
    at = skip_digits(fraction, end);
    count += at - fraction;
  }
  if (count == 0) {
    return begin;
  }
  if (at != end && (*at == 'e' || *at == 'E')) {
    const char* exponent = at + 1;
    if (exponent != end && (*exponent == '+' || *exponent == '-')) {
      ++exponent;
    }
    const char* exponent_end = skip_digits(exponent, end);
    if (exponent_end != exponent) {
      at = exponent_end;
    }
  }
  return at;
}

// True when a digit before the exponent is not zero.
inline bool has_nonzero_digit(const std::string& text) noexcept {
  for (const char letter : text) {
    if (letter == 'e' || letter == 'E') {
      return false;
    }
    if (letter >= '1' && letter <= '9') {
      return true;
    }
  }
  return false;
}

}  // namespace detail

// As std::from_chars with std::chars_format::general: `out` changes only on success.
template <std::floating_point Number>
std::from_chars_result parse_decimal(const char* begin, const char* end, Number& out) {
  const char* number_end = detail::decimal_end(begin, end);
  if (number_end == begin) {
    return {begin, std::errc::invalid_argument};
  }
  const std::string text(begin, number_end);
  Number value{};
  if constexpr (std::is_same_v<Number, float>) {
    value = strtof_l(text.c_str(), nullptr, LC_C_LOCALE);
  } else {
    value = strtod_l(text.c_str(), nullptr, LC_C_LOCALE);
  }
  if (std::isinf(value) || (value == 0 && detail::has_nonzero_digit(text))) {
    return {number_end, std::errc::result_out_of_range};
  }
  out = value;
  return {number_end, std::errc()};
}

#else

template <std::floating_point Number>
std::from_chars_result parse_decimal(const char* begin, const char* end, Number& out) {
  return std::from_chars(begin, end, out, std::chars_format::general);
}

#endif

}  // namespace vecto_runtime::tools
