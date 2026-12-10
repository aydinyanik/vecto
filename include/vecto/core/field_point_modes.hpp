#pragma once
// Which Points modes (FieldPointSampling) a Field layer owner offers and what Default
// reads there. Shared by the Fields list, inline attribute bindings and evaluation.
#include "vecto/core/effector_field_intent.hpp"

#include <optional>
#include <string_view>

namespace vecto::core {

class Document;

struct FieldPointModes final {
  bool per_object{};  // Per Object besides Default, Whole Object and Per Point
  bool detail{};      // Smooth / Fast for layers read per point
  std::string_view default_tip, whole_tip, point_tip;
};

// Primitives (not QR Code), Deformers, the Transform modifier and the Generate modifiers
// that read Fields where each value acts. Nullopt: every layer reads the whole input.
[[nodiscard]] std::optional<FieldPointModes> field_point_modes(const Document& document, const Uuid& owner);
// The mode a layer reads with on this owner, Automatic resolved to the owner's default.
[[nodiscard]] FieldPointSampling field_layer_point_sampling(const Document& document, const Uuid& owner,
    const FieldAssignment& layer);

}  // namespace vecto::core
