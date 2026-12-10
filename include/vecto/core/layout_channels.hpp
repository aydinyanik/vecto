#pragma once

#include "vecto/core/document.hpp"
#include <span>
#include <tuple>
#include <type_traits>

namespace vecto::core {

struct LayoutChannelInfo final {
  std::string property;
  std::string label;
  double minimum{}, maximum{1000000};
  std::string_view choices{};
};

// One definition supplies typed animation, validation, persistence and production
// control defaults. Enum labels are also the stable serialized Step values. A
// field names its storage, so animation descriptors bind it at compile time.
template<class Owner, class T>
struct LayoutField final {
  std::string_view key, label;
  T Owner::*member;
  double minimum{}, maximum{1000000};
  std::string_view choices{};
};
template<class Owner, class T>
constexpr LayoutField<Owner, T> layout_field(std::string_view key, std::string_view label, T Owner::*member,
                                             double minimum = 0, double maximum = 1000000,
                                             std::string_view choices = {}) {
  return {key, label, member, minimum, maximum, choices};
}

inline constexpr std::string_view kLayoutSizingChoices = "Fixed|Fill|Hug|Percentage";
inline constexpr std::string_view kLayoutAlignChoices = "Start|Center|End";
inline constexpr std::string_view kLayoutTrackSizingChoices = "Automatic|Fixed|Balanced";

// Settings channels before the column and row tracks; kLayoutSettingsTailFields follow them.
inline constexpr auto kLayoutSettingsFields = std::tuple{
  layout_field("mode", "Arrangement", &LayoutSettings::mode, 0, 4, "Anchored|Horizontal|Vertical|Grid|Wrap"),
  layout_field("width_policy", "Width Sizing", &LayoutSettings::width_policy, 0, 3, kLayoutSizingChoices),
  layout_field("height_policy", "Height Sizing", &LayoutSettings::height_policy, 0, 3, kLayoutSizingChoices),
  layout_field("width", "Width", &LayoutSettings::width), layout_field("height", "Height", &LayoutSettings::height),
  layout_field("width_percent", "Width %", &LayoutSettings::width_percent, 0, 10000),
  layout_field("height_percent", "Height %", &LayoutSettings::height_percent, 0, 10000),
  layout_field("min_width", "Minimum Width", &LayoutSettings::min_width),
  layout_field("max_width", "Maximum Width", &LayoutSettings::max_width),
  layout_field("min_height", "Minimum Height", &LayoutSettings::min_height),
  layout_field("max_height", "Maximum Height", &LayoutSettings::max_height),
  layout_field("padding_left", "Left Padding", &LayoutSettings::padding_left),
  layout_field("padding_top", "Top Padding", &LayoutSettings::padding_top),
  layout_field("padding_right", "Right Padding", &LayoutSettings::padding_right),
  layout_field("padding_bottom", "Bottom Padding", &LayoutSettings::padding_bottom),
  layout_field("gap", "Gap", &LayoutSettings::gap), layout_field("line_gap", "Line Gap", &LayoutSettings::line_gap),
  layout_field("main_align", "Main Alignment", &LayoutSettings::main_align, 0, 2, kLayoutAlignChoices),
  layout_field("cross_align", "Cross Alignment", &LayoutSettings::cross_align, 0, 2, kLayoutAlignChoices),
  layout_field("columns", "Columns", &LayoutSettings::columns, 1, 4096),
  layout_field("column_sizing", "Column Sizing", &LayoutSettings::column_sizing, 0, 2, kLayoutTrackSizingChoices),
  layout_field("row_sizing", "Row Sizing", &LayoutSettings::row_sizing, 0, 2, kLayoutTrackSizingChoices),
};
inline constexpr auto kLayoutSettingsTailFields = std::tuple{
  layout_field("clip_content", "Clip Content", &LayoutSettings::clip_content),
};
// Variant conditions, below layout.variant.<id>.; its settings follow under .override.
inline constexpr auto kLayoutVariantFields = std::tuple{
  layout_field("enabled", "Enabled", &LayoutVariant::enabled),
  layout_field("min_width", "Minimum Logical Width", &LayoutVariant::min_width),
  layout_field("max_width", "Maximum Logical Width", &LayoutVariant::max_width),
  layout_field("min_aspect", "Minimum Aspect Ratio", &LayoutVariant::min_aspect),
  layout_field("max_aspect", "Maximum Aspect Ratio", &LayoutVariant::max_aspect),
};
inline constexpr auto kLayoutItemFields = std::tuple{
  layout_field("managed", "Use Layout", &LayoutItemIntent::managed),
  layout_field("anchor_x", "Horizontal Anchor", &LayoutItemIntent::anchor_x, 0, 2, kLayoutAlignChoices),
  layout_field("anchor_y", "Vertical Anchor", &LayoutItemIntent::anchor_y, 0, 2, kLayoutAlignChoices),
  layout_field("width_policy", "Slot Width Sizing", &LayoutItemIntent::width_policy, 0, 3, kLayoutSizingChoices),
  layout_field("height_policy", "Slot Height Sizing", &LayoutItemIntent::height_policy, 0, 3, kLayoutSizingChoices),
  layout_field("width", "Slot Width", &LayoutItemIntent::width),
  layout_field("height", "Slot Height", &LayoutItemIntent::height),
  layout_field("width_percent", "Slot Width %", &LayoutItemIntent::width_percent, 0, 10000),
  layout_field("height_percent", "Slot Height %", &LayoutItemIntent::height_percent, 0, 10000),
  layout_field("min_width", "Minimum Width", &LayoutItemIntent::min_width),
  layout_field("max_width", "Maximum Width", &LayoutItemIntent::max_width),
  layout_field("min_height", "Minimum Height", &LayoutItemIntent::min_height),
  layout_field("max_height", "Maximum Height", &LayoutItemIntent::max_height),
  layout_field("stored_frame", "Use Stored Frame", &LayoutItemIntent::stored_frame),
  layout_field("frame_x", "Frame X", &LayoutItemIntent::frame_x, -1000000),
  layout_field("frame_y", "Frame Y", &LayoutItemIntent::frame_y, -1000000),
  layout_field("frame_width", "Frame Width", &LayoutItemIntent::frame_width),
  layout_field("frame_height", "Frame Height", &LayoutItemIntent::frame_height),
  layout_field("content", "Content", &LayoutItemIntent::content, 0, 5,
               "Keep Size|Uniform Fit|Uniform Cover|Resize Frame|Stretch|Fill"),
};

template<class Owner, class Fields, class Visitor>
void visit_layout_fields(Owner& owner, const Fields& fields, std::string_view prefix, Visitor& visit) {
  std::apply([&](const auto&... field) {
    (visit(LayoutChannelInfo{std::string(prefix) + std::string(field.key), std::string(field.label),
                             field.minimum, field.maximum, field.choices}, owner.*field.member), ...);
  }, fields);
}

template<class Settings, class Visitor>
void visit_layout_settings(Settings& s, std::string_view prefix, Visitor&& visit) {
  visit_layout_fields(s, kLayoutSettingsFields, prefix, visit);
  const auto tracks = [&](auto& values, const char* axis, const char* label) {
    for (std::size_t i = 0; i < values.size(); ++i) {
      const auto key = std::string(prefix) + axis + "." + std::to_string(i) + ".";
      const auto name = std::string(label) + " " + std::to_string(i + 1);
      visit(LayoutChannelInfo{key + "size", name + " Size"}, values[i].size);
      visit(LayoutChannelInfo{key + "weight", name + " Weight"}, values[i].weight);
    }
  };
  tracks(s.column_tracks, "column", "Column"); tracks(s.row_tracks, "row", "Row");
  visit_layout_fields(s, kLayoutSettingsTailFields, prefix, visit);
}

template<class Item, class Visitor>
void visit_layout_item(Item& s, Visitor&& visit) {
  visit_layout_fields(s, kLayoutItemFields, "layout_item.", visit);
}

template<class Layout, class Visitor>
void visit_layout(Layout& layout, Visitor&& visit) {
  visit_layout_settings(layout.settings, "layout.", visit);
  for (auto& variant : layout.variants) {
    const auto prefix = "layout.variant." + variant.id + ".";
    visit_layout_fields(variant, kLayoutVariantFields, prefix, visit);
    visit_layout_settings(variant.settings, prefix + "override.", visit);
  }
}

[[nodiscard]] std::string_view layout_choice(std::string_view choices, std::size_t index);
[[nodiscard]] std::vector<LayoutChannelInfo> layout_field_targets();
template<class T>
AnimationValue layout_channel_value(const LayoutChannelInfo& info, const T& value) {
  if constexpr (std::is_enum_v<T>) return std::string(layout_choice(info.choices, static_cast<std::size_t>(value)));
  else return value;
}

struct LayoutProperty final {
  LayoutChannelInfo info;
  AnimationValue value;
  AnimationValue default_value;
};
[[nodiscard]] std::vector<LayoutProperty> layout_properties(const Document&, const Uuid&);
[[nodiscard]] std::optional<AnimationValue> layout_animation_base(const Document&, const Uuid&, std::string_view);
[[nodiscard]] bool valid_layout(const LayoutIntent&);
[[nodiscard]] bool valid_layout_item(const LayoutItemIntent&);
[[nodiscard]] bool is_layout_property(std::string_view) noexcept;
[[nodiscard]] bool apply_layout_animation(Document&, const AnimationSample&);
[[nodiscard]] bool valid_layout_animation_value(const Document&, const Uuid&, std::string_view, const AnimationValue&);

} // namespace vecto::core
