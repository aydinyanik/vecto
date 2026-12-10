#pragma once
// API-015: FX parameters by their shared FX field table address (effect_animation_fields.inc).
#include "vecto/core/animation_value.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/effect_types.hpp"

#include <optional>
#include <string_view>
#include <vector>

namespace vecto::core {
struct EffectEntry;
struct EffectProperties;
// The table's addresses (unique, table order).
[[nodiscard]] const std::vector<std::string_view>& effect_table_fields();
// The noise settings of the Noise FX and Noise Deform (`noise.<field>`, the shared noise field list):
// the same addresses their inspector cards key, outside the FX field table.
[[nodiscard]] const std::vector<std::string_view>& effect_noise_fields();
// Whether the FX type carries `noise.<field>` settings the bridge edits.
[[nodiscard]] bool effect_noise_owner(EffectType type) noexcept;
// Whether the address has a patch slot in EffectProperties with a supported value type.
[[nodiscard]] bool effect_field_editable(std::string_view field);
// The effect's authored value of an editable address it carries, as a typed animation value (modes as tokens).
[[nodiscard]] std::optional<AnimationValue> effect_field_value(const EffectEntry& effect, std::string_view field);
// Writes `value` into the address's patch slot, validating type, range and mode tokens. A `noise.<field>`
// goes into the noise patch of `noise_owner` (the Noise FX's or Noise Deform's), as its inspector card sends it.
[[nodiscard]] std::optional<LifecycleRefusal> write_effect_field(EffectProperties& patch, std::string_view field,
                                                                 const AnimationValue& value,
                                                                 EffectType noise_owner = EffectType::noise);
class Document;
// An FX source field's target checked as the picker's command checks it (EffectSourceRule): `not_found` for an ID
// that names no object or FX branch output, `wrong_kind` for one the field cannot read. Empty values (None) pass.
[[nodiscard]] std::optional<LifecycleRefusal> effect_source_refusal(const Document& document, std::string_view field,
                                                                    const AnimationValue& value);
}  // namespace vecto::core
