#pragma once
// Mask objects: hierarchy nodes that mask their parent object's output, or one FX,
// FX Group, Fill or Stroke of the parent's Styles. Sibling order is combination order.

#include "vecto/core/animation_value.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/masking.hpp"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

class Document;

// Follow parent moves the coverage with the Mask's world transform relative to its
// anchor (that world when the Mask was placed), which the hierarchy keeps relative to
// its parent; Stay with source keeps the source's own scene-aligned coverage.
enum class MaskFollow : std::uint8_t { parent, source };

struct MaskObjectIntent final : VectoObjectIntent {
  MaskObjectIntent() : VectoObjectIntent("Mask") {}
  std::optional<Uuid> source;
  // `target` and `placement` follow `component` at evaluation: an FX or FX Group is
  // masked where it contributes, everything else at its output.
  MaskSettings mask;
  MaskFollow follow{MaskFollow::parent};
  // The Mask's world transform at which its coverage matches the source's placement.
  AffineTransform anchor{};
  // An FX, FX Group, Fill or Stroke of the parent's Styles; none masks the parent's
  // output. A deleted component leaves the Mask dormant.
  std::optional<Uuid> component;
  // Linked Masks take their shared settings (mask_shared_property) from this Mask.
  std::optional<Uuid> link;
  // The Cryptomatte interpretation's picked names (manifest names, `<hex>` ids or wildcards),
  // matched in the Source's Cryptomatte layer.
  std::vector<std::string> mattes;
  friend bool operator==(const MaskObjectIntent&, const MaskObjectIntent&) = default;
};

inline constexpr std::string_view kMaskObjectSource = "mask.source";
inline constexpr std::string_view kMaskObjectOperation = "mask.operation";
inline constexpr std::string_view kMaskObjectInterpretation = "mask.interpretation";
inline constexpr std::string_view kMaskObjectStage = "mask.stage";
inline constexpr std::string_view kMaskObjectInvert = "mask.invert";
inline constexpr std::string_view kMaskObjectStrength = "mask.strength";
inline constexpr std::string_view kMaskObjectFeather = "mask.feather";
inline constexpr std::string_view kMaskObjectFollow = "mask.follow";
inline constexpr std::string_view kMaskObjectPremultiplied = "mask.premultiplied";
// The matte list as text (cryptomatte_matte_text: comma-separated names).
inline constexpr std::string_view kMaskObjectMattes = "mask.mattes";

[[nodiscard]] constexpr std::string_view mask_follow_name(MaskFollow value) noexcept {
  return value == MaskFollow::parent ? "parent" : value == MaskFollow::source ? "source" : "";
}
[[nodiscard]] constexpr std::optional<MaskFollow> parse_mask_follow(std::string_view value) noexcept {
  if (value == "parent") return MaskFollow::parent;
  if (value == "source") return MaskFollow::source;
  return std::nullopt;
}
[[nodiscard]] constexpr bool mask_object_property(std::string_view property) noexcept {
  return property == kMaskObjectSource || property == kMaskObjectOperation || property == kMaskObjectInterpretation ||
         property == kMaskObjectStage || property == kMaskObjectInvert ||
         property == kMaskObjectStrength || property == kMaskObjectFeather || property == kMaskObjectFollow ||
         property == kMaskObjectPremultiplied || property == kMaskObjectMattes;
}
// Source, interpretation, mattes, stage, invert and feather are shared by linked Masks, with
// the Mask FX; operation, strength, follow and enabled stay per use.
[[nodiscard]] constexpr bool mask_shared_property(std::string_view property) noexcept {
  return property == kMaskObjectSource || property == kMaskObjectInterpretation || property == kMaskObjectMattes ||
         property == kMaskObjectStage || property == kMaskObjectInvert || property == kMaskObjectFeather;
}
[[nodiscard]] bool valid_mask_object(const MaskObjectIntent&) noexcept;
// Whether a keyed value suits a mask.* address (modes and follow parse; numbers are finite).
[[nodiscard]] bool valid_mask_object_value(std::string_view property, const AnimationValue&) noexcept;
// The Mask holding `mask`'s shared settings and Mask FX: its link, else itself.
[[nodiscard]] const MaskObjectIntent& mask_settings_owner(const Document&, const MaskObjectIntent&) noexcept;
// The FX, FX Group, Fill or Stroke of `to_owner`'s Styles at the same Style and
// position as `component` among `from_owner`'s (a copied owner's matching component).
[[nodiscard]] std::optional<Uuid> corresponding_style_component(const Document& from, const Uuid& from_owner,
    const Document& to, const Uuid& to_owner, const Uuid& component) noexcept;
// The coverage offset applied to the source scene: identity for Stay with source, else
// the Mask's world transform relative to its anchor (identity when unavailable).
[[nodiscard]] AffineTransform mask_follow_offset(const Document&, const MaskObjectIntent&) noexcept;
// Stay with source: a Mask's own move carries its (linked) source by the same world
// motion, `before` being the Mask's world transform before the edit, so the coverage
// follows the box. Locked or absent sources stay; `skip` lists sources the same edit
// already moves. Returns the moved source; callers mark it changed.
std::optional<Uuid> carry_mask_source(Document&, const MaskObjectIntent& mask, const AffineTransform& before,
                                      const std::vector<Uuid>& skip = {});
// `mask`'s settings with the shared members read from its link.
[[nodiscard]] MaskSettings effective_mask_settings(const Document&, const MaskObjectIntent&) noexcept;

}  // namespace vecto::core
