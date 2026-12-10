#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace vecto::core {
struct TextFontResource final {
  std::uint64_t fingerprint{};
  std::vector<std::uint8_t> bytes;
};

struct TextFontFamilyAlias final {
  std::string requested;
  std::string resolved;
  bool operator==(const TextFontFamilyAlias&) const = default;
};

// Accepted shaping resources, including platform family aliases that may not
// appear in the selected face's name table. Output never resolves them again.
struct TextFontResources final {
  std::vector<std::shared_ptr<const TextFontResource>> blobs;
  std::vector<TextFontFamilyAlias> family_aliases;
};
} // namespace vecto::core
