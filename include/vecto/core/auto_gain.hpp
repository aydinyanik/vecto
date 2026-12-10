#pragma once

#include "vecto/core/noise.hpp"
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
enum class AutoGainMode { luminosity, saturation };
[[nodiscard]] std::string_view auto_gain_mode_name(AutoGainMode value) noexcept;
[[nodiscard]] std::optional<AutoGainMode> parse_auto_gain_mode(std::string_view value) noexcept;

struct AutoGainSettings final {
#define AUTO_GAIN_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "auto_gain_fields.inc"
#undef AUTO_GAIN_FIELD
  std::vector<SplineProfilePoint> remap;
  friend bool operator==(const AutoGainSettings&, const AutoGainSettings&) = default;
};
struct AutoGainPatch final {
#define AUTO_GAIN_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "auto_gain_fields.inc"
#undef AUTO_GAIN_FIELD
  friend bool operator==(const AutoGainPatch&, const AutoGainPatch&) = default;
};
void apply_auto_gain_patch(AutoGainSettings& value, const AutoGainPatch& patch);
[[nodiscard]] bool valid_auto_gain(const AutoGainSettings& value) noexcept;
[[nodiscard]] std::string auto_gain_remap_field(const Uuid& point, std::string_view field);

struct AutoGainRemapProperties final {
  Uuid source_effect;
  std::vector<SplineProfilePoint> points;
  bool replace_values{};
  friend bool operator==(const AutoGainRemapProperties&, const AutoGainRemapProperties&) = default;
};
} // namespace vecto::core
