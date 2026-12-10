#include "node_graph_fx_rows.hpp"

#include "attribute_tooltips.hpp"
#include "node_graph_fx_row_table.hpp"
#include "node_graph_fx_source_rows.hpp"
#include "node_graph_noise_rows.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/effect_defaults.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"

#include <algorithm>
#include <span>
#include <type_traits>

namespace vecto::ui::windows {
namespace {
using FxSetting = NodeGraphFxSetting;

bool noise_field(std::string_view field) noexcept {
  return field.starts_with("noise.");
}

// The shown form of a field, the same for every kind using it.
const FxSetting* setting_of(std::string_view field) {
  const auto settings = node_graph_fx_settings();
  const auto found = std::ranges::find(settings, field, &FxSetting::field);
  return found == settings.end() ? nullptr : &*found;
}

const FxSetting* setting_of_row(std::string_view row) {
  const auto field = node_graph_fx_field(row);
  return field.empty() ? nullptr : setting_of(field);
}

std::string joined(std::span<const std::string_view> parts) {
  std::string result;
  for (const auto part : parts) {
    if (!result.empty()) result += '|';
    result += part;
  }
  return result;
}

// The setting's value on `effect`, a new FX of its kind (core::default_effect): the row's reset
// value.
std::optional<core::AnimationValue> default_value(const core::EffectEntry& effect, std::string_view field) {
  std::optional<core::AnimationValue> result;
  (void)core::visit_effect_animation_field(effect, field, [&](const auto& member, double, double) {
    using M = std::remove_cvref_t<decltype(member)>;
    if constexpr (std::is_enum_v<M>) result = std::string(core::effect_animation_enum_name(member));
    else if constexpr (std::is_same_v<M, bool>) result = member;
    else if constexpr (std::is_integral_v<M>) result = std::int64_t(member);
    else if constexpr (std::is_same_v<M, core::Color>) result = member;
    else if constexpr (std::is_floating_point_v<M>) result = double(member);
    else if constexpr (std::is_same_v<M, std::string>) result = member;
    return result.has_value();
  });
  return result;
}

core::AnimationValue initial_value(core::AnimationValueType type, const FxSetting& setting) {
  using V = core::AnimationValueType;
  switch (type) {
    case V::integer: return std::int64_t{0};
    case V::boolean: return false;
    case V::color: return core::Color{};
    case V::text: return std::string(setting.values.empty() ? std::string_view{} : setting.values.front());
    default: return 0.0;
  }
}

// "Group/Subgroup" as {"Group", "Subgroup"}, and back up to `count` parts.
std::vector<std::string> section_parts(std::string_view section) {
  std::vector<std::string> parts;
  std::size_t begin = 0;
  while (true) {
    const auto end = section.find('/', begin);
    parts.emplace_back(section.substr(begin, end == std::string_view::npos ? std::string_view::npos : end - begin));
    if (end == std::string_view::npos) return parts;
    begin = end + 1;
  }
}

std::string section_path(const std::vector<std::string>& parts, std::size_t count) {
  std::string path;
  for (std::size_t i = 0; i < count && i < parts.size(); ++i) {
    if (i) path += '/';
    path += parts[i];
  }
  return path;
}

// The rows of the FX's noise block: the Noise node's settings for the member's current family.
void append_noise_rows(std::vector<NodeGraphFxRow>& rows, const core::EffectEntry& member,
                       const core::EffectEntry& fresh, const std::vector<core::GraphTagProperty>& properties,
                       const std::vector<std::string>& driven) {
  const auto* noise = node_graph_fx_noise(member);
  if (!noise) return;
  const auto prefix = core::effect_animation_property(member.id, "");
  for (auto& setting : node_graph_noise_settings(*noise)) {
    const auto field = setting.spec.id;
    const auto found = std::ranges::find(properties, prefix + field, &core::GraphTagProperty::id);
    if (found == properties.end()) continue;
    NodeGraphFxRow row;
    row.section = std::move(setting.group);
    row.spec = std::move(setting.spec);
    row.spec.id = std::string(kNodeGraphFxRowPrefix) + field;
    row.driven = std::ranges::find(driven, field) != driven.end();
    // Reset restores this FX's own noise default, which can differ from a Noise node's.
    if (const auto initial = default_value(fresh, field); initial && initial->index() == row.spec.initial.index())
      row.spec.initial = node_graph_fx_display(row.spec.id, *initial);
    rows.push_back(std::move(row));
  }
}
}  // namespace

std::vector<NodeGraphFxRow> node_graph_fx_rows(const core::Document& document, const core::Uuid& owner,
                                               const core::EffectEntry& member, const std::vector<std::string>& driven) {
  // The FX's animated properties: which fields this member carries, their types and ranges.
  const auto properties = core::graph_effect_properties(document, owner, member);
  const auto prefix = core::effect_animation_property(member.id, "");
  // Reset values: a new FX of this kind, as creation makes it.
  const auto fresh = core::default_effect(member.type);
  std::vector<NodeGraphFxRow> rows;
  for (const auto& setting : node_graph_fx_settings()) {
    if (setting.type != member.type || (setting.shown && !setting.shown(member, setting.field))) continue;
    if (setting.field == kNodeGraphFxNoiseBlock) {
      append_noise_rows(rows, member, fresh, properties, driven);
      continue;
    }
    // An object source is not an animated property: its row reads the FX's own reference.
    if (setting.source) {
      rows.push_back(node_graph_fx_source_row(document, owner, member, setting));
      continue;
    }
    const auto found = std::ranges::find(properties, prefix + std::string(setting.field), &core::GraphTagProperty::id);
    if (found == properties.end()) continue;
    NodeGraphFxRow row;
    row.section = std::string(setting.section);
    row.spec.id = std::string(kNodeGraphFxRowPrefix) + std::string(setting.field);
    row.spec.label = std::string(setting.label);
    // A value wire drives this setting: the card shows its socket in the row's place.
    row.driven = std::ranges::find(driven, setting.field) != driven.end();
    // Reset restores the FX's own default, shown in display units.
    const auto initial = default_value(fresh, setting.field);
    row.spec.initial = initial && initial->index() == initial_value(found->type, setting).index()
        ? node_graph_fx_display(row.spec.id, *initial) : initial_value(found->type, setting);
    row.spec.choices = joined(setting.values);
    // Each kind names its own modes (Exponential Glow's Solid is "Two Colors").
    row.spec.choice_labels = joined(setting.labels);
    row.spec.minimum = found->minimum * setting.scale;
    row.spec.maximum = found->maximum * setting.scale;
    row.spec.step = setting.step;
    rows.push_back(std::move(row));
  }
  return rows;
}

std::vector<NodeGraphNoiseRow> node_graph_fx_card_rows(const std::vector<NodeGraphFxRow>& rows,
                                                       const NodeGraphPropertyView& view) {
  // Sections nest by "/" ("Group/Subgroup"). `open` holds the headers above the current
  // section: their paths, and whether their rows show (the header is shown and expanded).
  struct Header final {
    std::string path;
    bool open{};
  };
  std::vector<NodeGraphNoiseRow> result;
  std::vector<Header> open;
  std::string section;
  std::size_t index = 0;
  for (const auto& row : rows) {
    if (result.empty() || row.section != section) {
      section = row.section;
      const auto parts = section_parts(section);
      // Keep the headers this section shares with the previous one; add the rest.
      std::size_t kept = 0;
      while (kept < open.size() && kept < parts.size() && open[kept].path == section_path(parts, kept + 1)) ++kept;
      open.resize(kept);
      for (std::size_t depth = kept; depth < parts.size(); ++depth) {
        const auto key = "fx:" + std::to_string(index++) + ":" + section_path(parts, depth + 1);
        NodeGraphNoiseRow header{NodeGraphNoiseRow::Kind::group,
                                 {std::string(kNodeGraphNoiseGroupPrefix) + key, parts[depth], {}}};
        header.group = depth == 0 ? std::string{} : open.back().path;
        header.depth = int(depth);
        header.shown = open.empty() || open.back().open;
        header.expanded = node_graph_noise_group_expanded(view, key);
        open.push_back({section_path(parts, depth + 1), header.shown && header.expanded});
        result.push_back(std::move(header));
      }
    }
    NodeGraphNoiseRow field{NodeGraphNoiseRow::Kind::field, row.spec};
    field.port = row.port;
    field.group = section;
    field.depth = int(open.size());
    field.shown = open.empty() || open.back().open;
    result.push_back(std::move(field));
  }
  return result;
}

bool node_graph_fx_same_rows(const std::vector<NodeGraphFxRow>& a, const std::vector<NodeGraphFxRow>& b) {
  return std::ranges::equal(a, b, [](const NodeGraphFxRow& x, const NodeGraphFxRow& y) {
    return x.section == y.section && x.spec.id == y.spec.id && x.spec.label == y.spec.label &&
           x.spec.choices == y.spec.choices && x.spec.choice_labels == y.spec.choice_labels &&
           x.spec.minimum == y.spec.minimum && x.spec.maximum == y.spec.maximum &&
           x.spec.initial.index() == y.spec.initial.index() && x.port == y.port && x.driven == y.driven &&
           x.source == y.source && x.source_value == y.source_value && x.source_name == y.source_name &&
           x.source_resolved == y.source_resolved;
  });
}

bool node_graph_fx_card_row(std::string_view row) noexcept {
  return row.starts_with(kNodeGraphFxRowPrefix) || row.starts_with(kNodeGraphFxSectionPrefix);
}

std::string_view node_graph_fx_field(std::string_view row) noexcept {
  return row.starts_with(kNodeGraphFxRowPrefix) ? row.substr(kNodeGraphFxRowPrefix.size()) : std::string_view{};
}

QString node_graph_fx_help(std::string_view row) {
  if (row.starts_with(kNodeGraphFxSectionPrefix)) return attribute_tooltip(QStringLiteral("NodeGraphFxSection"));
  const auto field = node_graph_fx_field(row);
  if (field.empty()) return {};
  if (const auto* setting = setting_of(field); setting && !setting->help.empty())
    return attribute_tooltip(QString::fromUtf8(setting->help.data(), qsizetype(setting->help.size())));
  return attribute_tooltip(QStringLiteral("effect.item.") + QString::fromUtf8(field.data(), qsizetype(field.size())));
}

std::optional<QStringList> node_graph_fx_choice_labels(std::string_view row) {
  if (noise_field(node_graph_fx_field(row))) return node_graph_noise_choice_labels(node_graph_fx_field(row));
  return std::nullopt;
}

QString node_graph_fx_suffix(std::string_view row) {
  const auto* setting = setting_of_row(row);
  return setting ? QString::fromUtf8(setting->suffix.data(), qsizetype(setting->suffix.size())) : QString{};
}

int node_graph_fx_decimals(std::string_view row, int fallback) {
  // Scale, the reciprocal of a small frequency, needs more places.
  if (node_graph_noise_reciprocal(node_graph_fx_field(row))) return 6;
  const auto* setting = setting_of_row(row);
  return setting ? setting->decimals : fallback;
}

core::AnimationValue node_graph_fx_display(std::string_view row, core::AnimationValue value) {
  if (noise_field(node_graph_fx_field(row))) return node_graph_noise_display(node_graph_fx_field(row), std::move(value));
  const auto* setting = setting_of_row(row);
  if (auto* number = std::get_if<double>(&value); number && setting) *number *= setting->scale;
  return value;
}

core::AnimationValue node_graph_fx_canonical(std::string_view row, core::AnimationValue value) {
  if (noise_field(node_graph_fx_field(row))) return node_graph_noise_canonical(node_graph_fx_field(row), std::move(value));
  const auto* setting = setting_of_row(row);
  if (auto* number = std::get_if<double>(&value); number && setting && setting->scale != 0) *number /= setting->scale;
  return value;
}
}  // namespace vecto::ui::windows
