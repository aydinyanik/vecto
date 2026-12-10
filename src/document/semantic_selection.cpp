#include "vecto/core/semantic_selection.hpp"
#include "semantic_selection_compare.hpp"
#include "semantic_selection_encoding.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/swatch.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {
using namespace semantic_detail;
using IdSet = std::unordered_set<Uuid>;
struct Entry {
  const AppearanceEntry* intent{};
  Uuid owner;
  std::uint32_t hint{};
  mutable std::optional<Json> encoded;
  mutable std::array<std::optional<Json>, 3> projections{};
};
struct Style {
  const StyleTagIntent* tag{};
  const StyleDefinitionIntent* definition{};
  std::uint32_t hint{};
  mutable std::optional<Json> encoded;
};
struct Object {
  Uuid id;
  std::vector<Entry> entries;
  std::vector<Style> styles;
  std::vector<Uuid> paint_sources;
  std::optional<SemanticObjectBounds> bounds;
  bool hidden{}, locked{}, source{};
};
std::string folded(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}
bool descendant(const Document& doc, Uuid id, const Uuid& root) {
  while (!id.empty()) {
    if (id == root) return true;
    const auto parent = doc.parent_of(id);
    if (!parent) {
      // Artboard roots have no parent node; the artboard lists them in its children.
      const auto* board = doc.owning_artboard(id);
      return board && board->id == root;
    }
    id = *parent;
  }
  return false;
}
bool consumes(NodeKind kind) {
  return kind == NodeKind::generate_modifier || kind == NodeKind::bend ||
         kind == NodeKind::boolean_compound || kind == NodeKind::blend || kind == NodeKind::instance;
}
const Json& encoded(const Document& doc, const Entry& entry) {
  if (!entry.encoded) entry.encoded = signature(semantic_entry_encoding(doc, entry.owner, *entry.intent, entry.hint));
  return *entry.encoded;
}
const Json& projected(const Document& doc, const Entry& entry, SimilarProperty property) {
  const std::size_t slot = property == SimilarProperty::stroke_style ? 2 :
      (property == SimilarProperty::fill_paint || property == SimilarProperty::stroke_paint ? 1 : 0);
  auto& result = entry.projections[slot];
  if (!result) result = entry_projection(encoded(doc, entry), property);
  return *result;
}
const Json& encoded(const Document& doc, const Style& style) {
  if (style.encoded) return *style.encoded;
  Json result;
  result.kind = Json::Kind::object;
  auto& entries = result.object["entries"];
  entries.kind = Json::Kind::array;
  for (const auto& entry : style.definition->entries)
    entries.array.push_back(signature(semantic_entry_encoding(doc, style.definition->id, entry, style.hint)));
  auto& effects = result.object["effects"];
  effects.kind = Json::Kind::array;
  std::unordered_map<std::string, std::size_t> groups;
  for (std::size_t i = 0; i < style.definition->effects.size(); ++i)
    groups.emplace(style.definition->effects[i].id.text(), i);
  for (const auto& effect : style.definition->effects) {
    auto value = signature(semantic_effect_encoding(doc, style.definition->id, effect, style.hint));
    auto& group = value.object["group"];
    if (const auto found = groups.find(group.string); found != groups.end()) group.string = std::to_string(found->second);
    effects.array.push_back(std::move(value));
  }
  style.encoded = std::move(result);
  return *style.encoded;
}
bool targeted(const AppearanceEntry& e, SemanticPaintTarget target) {
  return target == SemanticPaintTarget::either ||
         (target == SemanticPaintTarget::fill && e.kind == AppearanceEntryKind::fill) ||
         (target == SemanticPaintTarget::stroke && e.kind == AppearanceEntryKind::stroke);
}
std::vector<const Entry*> entries(const Object& object, const SemanticCondition& condition,
                                 const std::optional<Uuid>& active, bool reference) {
  std::vector<const Entry*> result;
  const auto property = condition.property;
  const auto kind = (property == SimilarProperty::stroke_color || property == SimilarProperty::stroke_paint ||
                    property == SimilarProperty::stroke_width || property == SimilarProperty::stroke_style)
      ? AppearanceEntryKind::stroke : AppearanceEntryKind::fill;
  for (const auto& entry : object.entries) {
    if (!entry.intent->enabled || entry.intent->kind != kind) continue;
    if (reference && condition.entries == SemanticEntryMode::active && active && entry.intent->id == *active)
      return {&entry};
    result.push_back(&entry);
  }
  if (condition.entries == SemanticEntryMode::active && !result.empty()) result.erase(result.begin() + 1, result.end());
  return result;
}
bool entry_match(const Document& doc, const Entry& a, const Entry& b, const SemanticCondition& c) {
  if (c.property == SimilarProperty::stroke_width) return near(a.intent->stroke_width, b.intent->stroke_width, c.tolerance);
  if (c.property == SimilarProperty::fill_color || c.property == SimilarProperty::stroke_color) {
    const auto solid = [](const AppearanceEntry& e) {
      return !e.path_length_material && e.material.type == FillMaterialType::solid;
    };
    if (solid(*a.intent) || solid(*b.intent))
      return solid(*a.intent) && solid(*b.intent) && color_near(a.intent->color, b.intent->color, c.tolerance);
  }
  return equivalent(projected(doc, a, c.property), projected(doc, b, c.property), c.tolerance);
}
bool appearance_match(const Document& doc, const Object& a, const Object& b, const SemanticCondition& c,
                      const std::optional<Uuid>& active) {
  if (c.property == SimilarProperty::fill_stroke_color) {
    auto fill = c; fill.property = SimilarProperty::fill_color;
    auto stroke = c; stroke.property = SimilarProperty::stroke_color;
    const auto channel = [&](const SemanticCondition& part) {
      const auto x = entries(a, part, active, false), y = entries(b, part, active, true);
      return x.empty() && y.empty() ? true : appearance_match(doc, a, b, part, active);
    };
    return !b.entries.empty() && channel(fill) && channel(stroke);
  }
  if (c.property == SimilarProperty::effects) {
    const auto effects = [&](const Object& object) {
      std::vector<const Json*> result;
      for (const auto& style : object.styles)
        for (const auto& effect : encoded(doc, style).member("effects")->array) result.push_back(&effect);
      return result;
    };
    const auto x = effects(a), y = effects(b);
    if (y.empty() || x.size() != y.size()) return false;
    for (std::size_t i = 0; i < x.size(); ++i) {
      if (c.identity) {
        if (!equivalent(*x[i]->member("type"), *y[i]->member("type"), 0)) return false;
      } else if (!equivalent(*x[i], *y[i], c.tolerance)) return false;
    }
    return true;
  }
  if (c.property == SimilarProperty::style_tags || c.property == SimilarProperty::appearance) {
    if (a.styles.size() != b.styles.size()) return false;
    for (std::size_t i = 0; i < a.styles.size(); ++i) {
      const auto& x = a.styles[i]; const auto& y = b.styles[i];
      if (x.tag->enabled != y.tag->enabled) return false;
      if (c.property == SimilarProperty::style_tags && c.identity) {
        if (x.definition->id != y.definition->id) return false;
      } else {
        const auto& p = encoded(doc, x); const auto& q = encoded(doc, y);
        if (!equivalent(p, q, c.tolerance)) return false;
      }
    }
    if (c.property != SimilarProperty::appearance) return !b.styles.empty();
    if (!near(doc.opacity_of(a.id).value_or(1), doc.opacity_of(b.id).value_or(1), c.tolerance) || doc.blend_mode_of(a.id) != doc.blend_mode_of(b.id)) return false;
    const auto nx = a.entries.size(); const auto ny = b.entries.size();
    if (nx != ny) return false;
    for (std::size_t i = 0; i < nx; ++i)
      if (!equivalent(encoded(doc, a.entries[i]), encoded(doc, b.entries[i]), c.tolerance)) return false;
    return true;
  }
  const auto x = entries(a, c, active, false), y = entries(b, c, active, true);
  if (c.entries == SemanticEntryMode::whole_stack) {
    if (x.size() != y.size() || x.empty()) return false;
    for (std::size_t i = 0; i < x.size(); ++i) if (!entry_match(doc, *x[i], *y[i], c)) return false;
    return true;
  }
  for (const auto* p : x) for (const auto* q : y) if (entry_match(doc, *p, *q, c)) return true;
  return false;
}

std::string object_type(const Document& doc, Uuid id) {
  if (const auto* primitive = doc.find_primitive(id)) return "shape:" + std::string(primitive_kind_name(primitive->kind));
  if (const auto* generator = doc.find_generate_modifier(id)) return "generator:" + std::string(generate_modifier_kind_name(generator->kind));
  if (const auto* deformer = doc.find_bend(id)) return "deformer:" + std::to_string(static_cast<int>(deformer->kind));
  if (doc.find_artboard(id)) return "artboard";
  return "node:" + std::to_string(static_cast<int>(doc.node_kind(id).value_or(NodeKind::group)));
}
bool similar(const Document& doc, const Object& a, const Object& b, const SemanticCondition& c,
             const std::optional<Uuid>& active) {
  switch (c.property) {
    case SimilarProperty::opacity:
      return 100 * std::abs(doc.opacity_of(a.id).value_or(1) - doc.opacity_of(b.id).value_or(1)) <= c.tolerance + 1e-9;
    case SimilarProperty::blend_mode: return doc.blend_mode_of(a.id) == doc.blend_mode_of(b.id);
    case SimilarProperty::object_type: return object_type(doc, a.id) == object_type(doc, b.id);
    case SimilarProperty::rotation: {
      const auto x = doc.world_transform(a.id), y = doc.world_transform(b.id);
      return x && y && std::abs(std::remainder(x->rotation - y->rotation, 360.0)) <= c.tolerance;
    }
    case SimilarProperty::width: case SimilarProperty::height: case SimilarProperty::size: case SimilarProperty::aspect_ratio: {
      if (!a.bounds || !b.bounds) return false;
      const auto& x = *a.bounds; const auto& y = *b.bounds;
      if (c.property == SimilarProperty::width) return near(x.width, y.width, c.tolerance);
      if (c.property == SimilarProperty::height) return near(x.height, y.height, c.tolerance);
      if (c.property == SimilarProperty::aspect_ratio) return x.height != 0 && y.height != 0 && near(x.width / x.height, y.width / y.height, c.tolerance);
      return near(x.width, y.width, c.tolerance) && near(x.height, y.height, c.tolerance);
    }
    case SimilarProperty::font_family: case SimilarProperty::font_style: case SimilarProperty::font_size: case SimilarProperty::text_formatting: {
      const auto* x = doc.find_text(a.id); const auto* y = doc.find_text(b.id);
      if (!x || !y) return false;
      if (c.property == SimilarProperty::font_family) return folded(x->font.family) == folded(y->font.family);
      if (c.property == SimilarProperty::font_style) return x->font.style == y->font.style && near(x->font.weight, y->font.weight, c.tolerance) && near(x->font.stretch, y->font.stretch, c.tolerance);
      if (c.property == SimilarProperty::font_size) return near(x->size, y->size, c.tolerance);
      return text_formatting_near(*x, *y, c.tolerance);
    }
    default: return appearance_match(doc, a, b, c, active);
  }
}

bool type_match(const Document& doc, const Object& object, const SemanticCondition& c, const IdSet& animated) {
  const auto& id = object.id; const auto& type = c.value;
  const auto kind = doc.node_kind(id);
  if (type.starts_with("node:") || type.starts_with("shape:") || type.starts_with("generator:") || type == "artboard")
    return type == object_type(doc, id) || (kind && type == "node:" + std::to_string(static_cast<int>(*kind)));
  if (type == "shapes") return doc.find_primitive(id);
  if (type.starts_with("curves")) {
    const auto* path = doc.find_path(id);
    if (!path || path->contours.empty()) return false;
    const auto closed = std::count_if(path->contours.begin(), path->contours.end(), [](const auto& p) { return p.closed; });
    if (type == "curves-open") return closed == 0;
    if (type == "curves-closed") return static_cast<std::size_t>(closed) == path->contours.size();
    if (type == "curves-mixed") return closed > 0 && static_cast<std::size_t>(closed) < path->contours.size();
    return true;
  }
  if (type.starts_with("text-")) {
    const auto* text = doc.find_text(id);
    return text && (type == "text-path" ? text->path_binding.has_value() :
        !text->path_binding && text->layout_mode == (type == "text-area" ? TextLayoutMode::area : TextLayoutMode::point));
  }
  if (type == "artboard-instance") { const auto* instance = doc.find_instance(id); return instance && doc.find_artboard(instance->source); }
  if (type == "video" || type == "image") { const auto* image = doc.find_node<ImageIntent>(id); return image && image->video.has_value() == (type == "video"); }
  if (type == "animated") return animated.contains(id);
  if (type == "constrained") { const auto* tags = doc.object_constraints.find(id); return tags && !tags->tags.empty(); }
  if (type == "reduced-opacity") return doc.opacity_of(id).value_or(1) < 1;
  if (type == "full-opacity") return doc.opacity_of(id).value_or(1) == 1;
  if (type == "styles") return !object.styles.empty();
  if (type == "linked-styles") return std::any_of(object.styles.begin(), object.styles.end(), [&](const auto& s) { return doc.appearance.style_owner_count(s.definition->id) > 1; });
  if (type == "effects" || type.starts_with("effect:")) {
    for (const auto& style : object.styles) for (const auto& effect : style.definition->effects)
      if (type == "effects" || type.substr(7) == effect.type_discriminator) return true;
    return false;
  }
  bool fill = false, stroke = false;
  for (const auto& e : object.entries) {
    const auto& entry = *e.intent;
    if (!entry.enabled) continue;
    if (entry.kind == AppearanceEntryKind::fill) fill = true; else stroke = true;
    if (!targeted(entry, c.paint_target)) continue;
    if (type.starts_with("paint:")) {
      if (type == "paint:path-length" && entry.path_length_material) return true;
      const auto paint = entry.material.type;
      if (type.substr(6) == fill_material_type_name(paint)) return true;
      if (type == "paint:gradient" && (entry.path_length_material ||
          (paint != FillMaterialType::solid && paint != FillMaterialType::noise && paint != FillMaterialType::pattern &&
           paint != FillMaterialType::perlin_fbm && paint != FillMaterialType::worley && paint != FillMaterialType::unknown))) return true;
    }
    if (entry.kind == AppearanceEntryKind::stroke) {
      if (type == "dashed" && !entry.dash_pattern.empty()) return true;
      if (type == "variable-width" && (!entry.stroke_width_profile.empty() || entry.stroke_pressure_influence != 0)) return true;
      if (type == "brush" && entry.brush_enabled) return true;
    }
  }
  return (type == "with-fill" && fill) || (type == "without-fill" && !fill) ||
         (type == "with-stroke" && stroke) || (type == "without-stroke" && !stroke);
}
} // namespace

struct SemanticSelectionIndex::Impl {
  Document document;
  std::vector<SemanticObjectBounds> bounds;
  std::vector<Object> objects;
  std::unordered_map<Uuid, std::size_t> positions;
  IdSet animated;
  mutable std::unordered_map<Uuid, IdSet> swatch_users;
  Impl(const Document& source, std::vector<SemanticObjectBounds> geometry, const std::vector<SemanticAppearanceSource>& provenance)
      : document(source), bounds(std::move(geometry)) {
    std::unordered_map<Uuid, SemanticObjectBounds> by_id;
    for (const auto& bound : bounds) by_id[bound.owner] = bound;
    std::unordered_map<Uuid, std::uint32_t> style_indices;
    const auto& definitions = document.appearance.style_definitions();
    for (std::size_t i = 0; i < definitions.size(); ++i) style_indices[definitions[i].id] = static_cast<std::uint32_t>(i);
    const auto append_appearance = [&](Object& object, const Uuid& id) {
      if (const auto* appearance = document.appearance.appearance_of(id)) {
        for (const auto& entry : appearance->base_entries) object.entries.push_back({&entry, id, 0, {}, {}});
        for (const auto& tag_id : appearance->style_tags) {
          const auto* tag = document.appearance.find_style_tag(tag_id);
          const auto* definition = tag ? document.appearance.find_style_definition(tag->definition) : nullptr;
          if (!definition) continue;
          const auto hint = style_indices[definition->id];
          object.styles.push_back({tag, definition, hint, {}});
          if (tag->enabled) for (const auto& entry : definition->entries) object.entries.push_back({&entry, definition->id, hint, {}, {}});
        }
      }
    };
    const auto add = [&](const auto& self, const Uuid& id, bool source_object) -> void {
      Object object; object.id = id;
      // Artboards are not hierarchy nodes; they carry their own visibility and locks.
      const auto* board = document.find_artboard(id);
      object.hidden = board ? board->visibility == Visibility::off : !document.effective_visibility(id);
      object.locked = board ? board->locks.contains(LockScope::selection) : document.effective_lock(id, LockScope::selection);
      object.source = source_object;
      if (const auto found = by_id.find(id); found != by_id.end()) object.bounds = found->second;
      append_appearance(object, id);
      positions[id] = objects.size();
      objects.push_back(std::move(object));
      const auto kind = document.node_kind(id);
      const bool consumes_children = kind && consumes(*kind) && document.enabled_of(id).value_or(true);
      if (const auto* children = board ? &board->children : document.children_of(id)) for (const auto& child : *children)
        self(self, child, source_object || consumes_children);
    };
    for (const auto& board : document.artboards()) add(add, board.id, false);
    for (const auto& link : provenance) {
      const auto found = positions.find(link.owner);
      if (found == positions.end() || !positions.contains(link.source) || link.owner == link.source) continue;
      auto& sources = objects[found->second].paint_sources;
      if (std::ranges::find(sources, link.source) == sources.end()) sources.push_back(link.source);
    }
    for (auto& object : objects) if (!object.paint_sources.empty()) {
      object.entries.clear(); object.styles.clear();
      for (const auto& source_id : object.paint_sources) append_appearance(object, source_id);
      append_appearance(object, object.id);
    }
    for (const auto& track : document.composed_read_animation_tracks()) {
      if (track.keys.empty()) continue;
      animated.insert(track.owner);
      for (const auto& owner : document.appearance.style_owners(track.owner)) animated.insert(owner);
      if (document.swatches.find_swatch(track.owner))
        for (const auto& owner : swatch_using_objects(document, track.owner)) animated.insert(owner);
    }
  }
  bool condition(const Object& object, const Object* reference, const SemanticCondition& c,
                 const SemanticSelectionQuery& query) const {
    switch (c.kind) {
      case SemanticConditionKind::similar: return reference && similar(document, object, *reference, c, query.active_entry);
      case SemanticConditionKind::type: return type_match(document, object, c, animated);
      case SemanticConditionKind::name_contains: return folded(std::string(document.name_of(object.id))).find(folded(c.value)) != std::string::npos;
      case SemanticConditionKind::name_prefix: return folded(std::string(document.name_of(object.id))).starts_with(folded(c.value));
      case SemanticConditionKind::using_swatch: {
        auto found = swatch_users.find(c.resource);
        if (found == swatch_users.end()) {
          const auto users = swatch_using_objects(document, c.resource);
          found = swatch_users.emplace(c.resource, IdSet(users.begin(), users.end())).first;
        }
        return found->second.contains(object.id) || std::ranges::any_of(object.paint_sources,
            [&](const auto& source) { return found->second.contains(source); });
      }
      case SemanticConditionKind::using_style:
        return std::any_of(object.styles.begin(), object.styles.end(), [&](const auto& s) { return s.definition->id == c.resource; });
      case SemanticConditionKind::using_pattern:
        return std::any_of(object.entries.begin(), object.entries.end(), [&](const auto& e) {
           return e.intent->material.type == FillMaterialType::pattern && e.intent->material.pattern_source == c.resource;
        });
      case SemanticConditionKind::using_instance: {
        const auto* instance = document.find_instance(object.id);
        return instance && instance->source == c.resource;
      }
    }
    return false;
  }
};

SemanticSelectionIndex::SemanticSelectionIndex(const Document& doc, std::vector<SemanticObjectBounds> bounds,
                                             std::vector<SemanticAppearanceSource> sources)
    : impl_(std::make_unique<Impl>(doc, std::move(bounds), sources)) {}
SemanticSelectionIndex::~SemanticSelectionIndex() = default;
SemanticSelectionIndex::SemanticSelectionIndex(SemanticSelectionIndex&&) noexcept = default;
SemanticSelectionIndex& SemanticSelectionIndex::operator=(SemanticSelectionIndex&&) noexcept = default;
const Document& SemanticSelectionIndex::document() const noexcept { return impl_->document; }
const std::vector<SemanticObjectBounds>& SemanticSelectionIndex::bounds() const noexcept { return impl_->bounds; }

std::vector<Uuid> SemanticSelectionIndex::select(const SemanticSelectionQuery& query) const {
  const auto& impl = *impl_;
  const IdSet original(query.original.begin(), query.original.end());
  IdSet matches;
  const bool needs_reference = std::any_of(query.conditions.begin(), query.conditions.end(), [](const auto& c) { return c.kind == SemanticConditionKind::similar; });
  for (const auto& object : impl.objects) {
    if ((!query.include_hidden && object.hidden) || (!query.include_locked && object.locked) || (!query.include_sources && object.source)) continue;
    if (query.scope == SemanticScope::context && query.context) {
      const bool explicit_board = impl.document.find_artboard(object.id) &&
          std::any_of(query.conditions.begin(), query.conditions.end(), [](const auto& c) {
            return c.kind == SemanticConditionKind::type && c.value == "artboard";
          });
      if ((object.id == *query.context && !explicit_board) || !descendant(impl.document, object.id, *query.context)) continue;
    }
    if (query.scope == SemanticScope::selection && !original.contains(object.id)) continue;
    if (query.scope == SemanticScope::branches && std::none_of(query.original.begin(), query.original.end(),
        [&](const auto& id) { return descendant(impl.document, object.id, id); })) continue;
    const auto all = [&](const Object* reference) {
      return !query.conditions.empty() && std::all_of(query.conditions.begin(), query.conditions.end(),
          [&](const auto& c) { return impl.condition(object, reference, c, query); });
    };
    bool match = !needs_reference && all(nullptr);
    if (needs_reference) for (const auto& reference : query.references) {
      const auto found = impl.positions.find(reference);
      if (found != impl.positions.end() && all(&impl.objects[found->second])) { match = true; break; }
    }
    if (match) matches.insert(object.id);
  }
  std::vector<Uuid> result;
  // Keep original ordering/primary stable in additive and intersection operations.
  if (query.combine != SemanticCombine::replace) for (const auto& id : query.original) {
    if (query.combine == SemanticCombine::add || (query.combine == SemanticCombine::subtract ? !matches.contains(id) : matches.contains(id))) result.push_back(id);
  }
  if (query.combine == SemanticCombine::replace || query.combine == SemanticCombine::add)
    for (const auto& object : impl.objects) if (matches.contains(object.id) && (query.combine == SemanticCombine::replace || !original.contains(object.id))) result.push_back(object.id);
  return result;
}
} // namespace vecto::core
