#pragma once

#include "vecto/core/repeat_intent.hpp"

#include <optional>
#include <string_view>

// FX Group settings: where a group's branch starts, how it combines with the stack, and
// its Repeat (fx_repeat.hpp). Steps and groups are effect entries (appearance.hpp).
namespace vecto::core {
enum class EffectGroupComposition { composite_branch, replace };
enum class EffectGroupInput { parent_input, previous_result, object_original };

[[nodiscard]] std::string_view effect_group_input_name(EffectGroupInput value) noexcept;
[[nodiscard]] std::optional<EffectGroupInput> parse_effect_group_input(std::string_view value) noexcept;

[[nodiscard]] std::string_view effect_group_composition_name(EffectGroupComposition value) noexcept;
[[nodiscard]] std::optional<EffectGroupComposition> parse_effect_group_composition(std::string_view value) noexcept;
} // namespace vecto::core
