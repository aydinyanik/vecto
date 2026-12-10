#pragma once
#include "vecto/core/color.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {
// Immutable ICC profile bytes held by the document (never a path reference).
// Identity is the SHA-256 of the bytes; the description is presentation only.
// Parsing, validation and transforms belong to the vecto::color::icc adapter.
struct IccProfileResource final {
  std::string sha256;
  std::string description;
  std::vector<std::uint8_t> bytes;
};
inline constexpr std::size_t kMaxIccProfileResourceBytes = 4 * 1024 * 1024;

// Shared value handle with content (digest) equality; copies share the bytes.
struct IccProfileRef final {
  std::shared_ptr<const IccProfileResource> resource;
  [[nodiscard]] explicit operator bool() const noexcept { return resource != nullptr; }
  [[nodiscard]] const IccProfileResource* operator->() const noexcept { return resource.get(); }
  friend bool operator==(const IccProfileRef& a, const IccProfileRef& b) noexcept {
    if (!a.resource || !b.resource) return !a.resource && !b.resource;
    return a.resource->sha256 == b.resource->sha256;
  }
};
[[nodiscard]] inline bool valid_icc_digest(const std::string& digest) noexcept {
  if (digest.size() != 64) return false;
  for (const char c : digest) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  return true;
}
[[nodiscard]] inline bool valid_icc_profile_ref(const IccProfileRef& ref) noexcept {
  return ref.resource && valid_icc_digest(ref->sha256) && ref->bytes.size() >= 132 &&
      ref->bytes.size() <= kMaxIccProfileResourceBytes;
}

// A document reference whose resource is missing or unloadable keeps its digest
// with no bytes (visibly unresolved, round-tripped as "icc:<sha256>").
[[nodiscard]] inline bool valid_icc_reference(const IccProfileRef& ref) noexcept {
  return ref.resource && (ref->bytes.empty() ? valid_icc_digest(ref->sha256) : valid_icc_profile_ref(ref));
}

// Raster delivery destination: a built-in profile, or a custom ICC resource when
// icc is set (built_in is then unused). Implicit from ColorProfile for built-ins.
struct OutputColorProfile final {
  ColorProfile built_in{ColorProfile::srgb};
  IccProfileRef icc;
  OutputColorProfile() = default;
  OutputColorProfile(ColorProfile profile) : built_in(profile) {}  // NOLINT: implicit by design.
  explicit OutputColorProfile(IccProfileRef custom) : icc(std::move(custom)) {}
  [[nodiscard]] bool custom() const noexcept { return static_cast<bool>(icc); }
  // True only for plain built-in sRGB delivery (sRGB tags, no ICC for PNG/JPEG).
  [[nodiscard]] bool srgb() const noexcept { return !custom() && built_in == ColorProfile::srgb; }
  // ICC-005: a custom destination whose ICC header declares CMYK data selects CMYK
  // TIFF delivery; the adapter qualifies the whole profile when it compiles.
  [[nodiscard]] bool cmyk() const noexcept {
    if (!custom()) return false;
    const auto& bytes = icc->bytes;
    return bytes.size() >= 132 && bytes[16] == 'C' && bytes[17] == 'M' && bytes[18] == 'Y' && bytes[19] == 'K';
  }
  friend bool operator==(const OutputColorProfile& a, const OutputColorProfile& b) noexcept {
    return a.icc == b.icc && (a.custom() || a.built_in == b.built_in);
  }
};
}  // namespace vecto::core
