#pragma once
// Document resource table for ICC profile bytes: stored once per document as
// base64, keyed by SHA-256, and referenced from artboard settings as "icc:<sha256>".
#include "vecto/core/icc_profile_resource.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
inline std::string icc_bytes_base64(const std::vector<std::uint8_t>& bytes) {
  static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string result;
  result.reserve((bytes.size() + 2) / 3 * 4);
  for (std::size_t i = 0; i < bytes.size(); i += 3) {
    const std::uint32_t chunk = std::uint32_t(bytes[i]) << 16 |
        (i + 1 < bytes.size() ? std::uint32_t(bytes[i + 1]) << 8 : 0u) |
        (i + 2 < bytes.size() ? std::uint32_t(bytes[i + 2]) : 0u);
    result.push_back(alphabet[(chunk >> 18) & 63]);
    result.push_back(alphabet[(chunk >> 12) & 63]);
    result.push_back(i + 1 < bytes.size() ? alphabet[(chunk >> 6) & 63] : '=');
    result.push_back(i + 2 < bytes.size() ? alphabet[chunk & 63] : '=');
  }
  return result;
}
inline std::optional<std::vector<std::uint8_t>> icc_bytes_from_base64(std::string_view text) {
  const auto decode = [](char c) -> int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '+' ? 62 : c == '/' ? 63 : -1;
  };
  if (text.size() % 4 || text.size() / 4 * 3 > kMaxIccProfileResourceBytes + 2) return std::nullopt;
  std::vector<std::uint8_t> bytes;
  bytes.reserve(text.size() / 4 * 3);
  for (std::size_t i = 0; i < text.size(); i += 4) {
    std::uint32_t chunk{};
    int padding{};
    for (std::size_t j = 0; j < 4; ++j) {
      if (text[i + j] == '=' && i + 4 == text.size() && j >= 2) { ++padding; chunk <<= 6; continue; }
      const int value = decode(text[i + j]);
      if (value < 0 || padding) return std::nullopt;
      chunk = (chunk << 6) | std::uint32_t(value);
    }
    bytes.push_back(std::uint8_t(chunk >> 16));
    if (padding < 2) bytes.push_back(std::uint8_t(chunk >> 8));
    if (padding < 1) bytes.push_back(std::uint8_t(chunk));
  }
  return bytes;
}
}  // namespace vecto::core
