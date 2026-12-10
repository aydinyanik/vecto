#include "particles_3d_history.hpp"
#include "dependency_index.hpp"
#include "particles_3d_shape_source.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_node_access.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/physics_constraint.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/solid_family.hpp"
#include "vecto/core/solid_intent.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/surface_material_family.hpp"
#include "vecto/core/swatch.hpp"
#include "vecto/core/unrendered_objects.hpp"
#include <algorithm>
#include <list>
#include <mutex>
#include <optional>
#include <span>
#include <tuple>
#include <type_traits>
#include <unordered_set>

namespace vecto::core {
namespace {
// Each retained history holds at most the 64 MiB input metadata limit.
constexpr std::size_t kRetainedHistories = 8;
struct Store final {
  std::mutex mutex;
  std::list<Particle3DHistory> histories;  // Most recently used first.
};
Store& store() { static Store value; return value; }
// Group children are compared through the ordered inputs and each input's parent, so a skipped
// empty Condition or Null, or a new sibling of an ancestor, keeps the history.
bool same_node(const Document& a, const Document& b, const Uuid& id) {
  bool same = false;
  const bool found = a.visit_node(id, [&](const auto& left) {
    using T = std::remove_cvref_t<decltype(left)>;
    const auto* right = b.template find_node<T>(id);
    same = right && (right == &left || *right == left);
    if constexpr (std::is_same_v<T, GroupIntent>)
      if (!same && right && right->children != left.children) {
        auto other = *right;
        other.children = left.children;
        same = other == left;
      }
  });
  if (!found) return !b.contains_node(id);
  if (!same) return false;
  const auto* left = a.rig_mapping(id); const auto* right = b.rig_mapping(id);
  return bool(left) == bool(right) && (!left || *left == *right) && a.rig_depth(id) == b.rig_depth(id) &&
      a.parent_of(id) == b.parent_of(id);
}
// Its objects, name and locks are not simulation inputs: the system reads the objects it uses itself.
bool same_board(ArtboardIntent left, ArtboardIntent right) {
  for (auto* board : {&left, &right}) { board->children.clear(); board->name.clear(); board->locks = {}; }
  return left == right;
}
// Solid tags shape Object-mode meshes (4.2): their geometry fields, and the appearance of what
// they cover (a Solid needs a visible fill), compare equal on read nodes.
bool same_solids(const Document& a, const Document& b, const std::vector<Uuid>& inputs) {
  if (a.solids.solids().empty() && b.solids.solids().empty()) return true;
  const auto geometry = [](const SolidIntent* s) {
    return s ? std::optional{std::tuple{s->mode, s->direction, s->depth, s->bevel_radius, s->smoothing, s->angle_limit,
                                        s->smoothing_angle, s->inflate_amount}} : std::nullopt;
  };
  const auto covered = [&](const Document& document, const Uuid& id) {
    std::size_t depth = 0;
    for (auto at = std::optional{id}; at && depth < 4096; at = document.parent_of(*at), ++depth)
      if (document.solids.solid(*at)) return true;
    return false;
  };
  for (const auto& id : inputs) {
    if (geometry(a.solids.solid(id)) != geometry(b.solids.solid(id))) return false;
    if (!covered(a, id) && !covered(b, id)) continue;
    const auto* left = a.appearance.appearance_of(id); const auto* right = b.appearance.appearance_of(id);
    if (left != right && (!left || !right || !(*left == *right))) return false;
  }
  return true;
}
// Every read node, the artboard, timeline, physics world and the read nodes' tracks compare equal.
bool same_sources(const Document& source, const Document& document, const Uuid& owner, const std::vector<Uuid>& inputs) {
  for (const auto& id : inputs) if (!same_node(source, document, id)) return false;
  if (!same_solids(source, document, inputs)) return false;
  const auto* board = document.owning_artboard(owner); const auto* source_board = source.owning_artboard(owner);
  if (!board || !source_board || !same_board(*board, *source_board) || !(document.timeline(board->id) == source.timeline(board->id)))
    return false;
  const auto* world = document.physics.physics_world(board->id); const auto* source_world = source.physics.physics_world(board->id);
  if (bool(world) != bool(source_world) || (world && !(*world == *source_world))) return false;
  const auto& tracks = document.raw_only_animation_tracks(); const auto& source_tracks = source.raw_only_animation_tracks();
  if (tracks.data() == source_tracks.data() && tracks.size() == source_tracks.size()) return true;
  const std::unordered_set<Uuid> read(inputs.begin(), inputs.end());
  auto a = source_tracks.begin(), b = tracks.begin();
  const auto next = [&](auto& cursor, const auto& end) {
    while (cursor != end && !read.contains(cursor->owner)) ++cursor;
  };
  for (next(a, source_tracks.end()), next(b, tracks.end()); a != source_tracks.end() && b != tracks.end();
       ++a, ++b, next(a, source_tracks.end()), next(b, tracks.end()))
    if (!(*a == *b)) return false;
  return a == source_tracks.end() && b == tracks.end();
}
bool same_appearance(const Document& a, const Document& b, std::span<const Uuid> artwork);
// Global swatch links paint the read nodes with their swatches' colours (SWATCH-001): the
// links of the read nodes, the swatches they reach (a gradient swatch's stops may link on)
// and those swatches' keys. The owners' base colours stay what same_paint compares.
struct SwatchUse final {
  std::vector<std::tuple<AnimationPropertyAddress, Uuid, bool>> links;  // target, swatch, gradient
  std::unordered_set<Uuid> swatches;
};
SwatchUse swatch_use(const Document& document, const std::vector<Uuid>& inputs) {
  SwatchUse use;
  const auto& state = document.swatches.swatches();
  if (state.links.empty() && state.gradient_links.empty()) return use;
  const std::unordered_set<Uuid> read(inputs.begin(), inputs.end());
  const auto reads = [&](const Uuid& owner) { return read.contains(owner) || use.swatches.contains(owner); };
  for (bool grew = true; grew;) {
    grew = false;
    const auto follow = [&](const auto& links) {
      for (const auto& link : links)
        if (reads(link.target.owner) && use.swatches.insert(link.swatch).second) grew = true;
    };
    follow(state.links);
    follow(state.gradient_links);
  }
  for (const auto& link : state.links)
    if (reads(link.target.owner)) use.links.emplace_back(link.target, link.swatch, false);
  for (const auto& link : state.gradient_links)
    if (reads(link.target.owner)) use.links.emplace_back(link.target, link.swatch, true);
  return use;
}
bool same_swatches(const Document& a, const Document& b, const std::vector<Uuid>& inputs) {
  const auto& source_tracks = a.raw_only_animation_tracks(); const auto& tracks = b.raw_only_animation_tracks();
  const bool shared_tracks = tracks.data() == source_tracks.data() && tracks.size() == source_tracks.size();
  if (&a.swatches.swatches() == &b.swatches.swatches() && shared_tracks) return true;
  const auto left = swatch_use(a, inputs), right = swatch_use(b, inputs);
  if (left.links != right.links || left.swatches != right.swatches) return false;
  for (const auto& id : right.swatches) {
    const auto* x = a.swatches.find_swatch(id); const auto* y = b.swatches.find_swatch(id);
    if (bool(x) != bool(y) || (x && !(*x == *y))) return false;
  }
  if (right.swatches.empty() || shared_tracks) return true;
  const auto keyed = [&](const AnimationTrack& track) { return right.swatches.contains(track.owner); };
  auto x = source_tracks.begin(), y = tracks.begin();
  const auto next = [&](auto& cursor, const auto& end) { while (cursor != end && !keyed(*cursor)) ++cursor; };
  for (next(x, source_tracks.end()), next(y, tracks.end()); x != source_tracks.end() && y != tracks.end();
       ++x, ++y, next(x, source_tracks.end()), next(y, tracks.end()))
    if (!(*x == *y)) return false;
  return x == source_tracks.end() && y == tracks.end();
}
// The fill and stroke entries `id` draws, in drawing order: its own, then those of its enabled
// Style tags (resolve_style_effects). A Style's FX are not among them.
std::vector<const std::vector<AppearanceEntry>*> paint_entries(const Document& document, const Uuid& id) {
  std::vector<const std::vector<AppearanceEntry>*> lists;
  const auto* appearance = document.appearance.appearance_of(id);
  if (!appearance) return lists;
  if (!appearance->base_entries.empty()) lists.push_back(&appearance->base_entries);
  for (const auto& tag_id : appearance->style_tags) {
    const auto* tag = document.appearance.find_style_tag(tag_id);
    const auto* definition = tag && tag->enabled ? document.appearance.find_style_definition(tag->definition) : nullptr;
    if (definition && !definition->entries.empty()) lists.push_back(&definition->entries);
  }
  return lists;
}
// Inherited colours read only those entries (particle_3d_item_paint): an FX on the system, a
// Group above it or a source processes the drawn image, never the colours births take.
bool same_paint(const Document& a, const Document& b, const std::vector<Uuid>& nodes) {
  const bool shared_styles = a.appearance.style_tags().data() == b.appearance.style_tags().data() &&
      a.appearance.style_tags().size() == b.appearance.style_tags().size() &&
      a.appearance.style_definitions().data() == b.appearance.style_definitions().data() &&
      a.appearance.style_definitions().size() == b.appearance.style_definitions().size();
  for (const auto& id : nodes) {
    if (shared_styles && a.appearance.appearance_of(id) == b.appearance.appearance_of(id)) continue;
    const auto left = paint_entries(a, id), right = paint_entries(b, id);
    if (!std::ranges::equal(left, right, [](const auto* x, const auto* y) { return x == y || *x == *y; })) return false;
  }
  return true;
}
// Inherit Color on an Object emitter (4.2) reads source colours: the document's Materials and the
// images their textures use, Solid material colours and the fills and strokes of the read nodes.
bool same_colors(const Document& a, const Document& b, const std::vector<Uuid>& inputs) {
  // Only Object emitters take source colours (particle_3d_frame: `sourced && inherit_color`): Inherit
  // Color on another emitter shape must not restart the simulation on every Material edit.
  const auto inherits = [&](const Document& document) {
    return std::ranges::any_of(inputs, [&](const Uuid& id) {
      const auto* group = document.find_group(id);
      if (!group || !group->particles_3d) return false;
      const auto* track = document.find_raw_only_animation_track(id, kParticle3DInheritColor);
      if (!group->particles_3d->inherit_color && !(track && track->enabled)) return false;
      if (group->particles_3d->emitter_shape == Particle3DEmitterShape::object) return true;
      const auto* shape = document.find_raw_only_animation_track(id, kParticle3DEmitterShape);
      return shape && shape->enabled && std::ranges::any_of(shape->keys, [](const AnimationKey& key) {
        return key.value == AnimationValue{std::string("object")};
      });
    });
  };
  if (!inherits(a) && !inherits(b)) return true;
  const auto& left = a.surface_materials.all(); const auto& right = b.surface_materials.all();
  if (&left != &right && !(left == right)) return false;
  for (const auto& material : right.items)
    if (material.graph)
      for (const auto& node : material.graph->nodes)
        if (node.texture_source.kind == GraphTextureSourceKind::image && !same_node(a, b, node.texture_source.target))
          return false;
  for (const auto& id : inputs) {
    const auto* x = a.solids.solid(id); const auto* y = b.solids.solid(id);
    if (bool(x) != bool(y) || (x && !(x->material.base_color == y->material.base_color))) return false;
  }
  return same_paint(a, b, inputs) && same_swatches(a, b, inputs);
}
// A glTF model's or Gaussian Splat capture's loaded revision is runtime state outside ImageIntent equality. An Object
// emitter whose model was still loading births elsewhere (4.2), so a history made before the
// load (or before a relink) must not continue once the model is there.
bool same_models(const Document& a, const Document& b, const std::vector<Uuid>& inputs) {
  for (const auto& id : inputs) {
    const auto* left = a.raster.find_image(id);
    const auto* right = b.raster.find_image(id);
    if (left && right && (left->gltf || right->gltf) && left->gltf_source != right->gltf_source) return false;
    // A Gaussian Splat source (Emit From Splats, gaussian-splats.md 8) likewise decodes later.
    if (left && right && (left->splat || right->splat) && left->splat_source != right->splat_source) return false;
  }
  return true;
}
bool same_inputs(const Particle3DHistory& history, const Document& document, const Uuid& owner,
    const std::vector<Uuid>& inputs, double simulation_start) {
  if (history.owner != owner || history.simulation_start != simulation_start || history.inputs != inputs) return false;
  return same_sources(*history.source, document, owner, inputs) && same_models(*history.source, document, inputs) &&
      same_colors(*history.source, document, inputs);
}
// Retained Sprite captures, keyed like histories by the nodes they read: one for still
// artwork, one per frame for animated artwork, so a cached range keeps its frames. Bounded by
// count and by evaluated path elements (a capture holds at most 1000000).
constexpr std::size_t kRetainedSprites = 1024, kRetainedSpriteElements = 4000000;
struct RetainedSprite final {
  std::shared_ptr<const Document> source;
  Uuid sprite;
  std::vector<Uuid> inputs;
  bool animated{};
  double frame{};
  std::shared_ptr<const Particle3DSprite> artwork;
  std::size_t elements{};
};
struct SpriteStore final {
  std::mutex mutex;
  std::list<RetainedSprite> sprites;  // Most recently used first.
};
SpriteStore& sprite_store() { static SpriteStore value; return value; }
// Appearance (fill, stroke, FX) is stored beside the nodes: compare it for the artwork nodes,
// with their Style tags and the definitions those draw. Ancestors' FX draw over the particle image.
bool same_appearance(const Document& a, const Document& b, std::span<const Uuid> artwork) {
  for (const auto& id : artwork) {
    const auto* left = a.appearance.appearance_of(id); const auto* right = b.appearance.appearance_of(id);
    if (left != right && (!left || !right || !(*left == *right))) return false;
  }
  const auto& left_tags = a.appearance.style_tags(); const auto& right_tags = b.appearance.style_tags();
  if (left_tags.data() == right_tags.data() && left_tags.size() == right_tags.size() &&
      a.appearance.style_definitions().data() == b.appearance.style_definitions().data()) return true;
  const std::unordered_set<Uuid> owners(artwork.begin(), artwork.end());
  auto l = left_tags.begin(), r = right_tags.begin();
  const auto next = [&](auto& cursor, const auto& end) { while (cursor != end && !owners.contains(cursor->owner)) ++cursor; };
  for (next(l, left_tags.end()), next(r, right_tags.end()); l != left_tags.end() && r != right_tags.end();
       ++l, ++r, next(l, left_tags.end()), next(r, right_tags.end())) {
    if (!(*l == *r)) return false;
    const auto* left = a.appearance.find_style_definition(l->definition);
    const auto* right = b.appearance.find_style_definition(r->definition);
    if (left != right && (!left || !right || !(*left == *right))) return false;
  }
  return l == left_tags.end() && r == right_tags.end();
}
std::size_t sprite_elements(const Particle3DSprite& sprite) {
  std::size_t elements{};
  for (const auto& frame : sprite.frames)
    for (const auto& item : frame->items.view()) if (item.path) elements += item.path->elements.size();
  return elements;
}
} // namespace

std::vector<Uuid> particle_3d_history_inputs(const Document& document, const Uuid& owner) {
  std::vector<Uuid> inputs;
  std::unordered_set<Uuid> seen;
  std::vector<Uuid> chains;
  const auto add = [&](const Uuid& id) {
    if (!seen.insert(id).second) return false;
    inputs.push_back(id);
    if (const auto* group = document.find_group(id); group && group->alembic_proxy) chains.push_back(group->alembic_proxy->reference);
    return true;
  };
  const auto subtree = [&](const Uuid& root, bool system = false) {
    for (std::vector<Uuid> pending{root}; !pending.empty();) {
      const auto id = pending.back(); pending.pop_back();
      // Sprite artwork is render-only (8.3): editing it never replays the simulation. A
      // Trail's recording is compared on its own (Particle3DFrame::trails), so its look
      // edits keep the history. Connect lines and Kaleidoscope copies are render-only (8.9,
      // 8.10). Nor do the system's
      // empty Conditions and Nulls; one an operator references is still read through that
      // reference below.
      if (const auto* group = document.find_group(id); group && group->particles_3d &&
          (group->particles_3d->role == Particle3DRole::sprite || group->particles_3d->role == Particle3DRole::trail ||
           group->particles_3d->role == Particle3DRole::connect ||
           group->particles_3d->role == Particle3DRole::kaleidoscope)) continue;
      if (system && unrendered_placement(document, id) == UnrenderedObject::particle_system) continue;
      if (!add(id)) continue;
      if (const auto* children = document.children_of(id))
        for (auto child = children->rbegin(); child != children->rend(); ++child) pending.push_back(*child);
    }
  };
  subtree(owner, true);
  // Referenced nodes (a Shape source's Effectors, Fields, path targets…) with their
  // subtrees and ancestry, transitively.
  for (std::size_t i = 0; i < inputs.size() && inputs.size() < (1U << 20); ++i)
    for (const auto& target : node_dependencies(document, inputs[i]))
      if (!seen.contains(target)) { subtree(target); chains.push_back(target); }
  chains.push_back(owner);
  for (const auto& force : document.physics.physics_forces()) chains.push_back(force.id);
  while (!chains.empty()) {
    auto cursor = std::optional{chains.back()}; chains.pop_back();
    for (std::size_t depth = 0; cursor && depth <= 4096; cursor = document.parent_of(*cursor), ++depth) (void)add(*cursor);
  }
  return inputs;
}

const Document& particle_3d_history_document(const Document& current, const Uuid& owner,
    const Particle3DHistorySource& source) {
  if (!source.authored || source.authored == &current) return current;
  const auto& authored = *source.authored;
  const auto* board = current.owning_artboard(owner);
  if (!authored.find_group(owner) || !board || authored.owning_artboard(owner) == nullptr ||
      authored.owning_artboard(owner)->id != board->id) return current;
  for (const auto& id : particle_3d_history_inputs(authored, owner))
    if (std::ranges::find(source.derived, id) != source.derived.end() || current.rig_mapping(id) || current.rig_depth(id) != 0)
      return current;
  return authored;
}

std::optional<Particle3DHistory> find_particle_3d_history(const Document& document, const Uuid& owner,
    const std::vector<Uuid>& inputs, double simulation_start) {
  auto& retained = store();
  std::lock_guard lock(retained.mutex);
  for (auto it = retained.histories.begin(); it != retained.histories.end(); ++it)
    if (it->owner == owner && it->source->id() == document.id() && same_inputs(*it, document, owner, inputs, simulation_start)) {
      // Equal inputs from a later revision: hold that document, not stores it has since replaced.
      if (it->source->mutation_revision() != document.mutation_revision()) it->source = std::make_shared<const Document>(document);
      retained.histories.splice(retained.histories.begin(), retained.histories, it);
      return retained.histories.front();
    }
  return std::nullopt;
}

void forget_particle_3d_histories() {
  {
    auto& retained = store();
    std::lock_guard lock(retained.mutex);
    retained.histories.clear();
  }
  auto& sprites = sprite_store();
  std::lock_guard lock(sprites.mutex);
  sprites.sprites.clear();
}

std::shared_ptr<const Particle3DSprite> particle_3d_retained_sprite(const Document& current, const Uuid& sprite,
    const Particle3DShapeContext& context) {
  // The artwork reads the Sprite's subtree and references (as a Shape source does) and,
  // being captured in artboard coordinates, the Sprite itself and its ancestry.
  auto inputs = particle_3d_shape_owners(current, sprite);
  const auto drawn = inputs.size() + 1;  // The owners and the Sprite: the nodes whose appearance draws.
  for (std::optional<Uuid> at = sprite; at && inputs.size() < (1U << 20); at = current.parent_of(*at)) inputs.push_back(*at);
  const std::unordered_set<Uuid> read(inputs.begin(), inputs.end());
  // Keys anywhere it reads, or a clock in the artwork itself (the Sprite and its particle
  // ancestors, being particle objects, would always count as clocks).
  const bool animated = std::ranges::any_of(current.raw_only_animation_tracks(),
      [&](const AnimationTrack& track) { return track.enabled && read.contains(track.owner); }) ||
      particle_3d_shape_time_driven(current, std::span(inputs).first(drawn - 1));
  auto& retained = sprite_store();
  {
    std::lock_guard lock(retained.mutex);
    for (auto it = retained.sprites.begin(); it != retained.sprites.end(); ++it)
      if (it->sprite == sprite && it->animated == animated && (!animated || it->frame == context.frame) &&
          it->source->id() == current.id() && it->inputs == inputs && same_sources(*it->source, current, sprite, inputs) &&
          same_appearance(*it->source, current, std::span(inputs).first(std::min(drawn, inputs.size())))) {
        if (it->source->mutation_revision() != current.mutation_revision()) it->source = std::make_shared<const Document>(current);
        retained.sprites.splice(retained.sprites.begin(), retained.sprites, it);
        return retained.sprites.front().artwork;
      }
  }
  auto artwork = particle_3d_sprite_source(current, sprite, context);
  if (!artwork) return artwork;
  RetainedSprite entry{std::make_shared<const Document>(current), sprite, std::move(inputs), animated, context.frame, artwork,
      sprite_elements(*artwork)};
  std::lock_guard lock(retained.mutex);
  auto& sprites = retained.sprites;
  sprites.push_front(std::move(entry));
  std::size_t elements{}, kept{};
  for (auto it = sprites.begin(); it != sprites.end();) {
    // The newest capture always stays, so the next frame can reuse it.
    if (kept && (kept >= kRetainedSprites || elements + it->elements > kRetainedSpriteElements)) it = sprites.erase(it);
    else { elements += it->elements; ++kept; ++it; }
  }
  return artwork;
}
void retain_particle_3d_history(Particle3DHistory history) {
  auto& retained = store();
  std::lock_guard lock(retained.mutex);
  auto& histories = retained.histories;
  const auto same = std::ranges::find_if(histories, [&](const auto& entry) {
    return entry.owner == history.owner && entry.source == history.source;
  });
  if (same != histories.end()) {
    if (same->ticks.size() < history.ticks.size()) *same = std::move(history);
    histories.splice(histories.begin(), histories, same);
    return;
  }
  histories.push_front(std::move(history));
  while (histories.size() > kRetainedHistories) histories.pop_back();
}
} // namespace vecto::core
