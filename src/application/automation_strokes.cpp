#include "vecto/core/automation_strokes.hpp"
#include "vecto/core/brush_library.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/stroke_animation.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <type_traits>
#include <unordered_map>

// API-012: the built-in brush catalog, brush specs and a side-effect free describe of pressure
// profiles and Stroke brush settings (docs/slices/API-012-strokes.md). Edits are in
// automation_stroke_edits.cpp.
namespace vecto::core {
namespace {
#define STROKE_FIELD(MEMBER, LOW, HIGH) std::string_view{#MEMBER},
constexpr std::array kStrokeFields{
#include "vecto/core/stroke_animation_fields.inc"
};
#undef STROKE_FIELD
constexpr bool brush_field(std::string_view name) {
  return name.starts_with("brush_") || name == "stroke_width" || name == "stroke_pressure_influence";
}
constexpr auto kBrushFields = [] {
  std::array<std::string_view, kStrokeFields.size()> fields{};
  std::size_t count{};
  for (const auto name : kStrokeFields)
    if (brush_field(name)) fields[count++] = name;
  return std::pair{fields, count};
}();

// Writes one override through the shared typed Stroke binding (ranges, mode names, Booleans).
bool assign(AppearanceEntry& entry, std::string_view field, const AnimationValue& value) {
  return visit_stroke_animation_field(entry, field, [&](auto& member, double low, double high) {
    using T = std::remove_cvref_t<decltype(member)>;
    if constexpr (std::is_enum_v<T>) {
      const auto* text = std::get_if<std::string>(&value);
      const auto mode = text ? stroke_animation_mode<T>(*text) : std::nullopt;
      if (!mode) return false;
      member = *mode;
      return true;
    } else if constexpr (std::is_same_v<T, bool>) {
      const auto* flag = std::get_if<bool>(&value);
      if (!flag) return false;
      member = *flag;
      return true;
    } else if constexpr (std::is_floating_point_v<T>) {
      const auto* number = std::get_if<double>(&value);
      if (!number || !std::isfinite(*number) || *number < low || *number > high) return false;
      member = static_cast<T>(*number);
      return true;
    } else {
      return false;
    }
  });
}
std::optional<AnimationValue> read(const AppearanceEntry& entry, std::string_view field) {
  std::optional<AnimationValue> result;
  (void)visit_stroke_animation_field(entry, field, [&](const auto& member, double, double) {
    using T = std::remove_cvref_t<decltype(member)>;
    if constexpr (std::is_enum_v<T>) result = std::string(stroke_animation_mode_name(member));
    else if constexpr (std::is_same_v<T, bool>) result = member;
    else if constexpr (std::is_floating_point_v<T>) result = static_cast<double>(member);
    return result.has_value();
  });
  return result;
}
}  // namespace

std::span<const std::string_view> stroke_brush_fields() noexcept {
  return {kBrushFields.first.data(), kBrushFields.second};
}

std::optional<LifecycleRefusal> stroke_brush(const StrokeBrushSpec& spec, AppearanceEntry& brush) {
  if (spec.settings.size() > kStrokeSettings)
    return LifecycleRefusal{"limit_exceeded", "At most 32 brush setting overrides"};
  const auto presets = builtin_brush_presets();
  const auto preset = std::ranges::find(presets, spec.preset, &BrushPreset::name);
  if (preset == presets.end()) return LifecycleRefusal{"unknown_brush", "No built-in brush is named " + spec.preset};
  brush = preset->stroke;
  if (spec.width && !assign(brush, "stroke_width", *spec.width))
    return LifecycleRefusal{"invalid_request", "width must be a finite nonnegative number"};
  const auto fields = stroke_brush_fields();
  for (const auto& [name, value] : spec.settings) {
    if (std::ranges::find(fields, std::string_view(name)) == fields.end())
      return LifecycleRefusal{"invalid_request", "Unknown brush setting " + name};
    if (!assign(brush, name, value)) return LifecycleRefusal{"invalid_request", "Invalid value for brush setting " + name};
  }
  if (brush.kind != AppearanceEntryKind::stroke || !valid_appearance_entry(brush))
    return LifecycleRefusal{"invalid_request", "The brush settings are not a valid Stroke"};
  return std::nullopt;
}

std::vector<StrokeCatalogEntry> AutomationCommands::stroke_catalog() {
  std::vector<StrokeCatalogEntry> result;
  for (const auto& preset : builtin_brush_presets())
    result.push_back({preset.name, preset.category, std::string(stroke_animation_mode_name(preset.stroke.brush_family)),
                      preset.stroke.stroke_width});
  return result;
}

StrokeDescribeResult AutomationCommands::describe_strokes(std::span<const std::string> targets) const {
  StrokeDescribeResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result; }
  if (targets.empty() || targets.size() > kStrokeTargets) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Name 1 to 16 targets"};
    return result;
  }
  const auto& document = session.document;
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  std::vector<Uuid> ids;
  for (const auto& text : targets) {
    const auto found = nodes.find(text);
    if (found == nodes.end()) result.refused.push_back({text, {}, "not_found"});
    else if (std::ranges::find(ids, found->second) != ids.end()) result.refused.push_back({text, {}, "duplicate"});
    else ids.push_back(found->second);
  }
  if (!result.refused.empty()) {
    result.refusal = LifecycleRefusal{"refused_targets", "Unknown targets; nothing was described"};
    return result;
  }
  for (const auto& id : ids) {
    StrokeDescription entry;
    entry.id = id;
    if (const auto* path = document.find_path(id)) {
      entry.curve = true;
      entry.pressure_count = path->pressure_profile.size();
      const auto shown = std::min(path->pressure_profile.size(), kStrokeDescribedKnots);
      entry.pressure.assign(path->pressure_profile.begin(), path->pressure_profile.begin() + static_cast<std::ptrdiff_t>(shown));
    }
    if (const auto* entries = document.appearance.appearance_entries({AppearanceOwnerKind::base, id}))
      for (const auto& stroke : *entries) {
        if (stroke.kind != AppearanceEntryKind::stroke) continue;
        StrokeEntryDescription item{stroke.id, stroke.enabled, {}};
        for (const auto field : stroke_brush_fields())
          if (auto value = read(stroke, field)) item.settings.emplace_back(std::string(field), std::move(*value));
        entry.strokes.push_back(std::move(item));
      }
    result.targets.push_back(std::move(entry));
  }
  return result;
}

}  // namespace vecto::core
