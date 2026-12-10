#pragma once
// Field targets of primitives (all kinds but QR Code). Shared by
// the Fields list, inline attribute bindings and evaluation. Values written here
// go to a disposable evaluation copy, never to the authored intent.
#include "vecto/core/document_intents.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace vecto::core {

struct PrimitiveFieldTarget final {
  std::string_view property, label;
  double low{}, high{};
  bool per_point{};  // primitive_field_per_point
};

// A target resolved once for repeated per-point reads and writes.
struct PrimitiveFieldSlot final {
  std::string_view property;
  std::uint16_t index{};  // a primitive table row, then the Pattern Grid table's rows
};

// In inspector order; Pattern Grid lists the table entries its mode shows.
[[nodiscard]] std::vector<PrimitiveFieldTarget> primitive_field_targets(const PrimitiveIntent& primitive);
[[nodiscard]] double primitive_field_value(const PrimitiveIntent& primitive, std::string_view property) noexcept;
// Clamps to the target range and rounds counts and choices.
void set_primitive_field_value(PrimitiveIntent& primitive, std::string_view property, double value) noexcept;
[[nodiscard]] std::optional<PrimitiveFieldSlot> primitive_field_slot(std::string_view property) noexcept;
[[nodiscard]] double primitive_field_value(const PrimitiveIntent& primitive, PrimitiveFieldSlot slot) noexcept;
void set_primitive_field_value(PrimitiveIntent& primitive, PrimitiveFieldSlot slot, double value) noexcept;

// Layer targets name the shape's own targets, a constraint tag's Strength or all
// ("*"); a QR Code has no layers. Pattern Grid targets hidden by its mode stay valid.
[[nodiscard]] bool valid_primitive_field_targets(const PrimitiveIntent& primitive);

// Whether a target can be read per point on this kind. Counts, seeds and choices,
// single-feature roundings, Crescent (its outline changes form) and the Pattern Grid
// settings that build its mesh are read for the whole object only.
[[nodiscard]] bool primitive_field_per_point(PrimitiveKind kind, std::string_view property) noexcept;
// Automatic layers read these per point: phases, Pattern Grid gaps (per cell) and
// Line Grid variation (per line). Everything else defaults to the whole object.
[[nodiscard]] bool primitive_field_default_per_point(PrimitiveKind kind, std::string_view property) noexcept;
// Whether an Automatic layer reads any of its targets on this primitive per point.
[[nodiscard]] bool primitive_layer_defaults_per_point(const PrimitiveIntent& primitive, const FieldAssignment& layer);

// A deformer's Field targets, as its Fields list offers them: the deformation itself
// (kModifierFieldInfluence, named for the kind), then its secondary parameters
// (visit_deformer_field_parameters). A deformer reads every target per point.
[[nodiscard]] std::vector<PrimitiveFieldTarget> deformer_field_targets(const BendIntent& deformer);

// The Field targets a Generate modifier's curve sampling reads (GenerateFieldSampling), in
// Fields-list order: the kind's own parameters, then its visited ones
// (visit_generate_field_parameters, Trim's visit_trim_field_targets). Kinds that sample their
// Fields elsewhere (Transform, Automata, Packing, Speed Lines and the other item modifiers)
// have none here. The scene modifier's Fields list and a graph Generate node's Field sockets
// both offer this list (MAT-012).
[[nodiscard]] std::vector<PrimitiveFieldTarget> generate_field_targets(const GenerateModifierIntent& generate);

}  // namespace vecto::core
