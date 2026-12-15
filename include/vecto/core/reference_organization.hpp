#pragma once
#include "vecto/core/document_value_types.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
enum class ReferenceKind { alembic, image, sequence, video, audio, font, gltf, data };
struct ReferenceUse final {
  Uuid owner;
  ReferenceKind kind{};
  std::string slot; // Requested family for fonts; empty for other sources.
  std::string font_style{"Regular"};
  friend bool operator==(const ReferenceUse&, const ReferenceUse&) = default;
};
// Project organization, not evaluated or animated scene properties. Placements
// follow usages rather than paths/digests, so relinking retains their folders.
struct ReferenceFolder final {
  Uuid id;
  std::optional<Uuid> parent;
  std::string name{"New Folder"};
  std::uint32_t color{0xc99c55}; // Opaque display sRGB, 0xRRGGBB.
  std::uint32_t order{};
  friend bool operator==(const ReferenceFolder&, const ReferenceFolder&) = default;
};
struct ReferencePlacement final {
  ReferenceUse use;
  std::optional<Uuid> folder;
  std::uint32_t order{};
  friend bool operator==(const ReferencePlacement&, const ReferencePlacement&) = default;
};
struct ReferenceOrganization final {
  std::vector<ReferenceFolder> folders;
  std::vector<ReferencePlacement> placements;
  friend bool operator==(const ReferenceOrganization&, const ReferenceOrganization&) = default;
};
[[nodiscard]] bool valid_reference_organization(const ReferenceOrganization&);
} // namespace vecto::core
