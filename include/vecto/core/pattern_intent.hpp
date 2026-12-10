#pragma once

#include "vecto/core/animation_value.hpp"
#include "vecto/core/document_value_types.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>

namespace vecto::core {

// A Pattern repeats its nested children on a lattice. Settings are structural
// (owner decision 2026-10-11): editable, undoable and persistent, never keyed.
enum class PatternLattice : unsigned char { grid, brick, half_drop };
enum class PatternOutput : unsigned char { fill_artboard, columns_rows, single_tile, hidden };

struct PatternIntent final {
  double width{256.0}, height{256.0};
  double quality{1.0}; // Paint pixels per unit: 1, 2, 3 or 4.
  PatternLattice lattice{PatternLattice::grid};
  double offset{0.5};  // Brick row / Half-drop column shift, as a cell fraction.
  PatternOutput output{PatternOutput::fill_artboard};
  double columns{3.0}, rows{3.0};
  friend bool operator==(const PatternIntent&, const PatternIntent&) = default;
};

struct PatternNumber final {
  std::string_view property, label;
  double PatternIntent::* member;
  double low, high, step;
};

// One table owns inspector ranges, validation and serialization. Every value is
// a whole number except Offset.
inline constexpr std::array kPatternNumbers{
    PatternNumber{"pattern.width", "Width", &PatternIntent::width, 1, 8192, 1},
    PatternNumber{"pattern.height", "Height", &PatternIntent::height, 1, 8192, 1},
    PatternNumber{"pattern.offset", "Offset", &PatternIntent::offset, 0, 1, 0.01},
    PatternNumber{"pattern.columns", "Columns", &PatternIntent::columns, 1, 256, 1},
    PatternNumber{"pattern.rows", "Rows", &PatternIntent::rows, 1, 256, 1}};

inline const PatternNumber* pattern_number(std::string_view property) noexcept {
  for (const auto& spec : kPatternNumbers) if (spec.property == property) return &spec;
  return nullptr;
}
inline std::string_view pattern_lattice_name(PatternLattice lattice) noexcept {
  switch (lattice) {
    case PatternLattice::grid: return "grid";
    case PatternLattice::brick: return "brick";
    case PatternLattice::half_drop: return "half-drop";
  }
  return {};
}
inline std::optional<PatternLattice> parse_pattern_lattice(std::string_view text) noexcept {
  for (const auto lattice : {PatternLattice::grid, PatternLattice::brick, PatternLattice::half_drop})
    if (pattern_lattice_name(lattice) == text) return lattice;
  return std::nullopt;
}
inline std::string_view pattern_output_name(PatternOutput output) noexcept {
  switch (output) {
    case PatternOutput::fill_artboard: return "fill-artboard";
    case PatternOutput::columns_rows: return "columns-rows";
    case PatternOutput::single_tile: return "single-tile";
    case PatternOutput::hidden: return "hidden";
  }
  return {};
}
inline std::optional<PatternOutput> parse_pattern_output(std::string_view text) noexcept {
  for (const auto output : {PatternOutput::fill_artboard, PatternOutput::columns_rows,
                            PatternOutput::single_tile, PatternOutput::hidden})
    if (pattern_output_name(output) == text) return output;
  return std::nullopt;
}
inline std::string pattern_quality_name(double quality) {
  return std::to_string(static_cast<int>(quality)) + "x";
}
inline std::optional<double> parse_pattern_quality(std::string_view text) noexcept {
  for (const double quality : {1.0, 2.0, 3.0, 4.0})
    if (text.size() == 2 && text[1] == 'x' && text[0] == char('0' + int(quality))) return quality;
  return std::nullopt;
}
inline bool valid_pattern(const PatternIntent& value) noexcept {
  for (const auto& spec : kPatternNumbers) {
    const double number = value.*spec.member;
    if (!std::isfinite(number) || number < spec.low || number > spec.high) return false;
    if (spec.step == 1 && number != std::round(number)) return false;
  }
  return parse_pattern_quality(pattern_quality_name(value.quality)).value_or(0) == value.quality &&
      !pattern_lattice_name(value.lattice).empty() && !pattern_output_name(value.output).empty();
}
inline std::optional<AnimationValue> pattern_base(const PatternIntent& value, std::string_view property) {
  if (const auto* spec = pattern_number(property)) return value.*spec->member;
  if (property == "pattern.quality") return pattern_quality_name(value.quality);
  if (property == "pattern.lattice") return std::string(pattern_lattice_name(value.lattice));
  if (property == "pattern.output") return std::string(pattern_output_name(value.output));
  return std::nullopt;
}
inline bool set_pattern_value(PatternIntent& value, std::string_view property, const AnimationValue& sample) {
  if (const auto* spec = pattern_number(property)) {
    const auto* number = std::get_if<double>(&sample);
    if (!number || !std::isfinite(*number)) return false;
    auto next = std::clamp(*number, spec->low, spec->high);
    if (spec->step == 1) next = std::round(next);
    value.*spec->member = next;
    return true;
  }
  const auto* text = std::get_if<std::string>(&sample);
  if (!text) return false;
  if (property == "pattern.quality") {
    const auto quality = parse_pattern_quality(*text);
    if (quality) value.quality = *quality;
    return quality.has_value();
  }
  if (property == "pattern.lattice") {
    const auto lattice = parse_pattern_lattice(*text);
    if (lattice) value.lattice = *lattice;
    return lattice.has_value();
  }
  if (property == "pattern.output") {
    const auto output = parse_pattern_output(*text);
    if (output) value.output = *output;
    return output.has_value();
  }
  return false;
}

// Lattice basis in Pattern-local units: a = (W, t), b = (s, H). Shifts are
// quantized to whole Quality pixels so the paint pixel grid repeats exactly.
struct PatternLatticeBasis final {
  Point a, b;
  friend bool operator==(const PatternLatticeBasis&, const PatternLatticeBasis&) = default;
};
inline PatternLatticeBasis pattern_lattice_basis(const PatternIntent& value) noexcept {
  const auto shift = [&](double edge) { return std::round(value.offset * edge * value.quality) / value.quality; };
  PatternLatticeBasis basis{{value.width, 0.0}, {0.0, value.height}};
  if (value.lattice == PatternLattice::brick) basis.b.x = shift(value.width);
  if (value.lattice == PatternLattice::half_drop) basis.a.y = shift(value.height);
  return basis;
}

} // namespace vecto::core
