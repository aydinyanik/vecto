#pragma once

#include "vecto/core/document_primitives.hpp"
#include <array>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
struct GroupIntent;
struct DrawItem;

// Embedded Attach reference. Editable curves use UUIDs; parametric shapes use
// their source-local semantic control ID. Neither is an evaluated array index.
struct PointAttachment final {
  Uuid object;
  Uuid anchor;
  std::uint32_t semantic{};
  friend bool operator==(const PointAttachment&, const PointAttachment&) = default;
};
struct AttachmentPoint final {
  PointAttachment reference;
  Point position; // Artboard/world space, after the evaluated modifier stack.
  std::size_t ordinal{};
};
using AttachmentGeometry = std::function<const DrawItem*(const Uuid&)>;
[[nodiscard]] AttachmentGeometry attachment_geometry(std::span<const DrawItem>);
[[nodiscard]] std::vector<AttachmentPoint> attachment_points(const Document&, const Uuid&, const DrawItem* evaluated = nullptr);
[[nodiscard]] std::optional<Point> resolve_point_attachment(const Document&, const PointAttachment&, std::string& problem,
    const DrawItem* evaluated = nullptr);

enum class DimensionMode : std::uint8_t { aligned, horizontal, vertical };
enum class DimensionUnit : std::uint8_t { artboard, pixels, millimeters, centimeters, inches, points };
enum class DimensionTextOrientation : std::uint8_t { aligned, horizontal };
enum class DimensionFontStyle : std::uint8_t { regular, italic, oblique };
struct DimensionIntent final {
  PointAttachment start, end;
  DimensionMode mode{};
  DimensionUnit unit{};
  DimensionTextOrientation text_orientation{};
  std::string font_family{"Noto Sans"};
  DimensionFontStyle font_style{};
  double font_weight{400};
  double offset{32}, text_size{14}, arrow_size{6}, line_width{1}, precision{2};
  friend bool operator==(const DimensionIntent&, const DimensionIntent&) = default;
};
struct DimensionNumber final {
  std::string_view id, label;
  double DimensionIntent::*member;
  double minimum, maximum, initial;
  bool integral{};
};
inline constexpr std::array kDimensionNumbers{
    DimensionNumber{"dimension.offset", "Offset", &DimensionIntent::offset, -1000000, 1000000, 32},
    DimensionNumber{"dimension.text_size", "Text Size", &DimensionIntent::text_size, 1, 10000, 14},
    DimensionNumber{"dimension.arrow_size", "Arrow Size", &DimensionIntent::arrow_size, 0, 10000, 6},
    DimensionNumber{"dimension.line_width", "Line Width", &DimensionIntent::line_width, 0.01, 1000, 1},
    DimensionNumber{"dimension.precision", "Decimal Places", &DimensionIntent::precision, 0, 6, 2, true},
    DimensionNumber{"dimension.font_weight", "Weight", &DimensionIntent::font_weight, 1, 1000, 400}};
inline constexpr std::array<std::string_view, 3> kDimensionModes{"aligned", "horizontal", "vertical"};
inline constexpr std::array<std::string_view, 6> kDimensionUnits{"artboard", "px", "mm", "cm", "in", "pt"};
inline constexpr std::array<std::string_view, 2> kDimensionTextOrientations{"aligned", "horizontal"};
inline constexpr std::array<std::string_view, 3> kDimensionFontStyles{"Regular", "Italic", "Oblique"};
[[nodiscard]] const DimensionIntent* dimension_of(const Document&, const Uuid&) noexcept;
[[nodiscard]] DimensionIntent* mutable_dimension_of(Document&, const Uuid&) noexcept;
[[nodiscard]] bool valid_dimension(const DimensionIntent&) noexcept;
[[nodiscard]] bool valid_dimension_group(const GroupIntent&) noexcept;

struct DimensionMeasurement final {
  Point start, end, first, last, direction, normal;
  double value{};
  std::string label;
};
[[nodiscard]] std::optional<DimensionMeasurement> measure_dimension(const Document&, const DimensionIntent&, std::string& problem,
    const AttachmentGeometry& geometry = {});
[[nodiscard]] std::string attachment_label(const Document&, const PointAttachment&);
} // namespace vecto::core
