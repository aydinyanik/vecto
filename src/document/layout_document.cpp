#include "vecto/core/layout.hpp"
#include "vecto/core/layout_channels.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>
#include <charconv>
#include <unordered_set>

namespace vecto::core {

#include "layout_track_properties.inc"

std::vector<LayoutChannelInfo> layout_field_targets() {
  std::vector<LayoutChannelInfo> result;
  const auto numeric = [&](const LayoutChannelInfo& info, const auto& value) {
    if constexpr (std::is_same_v<std::decay_t<decltype(value)>, double>)
      if (!info.property.starts_with("layout_item.frame_")) result.push_back(info);
  };
  const LayoutSettings settings;
  const LayoutItemIntent item;
  visit_layout_settings(settings, "layout.", numeric);
  visit_layout_item(item, numeric);
  for (const auto* axis : {"column", "row"}) for (const auto* member : {"size", "weight"})
    result.push_back({std::string("layout.") + axis + "." + member,
        std::string(axis == std::string_view("row") ? "Row " : "Column ") +
        (member == std::string_view("size") ? "Sizes" : "Weights")});
  return result;
}

std::string_view layout_choice(std::string_view choices, std::size_t index) {
  while (index--) {
    const auto split = choices.find('|');
    if (split == choices.npos) return {};
    choices.remove_prefix(split + 1);
  }
  return choices.substr(0, choices.find('|'));
}

bool is_layout_property(std::string_view property) noexcept {
  return property.starts_with("layout.") || property.starts_with("layout_item.");
}

const LayoutIntent* layout_of(const Document& doc, const Uuid& id) noexcept {
  const auto* group = doc.find_group(id);
  return group && group->layout ? &*group->layout : nullptr;
}
LayoutIntent* mutable_layout_of(Document& doc, const Uuid& id) {
  auto* group = doc.mutable_find<GroupIntent>(id);
  return group && group->layout ? &*group->layout : nullptr;
}

bool layout_managed(const Document& doc, const Uuid& id) noexcept {
  const auto* object = doc.object_of(id);
  return object && !doc.find_field(id) && object->parent && layout_of(doc, *object->parent) &&
      doc.enabled_of(*object->parent).value_or(false) && object->layout_item.managed;
}

namespace {
template<class T>
bool assign(const LayoutChannelInfo& info, T& target, const AnimationValue& value) {
  if constexpr (std::is_enum_v<T>) {
    const auto* text = std::get_if<std::string>(&value);
    if (!text) return false;
    for (std::size_t i = 0; i <= static_cast<std::size_t>(info.maximum); ++i)
      if (*text == layout_choice(info.choices, i)) { target = static_cast<T>(i); return true; }
    return false;
  } else {
    const auto* typed = std::get_if<T>(&value);
    if (!typed) return false;
    if constexpr (!std::is_same_v<T, bool>)
      if (!std::isfinite(static_cast<double>(*typed)) || *typed < info.minimum || *typed > info.maximum) return false;
    target = *typed;
    return true;
  }
}
template<class T>
bool valid_channel(const LayoutChannelInfo& info, const T& value) {
  T copy = value;
  return assign(info, copy, layout_channel_value(info, value));
}
} // namespace

// Same rules as valid_channel without building each channel's property and label
// strings: Document::finite() checks every node's layout item on each validation.
template<class Owner, class T>
bool valid_field(const LayoutField<Owner, T>& field, const Owner& owner) {
  const auto& value = owner.*field.member;
  if constexpr (std::is_enum_v<T>) {
    const auto text = layout_choice(field.choices, static_cast<std::size_t>(value));
    for (std::size_t i = 0; i <= static_cast<std::size_t>(field.maximum); ++i)
      if (text == layout_choice(field.choices, i)) return true;
    return false;
  } else if constexpr (std::is_same_v<T, bool>) {
    return true;
  } else if constexpr (std::is_same_v<T, double>) {
    return std::isfinite(value) && value >= field.minimum && value <= field.maximum;
  } else {
    return valid_channel(LayoutChannelInfo{std::string(field.key), std::string(field.label), field.minimum,
                                           field.maximum, field.choices}, value);
  }
}

bool valid_layout_item(const LayoutItemIntent& item) {
  return std::apply([&](const auto&... field) { return (valid_field(field, item) && ...); }, kLayoutItemFields);
}

bool valid_layout(const LayoutIntent& layout) {
  if (layout.variants.size() > 64) return false;
  const auto valid_tracks = [](const LayoutSettings& s) {
    return s.column_tracks.size() <= kMaxLayoutTracks && s.row_tracks.size() <= kMaxLayoutTracks;
  };
  if (!valid_tracks(layout.settings)) return false;
  std::unordered_set<std::string> identities;
  for (const auto& v : layout.variants)
    if (!is_uuid_v7(v.id) || !identities.insert(v.id).second || v.name.size() > 256 || !valid_tracks(v.settings)) return false;
  bool valid = true;
  visit_layout(layout, [&](const auto& info, const auto& value) { valid &= valid_channel(info, value); });
  return valid;
}

std::optional<AnimationValue> layout_animation_base(const Document& doc, const Uuid& id,
                                                    std::string_view property) {
  if (!is_layout_property(property)) return {};
  if (const auto address = track_address(property)) {
    const auto* layout = layout_of(doc, id);
    const auto* settings = layout ? track_settings(*layout, *address) : nullptr;
    if (!settings) return {};
    const auto& tracks = address->column ? settings->column_tracks : settings->row_tracks;
    const auto value = address->index < tracks.size() ? tracks[address->index] : LayoutTrack{};
    return address->weight ? value.weight : value.size;
  }
  std::optional<AnimationValue> result;
  const auto read = [&](const auto& info, const auto& value) {
    if (info.property == property) result = layout_channel_value(info, value);
  };
  if (property.starts_with("layout_item.")) {
    if (const auto* object = doc.object_of(id)) visit_layout_item(object->layout_item, read);
  } else if (const auto* layout = layout_of(doc, id)) visit_layout(*layout, read);
  return result;
}

std::vector<LayoutProperty> layout_properties(const Document& doc, const Uuid& id) {
  std::vector<LayoutProperty> result;
  const auto append = [&](const auto& value, const auto& defaults, auto visit) {
    std::vector<AnimationValue> initial;
    visit(defaults, [&](const auto& info, const auto& base) { initial.push_back(layout_channel_value(info, base)); });
    std::size_t index{};
    visit(value, [&](const auto& info, const auto& field) {
      result.push_back({info, layout_channel_value(info, field), std::move(initial[index++])});
    });
  };
  if (const auto* layout = layout_of(doc, id)) {
    LayoutIntent defaults;
    if (const auto parent = doc.parent_of(id); parent && !layout_of(doc, *parent)) {
      defaults.settings.width_policy = LayoutSizing::fixed;
      defaults.settings.height_policy = LayoutSizing::fixed;
    }
    defaults.variants = layout->variants;
    for (auto& v : defaults.variants) { const auto key = v.id; v = {}; v.id = key; }
    auto expanded = *layout;
    expand_tracks(doc, id, expanded.settings, defaults.settings);
    for (std::size_t i = 0; i < expanded.variants.size(); ++i)
      expand_tracks(doc, id, expanded.variants[i].settings, defaults.variants[i].settings);
    append(expanded, defaults, [](const auto& d, auto callback) { visit_layout(d, callback); });
  }
  if (const auto* object = doc.object_of(id); object &&
      (object->layout_item.initialized || (object->parent && layout_of(doc, *object->parent))))
    append(object->layout_item, LayoutItemIntent{}, [](const auto& d, auto callback) { visit_layout_item(d, callback); });
  return result;
}

bool valid_layout_animation_value(const Document& doc, const Uuid& owner,
                                   std::string_view property, const AnimationValue& value) {
  if (const auto address = track_address(property)) {
    const auto* layout = layout_of(doc, owner);
    return layout && track_settings(*layout, *address) && valid_track_value(value);
  }
  bool valid = false;
  const auto check = [&](const auto& info, auto channel) { if (info.property == property) valid = assign(info, channel, value); };
  if (property.starts_with("layout_item.")) {
    if (const auto* object = doc.object_of(owner)) visit_layout_item(object->layout_item, check);
  } else if (const auto* layout = layout_of(doc, owner)) visit_layout(*layout, check);
  return valid;
}

bool apply_layout_animation(Document& doc, const AnimationSample& sample) {
  if (const auto address = track_address(sample.property)) {
    auto* layout = mutable_layout_of(doc, sample.owner);
    auto* settings = layout ? track_settings(*layout, *address) : nullptr;
    if (!settings || !valid_track_value(sample.value)) return false;
    set_track_value(*settings, *address, std::get<double>(sample.value));
    return true;
  }
  bool accepted = false;
  const auto update = [&](const auto& info, auto& value) {
    if (info.property == sample.property) accepted = assign(info, value, sample.value);
  };
  if (sample.property.starts_with("layout_item.")) {
    auto* object = doc.mutable_object_of(sample.owner);
    if (!object) return false;
    auto item = object->layout_item;
    visit_layout_item(item, update);
    if (accepted) { item.initialized = true; object->layout_item = item; }
  } else if (auto* layout = mutable_layout_of(doc, sample.owner)) {
    visit_layout(*layout, update);
  }
  return accepted;
}

bool Document::set_layout_property(const Uuid& id, std::string_view property,
                                     const AnimationValue& value) {
  if (effective_lock(id, LockScope::transform) ||
      !apply_layout_animation(*this, {{}, id, std::string(property), value})) return false;
  mark_changed({id}, false);
  return true;
}

bool Document::transfer_layout_item(const Uuid& source, const Uuid& wrapper,
                                    Rect measurement, double frame, bool preserve_pose) {
  const auto* from = object_of(source);
  const auto* to = object_of(wrapper);
  if (!from || !to || from->parent != wrapper || !to->parent ||
      !layout_of(*this, *to->parent) || layout_of(*this, wrapper) ||
      effective_lock(source, LockScope::transform) || effective_lock(wrapper, LockScope::transform)) return false;
  const auto previous = sampled_document_at_frame(*this, frame, mutation_revision_, {});
  const auto previous_parent = previous->world_matrix(wrapper);
  Document candidate = *this;
  auto& item = candidate.mutable_object_of(wrapper)->layout_item;
  item = from->layout_item;
  item.initialized = true;
  item.wraps_content = find_group(wrapper) || find_bend(wrapper);
  if (const auto* modifier = find_generate_modifier(wrapper))
    item.wraps_content = !clones_child_sources(modifier->kind) &&
        modifier->kind != GenerateModifierKind::maze && modifier->kind != GenerateModifierKind::maze_solution &&
        modifier->kind != GenerateModifierKind::morph &&
        modifier->kind != GenerateModifierKind::trail &&
        modifier->kind != GenerateModifierKind::image_trace &&
        modifier->kind != GenerateModifierKind::packing && modifier->kind != GenerateModifierKind::circle_packing && modifier->kind != GenerateModifierKind::halftone && modifier->kind != GenerateModifierKind::connect_nearest &&
        modifier->kind != GenerateModifierKind::speed_lines &&
        modifier->kind != GenerateModifierKind::point_loom && !is_growth_kind(modifier->kind);
  if (!from->layout_item.initialized) {
    item.width = measurement.width; item.height = measurement.height;
    item.frame_x = measurement.x; item.frame_y = measurement.y;
    item.frame_width = measurement.width; item.frame_height = measurement.height;
  }
  // Move complete tracks, including disabled tracks, key identities and tails.
  for (auto& track : candidate.mutable_animation_tracks())
    if (track.owner == source && track.property.starts_with("layout_item.")) track.owner = wrapper;
  auto& child_item = candidate.mutable_object_of(source)->layout_item;
  child_item = {};
  // A second wrapper must not break the first wrapper's structural forwarding.
  child_item.initialized = child_item.wraps_content = from->layout_item.wraps_content;
  if (preserve_pose) {
    const auto current = sampled_document_at_frame(candidate, frame, mutation_revision_, {});
    const auto parent = current->world_matrix(wrapper);
    const auto parent_inverse = parent ? inverse(*parent) : std::nullopt;
    if (!previous_parent || !parent_inverse) return false;
    auto prefix = compose(*parent_inverse, *previous_parent);
    auto* transform = candidate.mutable_transform(source);
    if (transform->animation_space) {
      const auto& p = *transform->animation_space;
      prefix = compose(prefix, {p[0], p[1], p[2], p[3], p[4], p[5]});
    }
    transform->animation_space = std::array<double, 6>{prefix.a, prefix.b, prefix.c, prefix.d, prefix.tx, prefix.ty};
  }
  candidate.mark_changed({source, wrapper, *to->parent}, true);
  if (!candidate.finite()) return false;
  *this = std::move(candidate);
  return true;
}

Uuid Document::create_layout(const HierarchyTarget& target, TransformIntent transform) {
  const auto id = create_group(target, std::move(transform), "Layout");
  auto* group = mutable_find<GroupIntent>(id);
  if (!group) return {};
  group->layout.emplace();
  if (target.parent && !layout_of(*this, *target.parent)) {
    group->layout->settings.width_policy = LayoutSizing::fixed;
    group->layout->settings.height_policy = LayoutSizing::fixed;
  }
  if (const auto* board = find_artboard(target.artboard)) {
    group->layout->settings.width = board->width;
    group->layout->settings.height = board->height;
  }
  group->layout_item = {};
  (void)enroll_layout_item(id);
  return id;
}

bool Document::enroll_layout_item(const Uuid& id) {
  auto* object = mutable_object_of(id);
  if (!object || !object->parent || !layout_of(*this, *object->parent)) return false;
  auto& item = object->layout_item;
  if (item.initialized) return true;
  const auto frame = layout_intrinsic_frame(*this, id);
  item.initialized = true;
  item.stored_frame = !find_primitive(id) && !find_path(id) &&
      !raster.find_image(id) && !layout_of(*this, id);
  item.frame_x = frame.x; item.frame_y = frame.y;
  item.width = item.frame_width = frame.width;
  item.height = item.frame_height = frame.height;
  return true;
}

bool layout_has_dynamic_input(const Document& doc, const Uuid& id) {
  for (auto cursor = doc.parent_of(id); cursor; cursor = doc.parent_of(*cursor))
    if (layout_of(doc, *cursor)) return true;
  return false;
}

} // namespace vecto::core
