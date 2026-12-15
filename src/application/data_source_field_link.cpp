// Link to Data Source with Fixed Row off (docs/features/data-sources.md 9.1, 9.8): one row per
// clone through a Data Source Field, added by route in one undo step.
#include "vecto/core/data_source_commands.hpp"

#include "vecto/core/data_source_field.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/text_field_targets.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {
namespace {

// Route A (9.1): clone properties an Effector drives, and the Effector channel each maps to.
constexpr std::array<std::pair<std::string_view, std::string_view>, 6> kEffectorChannels{{
    {kTransformPositionX, kEffectorPositionX},
    {kTransformPositionY, kEffectorPositionY},
    {kTransformRotation, kEffectorRotation},
    {kTransformScaleX, kEffectorScaleX},
    {kTransformScaleY, kEffectorScaleY},
    {kNodeOpacity, kEffectorOpacity},
}};

std::optional<std::string_view> effector_channel(std::string_view property) noexcept {
  for (const auto& [object, channel] : kEffectorChannels)
    if (object == property) return channel;
  return std::nullopt;
}

std::optional<Uuid> enclosing_cloner(const Document& document, const Uuid& node) {
  for (auto parent = document.parent_of(node); parent; parent = document.parent_of(*parent))
    if (const auto* generate = document.find_generate_modifier(*parent); generate && clones_child_sources(generate->kind))
      return parent;
  return std::nullopt;
}

// Route B targets: a Text's own targets, an image's Image Source, or a property its owner's Fields list drives.
std::optional<FieldValueType> own_target(const Document& document, const Uuid& owner, std::string_view property) {
  if (document.find_text(owner)) {
    const auto found = std::ranges::find(kTextFieldTargets, property, &TextFieldTarget::property);
    if (found == kTextFieldTargets.end()) return std::nullopt;
    return found->type == TextFieldTargetType::text    ? FieldValueType::text
           : found->type == TextFieldTargetType::color ? FieldValueType::color
                                                       : FieldValueType::scalar;
  }
  // Image Source reads the cell as a file name (6.4); an image's list drives nothing else.
  if (const auto* image = document.raster.find_image(owner); image && !image->splat)
    return property == kImageSource && image_source_target(*image) ? std::optional{FieldValueType::text} : std::nullopt;
  if (!field_layers(document, owner) || document.find_effector(owner)) return std::nullopt;
  return FieldValueType::scalar;
}

FieldAssignment row_layer(const Uuid& field, std::string_view target, FieldValueType type, bool clone_space) {
  FieldAssignment layer;
  layer.field_id = field;
  layer.mode = FieldLayerMode::value;
  layer.blend_mode = FieldBlendMode::replace;
  layer.value_type = type;
  layer.target_properties = {std::string(target)};
  if (clone_space) layer.clone_space = FieldCloneSpace::nearest_clone;
  return layer;
}

}  // namespace

ActionResult DataSourceCommands::link_per_clone(const std::vector<DataLinkRequest>& targets,
                                                const DataLinkSettings& settings, Uuid* created_field) {
  auto candidate = editor_.session_.document;
  if (!candidate.data.find(settings.source)) return {false, "Data Source is missing"};
  if (settings.row_by != DataRowMode::index) return {false, "One row per clone reads rows by index"};
  if (targets.empty()) return {false, "Choose a property to link"};
  const auto* board = candidate.owning_artboard(targets.front().owner);
  if (!board) return {false, "The property is not on an artboard"};
  const auto artboard = board->id;
  // One Field per value type the targets need, at the artboard's top.
  std::vector<std::pair<FieldValueType, Uuid>> fields;
  const auto field_for = [&](FieldValueType type) -> std::optional<Uuid> {
    const auto output = type == FieldValueType::text    ? DataSourceFieldOutput::text
                        : type == FieldValueType::color ? DataSourceFieldOutput::color
                                                        : DataSourceFieldOutput::number;
    for (const auto& [kind, id] : fields)
      if (kind == type) return id;
    const auto id = candidate.create_field(FieldKind::data_source, HierarchyTarget{artboard});
    if (id.empty()) return std::nullopt;
    auto field = *candidate.find_field(id);
    field.data_source.source = settings.source;
    field.data_source.column = settings.column;
    field.data_source.output = output;
    field.data_source.fixed_row = false;
    field.data_source.row_index = std::max(0.0, std::round(settings.row));
    field.data_source.interpolate = settings.interpolate;
    field.data_source.factorize = settings.factorize;
    if (!candidate.replace_field(id, std::move(field))) return std::nullopt;
    fields.emplace_back(type, id);
    return id;
  };
  std::vector<std::pair<Uuid, Uuid>> effectors;  // Cloner, its new Effector
  std::size_t linked{};
  for (const auto& target : targets) {
    if (candidate.effective_lock(target.owner, LockScope::full_branch)) continue;
    const auto cloner = enclosing_cloner(candidate, target.owner);
    const auto channel = effector_channel(target.property);
    const bool text = candidate.find_text(target.owner) != nullptr;
    if (channel && cloner && !text) {
      // Route A: a Plain Effector on the nearest Cloner, neutral until its layer drives the channel.
      auto found = std::ranges::find(effectors, *cloner, &std::pair<Uuid, Uuid>::first);
      if (found == effectors.end()) {
        const auto effector = candidate.create_effector(EffectorKind::plain, HierarchyTarget{artboard, *cloner});
        if (effector.empty()) return {false, "Cannot add an Effector to the Cloner"};
        auto value = *candidate.find_effector(effector);
        value.name = "Data Rows";
        value.channels.position = {};
        if (!candidate.replace_effector(effector, std::move(value)) || !candidate.assign_effector(*cloner, effector))
          return {false, "Cannot assign an Effector to the Cloner"};
        found = effectors.insert(effectors.end(), {*cloner, effector});
      }
      const auto field = field_for(FieldValueType::scalar);
      if (!field) return {false, "Cannot add a Data Source Field"};
      auto layers = *field_layers(candidate, found->second);
      layers.push_back(row_layer(*field, *channel, FieldValueType::scalar, false));
      if (!candidate.set_field_layers(found->second, std::move(layers))) return {false, "Cannot add the Field layer"};
      ++linked;
      continue;
    }
    // Route B: the target's own Fields list, read per copy.
    const auto type = own_target(candidate, target.owner, target.property);
    if (!type) continue;
    const auto field = field_for(*type);
    if (!field) return {false, "Cannot add a Data Source Field"};
    auto layers = *field_layers(candidate, target.owner);
    layers.push_back(row_layer(*field, target.property, *type, true));
    if (!candidate.set_field_layers(target.owner, std::move(layers))) return {false, "Cannot add the Field layer"};
    ++linked;
  }
  if (!linked) return {false, "This property cannot read one row per clone"};
  auto result = editor_.structural_action("Link to Data Source per clone", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
  if (result.ok && created_field && !fields.empty()) *created_field = fields.front().second;
  return result;
}

}  // namespace vecto::core
