#include "vecto/application/setup_interface.hpp"
#include "vecto/core/image_intent.hpp"
#include "setup_mapping.hpp"

#include "vecto/core/color.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_presets.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/property_address_remap.hpp"
#include "vecto/core/property_link.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <istream>
#include <ostream>
#include <stdexcept>
#include <unordered_set>

namespace vecto::application {
namespace {
std::optional<core::CustomPropertyType> widget_type(core::AnimationValueType type) {
  switch (type) {
    case core::AnimationValueType::number: return core::CustomPropertyType::number;
    case core::AnimationValueType::boolean: return core::CustomPropertyType::boolean;
    case core::AnimationValueType::color: return core::CustomPropertyType::color;
    default: return std::nullopt;
  }
}
bool linked(const core::Document& document, const core::AnimationPropertyAddress& target) {
  const auto* object = document.object_of(target.owner);
  return object && std::ranges::any_of(object->node_graphs, [&](const core::NodeGraphTag& tag) {
    const auto link = core::property_link(document, target.owner, tag);
    return link && link->target == target.property;
  });
}
void write_value(std::ostream& out, const core::AnimationValue& value) {
  if (const auto* number = std::get_if<double>(&value)) out << *number;
  else if (const auto* flag = std::get_if<bool>(&value)) out << int(*flag);
  else if (const auto* text = std::get_if<std::string>(&value)) out << std::quoted(*text);
  else if (const auto* color = std::get_if<core::Color>(&value)) out << std::quoted(core::color_serialized(*color));
  else out << 0;
}
core::AnimationValue read_value(std::istream& in, core::CustomPropertyType type) {
  switch (type) {
    case core::CustomPropertyType::number: { double v{}; if (in >> v) return v; break; }
    case core::CustomPropertyType::boolean: { int v{}; if (in >> v) return v != 0; break; }
    case core::CustomPropertyType::choice:
    case core::CustomPropertyType::path: { std::string v; if (in >> std::quoted(v)) return v; break; }
    case core::CustomPropertyType::color: {
      std::string v;
      if (in >> std::quoted(v)) if (const auto color = core::parse_color_serialized(v)) return *color;
      break;
    }
  }
  throw std::runtime_error("Invalid setup preset interface");
}
}  // namespace

std::optional<std::string> setup_target_refusal(const core::Document& document, const core::AnimationPropertyAddress& target) {
  const auto spec = core::property_link_target(document, target.owner, target.property);
  if (!spec || !widget_type(spec->type)) return "This property cannot be driven by a widget yet";
  if (linked(document, target)) return "Already driven by a Link";
  const auto writers = core::graphs_writing_property(document, target.owner, target.property);
  if (!writers.empty()) {
    const auto* graph = core::node_graph(document, writers.front());
    return graph ? "Already driven by node graph '" + graph->name + "'" : "Already driven by a node graph";
  }
  if (const auto* constraints = document.object_constraints.find(target.owner)) {
    for (const auto& tag : constraints->tags) {
      const auto channels = core::constraint_written_channels(tag);
      if ((target.property == "transform.position.x" && channels.position_x) ||
          (target.property == "transform.position.y" && channels.position_y) ||
          (target.property == "transform.rotation" && channels.rotation) ||
          (target.property == "transform.scale.x" && channels.scale_x) ||
          (target.property == "transform.scale.y" && channels.scale_y))
        return "Already driven by constraint '" + tag.name + "'";
    }
  }
  return std::nullopt;
}

std::optional<SetupWidget> make_setup_widget(const core::Document& document, const core::AnimationPropertyAddress& target,
                                             std::string label) {
  if (setup_target_refusal(document, target)) return std::nullopt;
  const auto spec = core::property_link_target(document, target.owner, target.property);
  auto property = core::make_custom_property(*widget_type(spec->type), std::move(label));
  if (property.type == core::CustomPropertyType::number) {
    property.minimum = spec->minimum;
    property.maximum = spec->maximum;
    if (const auto id = core::custom_property_id(target.property))
      if (const auto* source = document.custom_properties.find(target.owner, *id)) {
        property.minimum = source->minimum;
        property.maximum = source->maximum;
        property.clamp_min = source->clamp_min;
        property.clamp_max = source->clamp_max;
      }
  }
  if (const auto current = core::graph_property_value(document, target.owner, *spec)) {
    if (const auto* number = std::get_if<double>(&*current); number && std::isfinite(*number))
      property.value = *core::custom_property_value(property, *number);
    else if (const auto* flag = std::get_if<bool>(&*current)) property.value = *flag;
    else if (const auto* color = std::get_if<core::Color>(&*current)) property.value = *color;
    if (core::custom_property_value(property, property.value)) property.neutral = property.value;
  }
  return SetupWidget{std::move(property), {target}};
}

void validate_setup_interface(const core::Document& document, const SetupInterface& controls) {
  if (controls.widgets.size() > kSetupWidgetLimit || controls.groups.size() > kSetupWidgetLimit)
    throw std::invalid_argument("A setup preset interface holds at most 256 widgets and groups");
  std::vector<core::CustomProperty> properties;
  std::unordered_set<std::string> targets;
  for (const auto& widget : controls.widgets) {
    properties.push_back(widget.property);
    if (widget.property.type == core::CustomPropertyType::path) {
      if (!widget.targets.empty() || widget.property.media_targets.empty())
        throw std::invalid_argument("A Path control must name media sources, not animated properties");
      for (const auto& id : widget.property.media_targets) {
        const auto* image = document.raster.find_image(id);
        if (!image || !core::valid_custom_path_source(*image))
          throw std::invalid_argument("A Path control target must be an image, video or audio source");
        if (!targets.insert(id.text() + ":media.source").second)
          throw std::invalid_argument("A media source can be bound to only one Path control");
      }
    }
    if (widget.mappings.size() > widget.targets.size()) throw std::invalid_argument("Mapping has no target");
    for (std::size_t index = 0; index < widget.targets.size(); ++index) {
      const auto& target = widget.targets[index];
      if (!targets.insert(target.owner.text() + ':' + target.property).second)
        throw std::invalid_argument("'" + widget.property.name + "' drives a property another widget already drives");
      if (const auto refusal = setup_target_refusal(document, target))
        throw std::invalid_argument("'" + widget.property.name + "': " + *refusal);
      const auto spec = core::property_link_target(document, target.owner, target.property);
      validate_setup_mapping(widget, index, spec->type);
      if ((index >= widget.mappings.size() || widget.mappings[index].mode == SetupMappingMode::direct) && widget_type(spec->type) != widget.property.type)
        throw std::invalid_argument("'" + widget.property.name + "' does not match the type of the property it drives");
    }
  }
  if (!core::valid_custom_property_layout(properties, controls.groups))
    throw std::invalid_argument("Interface layout needs unique controls/groups and contiguous rows of at most two controls");
  std::unordered_set<core::Uuid> ids, groups;
  std::unordered_set<std::string> names;
  for (const auto& group : controls.groups)
    if (group.id.empty() || group.title.empty() || !groups.insert(group.id).second)
      throw std::invalid_argument("Interface groups need unique titles");
  for (const auto& property : properties) {
    if (!core::valid_custom_property(property))
      throw std::invalid_argument("'" + property.name + "' has an invalid label, range or default");
    if (!ids.insert(property.id).second || !names.insert(property.name).second)
      throw std::invalid_argument("Interface widget labels must be unique ('" + property.name + "')");
    if (property.group && !groups.contains(*property.group))
      throw std::invalid_argument("'" + property.name + "' names a missing group");
  }
}

SetupInterface remap_setup_interface(SetupInterface controls, const std::unordered_map<std::string, core::Uuid>& ids) {
  for (auto& widget : controls.widgets) {
    for (auto& target : widget.property.media_targets) {
      const auto found = ids.find(target.text());
      if (found == ids.end()) throw std::invalid_argument("Include every Path media source in the preset");
      target = found->second;
    }
    for (std::size_t i = widget.targets.size(); i-- > 0;) if (!ids.contains(widget.targets[i].owner.text())) {
      widget.targets.erase(widget.targets.begin() + static_cast<std::ptrdiff_t>(i));
      if (i < widget.mappings.size()) widget.mappings.erase(widget.mappings.begin() + static_cast<std::ptrdiff_t>(i));
    }
    for (auto& target : widget.targets) {
      target.owner = ids.at(target.owner.text());
      target.property = core::remap_property_address(std::move(target.property), ids);
    }
    for (std::size_t i = widget.targets.size(); i-- > 0;) {
      const auto previous = std::find(widget.targets.begin(), widget.targets.begin() + static_cast<std::ptrdiff_t>(i), widget.targets[i]);
      if (previous == widget.targets.begin() + static_cast<std::ptrdiff_t>(i)) continue;
      const auto index = static_cast<std::size_t>(previous - widget.targets.begin());
      const auto mapping = i < widget.mappings.size() ? widget.mappings[i] : SetupMapping{};
      const auto earlier = index < widget.mappings.size() ? widget.mappings[index] : SetupMapping{};
      if (mapping != earlier) throw std::invalid_argument("Replacement inputs merge targets with different mappings");
      widget.targets.erase(widget.targets.begin() + static_cast<std::ptrdiff_t>(i));
      if (i < widget.mappings.size()) widget.mappings.erase(widget.mappings.begin() + static_cast<std::ptrdiff_t>(i));
    }
  }
  return controls;
}

void discard_setup_target_animation(core::Document& document, const SetupInterface& controls) {
  std::vector<core::AnimationPropertyAddress> addresses;
  for (const auto& widget : controls.widgets)
    for (const auto& target : widget.targets)
      addresses.push_back({core::graph_property_owner(document, target.owner, target.property), target.property});
  if (addresses.empty()) return;
  std::erase_if(document.mutable_animation_tracks(), [&](const core::AnimationTrack& track) {
    return std::ranges::any_of(addresses, [&](const core::AnimationPropertyAddress& address) {
      return track.owner == address.owner && track.property == address.property;
    });
  });
}

std::string attach_setup_interface(core::Document& document, const core::Uuid& group, const SetupInterface& controls) {
  if (controls.empty()) return {};
  std::vector<core::CustomProperty> properties;
  for (const auto& widget : controls.widgets) {
    properties.push_back(widget.property);
    properties.back().asset_interface = true;
    if (widget.property.type == core::CustomPropertyType::path) {
      std::optional<std::string> locator;
      bool mixed{};
      for (const auto& target : widget.property.media_targets) {
        const auto* media = document.raster.find_image(target);
        if (!media || !core::valid_custom_path_source(*media)) return "A preset Path source is missing or unsupported";
        if (!locator) locator = media->locator;
        else mixed |= *locator != media->locator;
      }
      if (!locator) return "A preset Path control needs a media source";
      properties.back().value = mixed ? std::string{} : *locator;
      properties.back().neutral = *locator;
    }
  }
  auto groups = controls.groups;
  for (auto& item : groups) item.asset_interface = true;
  if (const auto* existing = document.custom_properties.of(group)) {
    properties.insert(properties.begin(), existing->properties.begin(), existing->properties.end());
    groups.insert(groups.begin(), existing->groups.begin(), existing->groups.end());
  }
  if (!document.custom_properties.set(group, std::move(properties), std::move(groups)))
    return "The preset interface could not be added to its group";
  for (const auto& widget : controls.widgets) {
    const auto source = core::custom_property_address(widget.property);
    if (widget.property.type == core::CustomPropertyType::path) continue;
    for (std::size_t index = 0; index < widget.targets.size(); ++index) {
      const auto& target = widget.targets[index];
      const auto mapping = index < widget.mappings.size() ? widget.mappings[index] : SetupMapping{};
      auto tag = core::make_property_link(document, target.owner, target.property);
      auto link = tag ? core::property_link(document, target.owner, *tag) : std::nullopt;
      if (!link) return "'" + widget.property.name + "' cannot drive its property";
      if (mapping.mode != SetupMappingMode::per_option) link->source = group;
      link->source_property = source;
      const auto* object = document.object_of(target.owner);
      if (!object || !core::build_property_link(document, target.owner, *link, *tag))
        return "'" + widget.property.name + "' cannot drive its property";
      apply_setup_mapping(document, *tag, link->curve, link->read, group, widget, mapping);
      auto graphs = object->node_graphs;
      graphs.push_back(std::move(*tag));
      if (!document.replace_node_graphs(target.owner, std::move(graphs)))
        return "'" + widget.property.name + "' drives a locked object";
    }
  }
  return {};
}

void write_setup_interface(std::ostream& out, const SetupInterface& controls) {
  out << controls.groups.size() << ' ' << controls.widgets.size() << '\n' << std::setprecision(17);
  for (const auto& group : controls.groups) {
    out << std::quoted(group.id.text()) << ' ' << std::quoted(group.title) << ' ' << int(group.collapsed) << ' ' << int(group.asset_interface)
        << ' ' << int(group.show_any) << ' ' << group.show_when.size();
    for (const auto& condition : group.show_when) {
      out << ' ' << std::quoted(condition.control.text()) << ' ' << int(condition.comparison) << ' ';
      const int type = std::holds_alternative<double>(condition.value) ? 0 : std::holds_alternative<bool>(condition.value) ? 1 : 2;
      out << type << ' '; write_value(out, condition.value);
    }
    out << '\n';
  }
  for (const auto& widget : controls.widgets) {
    const auto& p = widget.property;
    out << std::quoted(p.id.text()) << ' ' << std::quoted(p.name) << ' ' << core::custom_property_type_name(p.type) << ' '
        << std::quoted(p.group ? p.group->text() : std::string{}) << ' ' << std::quoted(p.description) << ' '
        << int(p.asset_interface) << ' ' << std::quoted(p.row ? p.row->text() : std::string{}) << ' ';
    write_value(out, p.value);
    out << ' ';
    write_value(out, p.neutral);
    out << ' ' << p.minimum << ' ' << p.maximum << ' ' << p.step << ' ' << p.decimals << ' '
        << int(p.clamp_min) << ' ' << int(p.clamp_max) << ' ' << p.options.size();
    for (const auto& option : p.options) out << ' ' << std::quoted(option);
    out << ' ' << p.media_targets.size();
    for (const auto& target : p.media_targets) out << ' ' << std::quoted(target.text());
    out << ' ' << widget.targets.size();
    for (const auto& target : widget.targets) {
      out << ' ' << std::quoted(target.owner.text()) << ' ' << std::quoted(target.property);
    }
    out << ' ' << widget.mappings.size();
    for (const auto& mapping : widget.mappings) write_setup_mapping(out, mapping);
    out << '\n';
  }
}

SetupInterface read_setup_interface(std::istream& in) {
  const auto fail = [] { return std::runtime_error("Invalid setup preset interface"); };
  SetupInterface controls;
  std::size_t groups{}, widgets{};
  if (!(in >> groups >> widgets) || groups > kSetupWidgetLimit || widgets > kSetupWidgetLimit) throw fail();
  for (std::size_t i = 0; i < groups; ++i) {
    std::string id, title;
    int collapsed{}, asset{};
    if (!(in >> std::quoted(id) >> std::quoted(title) >> collapsed >> asset) || !core::is_uuid_v7(id) ||
        (collapsed != 0 && collapsed != 1) || (asset != 0 && asset != 1)) throw fail();
    controls.groups.push_back({core::Uuid{id}, title, collapsed != 0, asset != 0});
    int any{}; std::size_t count{};
    if (!(in >> any >> count) || (any != 0 && any != 1) || count > kSetupWidgetLimit) throw fail();
    controls.groups.back().show_any = any != 0;
    for (std::size_t c = 0; c < count; ++c) {
      std::string control; int comparison{}, type{};
      if (!(in >> std::quoted(control) >> comparison >> type) || !core::is_uuid_v7(control) || comparison < 0 || comparison > 5 || type < 0 || type > 2) throw fail();
      const auto value = read_value(in, type == 0 ? core::CustomPropertyType::number : type == 1 ? core::CustomPropertyType::boolean : core::CustomPropertyType::choice);
      controls.groups.back().show_when.push_back({core::Uuid{control}, static_cast<core::CustomPropertyComparison>(comparison), value});
    }
  }
  for (std::size_t i = 0; i < widgets; ++i) {
    SetupWidget widget;
    auto& p = widget.property;
    std::string id, type, group, row;
    int asset{};
    if (!(in >> std::quoted(id) >> std::quoted(p.name) >> type >> std::quoted(group) >> std::quoted(p.description)
          >> asset >> std::quoted(row)) ||
        !core::is_uuid_v7(id) || (asset != 0 && asset != 1))
      throw fail();
    const auto parsed = core::parse_custom_property_type(type);
    if (!parsed || (!group.empty() && !core::is_uuid_v7(group))) throw fail();
    if (!row.empty() && !core::is_uuid_v7(row)) throw fail();
    p.asset_interface = asset != 0;
    if (!row.empty()) p.row = core::Uuid{row};
    p.id = core::Uuid{id};
    p.type = *parsed;
    if (!group.empty()) p.group = core::Uuid{group};
    p.value = read_value(in, p.type);
    p.neutral = read_value(in, p.type);
    std::size_t options{}, targets{};
    int clamp_min{}, clamp_max{};
    if (!(in >> p.minimum >> p.maximum >> p.step >> p.decimals >> clamp_min >> clamp_max >> options) ||
        (clamp_min != 0 && clamp_min != 1) || (clamp_max != 0 && clamp_max != 1) || options > 256) throw fail();
    p.clamp_min = clamp_min != 0;
    p.clamp_max = clamp_max != 0;
    for (std::size_t o = 0; o < options; ++o)
      if (!(in >> std::quoted(p.options.emplace_back()))) throw fail();
    std::size_t media_targets{};
    if (!(in >> media_targets) || media_targets > kSetupWidgetLimit) throw fail();
    for (std::size_t m = 0; m < media_targets; ++m) {
      std::string target;
      if (!(in >> std::quoted(target)) || !core::is_uuid_v7(target)) throw fail();
      p.media_targets.emplace_back(std::move(target));
    }
    if (!(in >> targets) || targets > kSetupWidgetLimit) throw fail();
    for (std::size_t t = 0; t < targets; ++t) {
      std::string owner, property;
      if (!(in >> std::quoted(owner) >> std::quoted(property)) || !core::is_uuid_v7(owner) || property.empty()) throw fail();
      widget.targets.push_back({core::Uuid{owner}, property});
    }
    std::size_t mappings{};
    if (!(in >> mappings) || mappings > targets) throw fail();
    for (std::size_t m = 0; m < mappings; ++m) widget.mappings.push_back(read_setup_mapping(in));
    if (!core::valid_custom_property(p)) throw fail();
    controls.widgets.push_back(std::move(widget));
  }
  std::vector<core::CustomProperty> properties;
  for (const auto& widget : controls.widgets) {
    properties.push_back(widget.property);
    for (std::size_t i = 0; i < widget.mappings.size(); ++i)
      try { validate_setup_mapping(widget, i, core::AnimationValueType::number); }
      catch (const std::invalid_argument&) { throw fail(); }
  }
  if (!core::valid_custom_property_layout(properties, controls.groups)) throw fail();
  return controls;
}
}  // namespace vecto::application
