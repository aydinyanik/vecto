#include "vecto/core/surface_material.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/maze_solution_space.hpp"
#include "vecto/core/blend_sources.hpp"
#include "vecto/core/layout.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/attachment.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/physics_constraint.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/solid_intent.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/unrendered_objects.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "transform_validation.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace vecto::core {
namespace {

bool blank(std::string_view value) noexcept {
  return value.empty() || std::ranges::all_of(value, [](unsigned char character) {
           return std::isspace(character) != 0;
         });
}

bool blend_geometry_source(const Document& document, const Uuid& id) noexcept {
  const auto kind = document.node_kind(id);
  return kind && is_blend_source_kind(*kind);
}

bool blend_child(const Document& document, const Uuid& id) noexcept {
  return blend_geometry_source(document, id) || document.find_effector(id);
}

bool instance_modifier_child(const Document& document, const Uuid& id) noexcept {
  return document.find_bend(id) || document.find_generate_modifier(id);
}

void synchronize_blend_sources(const Document& document,
                               BlendIntent& blend) noexcept {
  std::vector<Uuid> sources;
  sources.reserve(blend.children.size());
  for (const auto& child : blend.children)
    if (blend_geometry_source(document, child)) sources.push_back(child);
  const auto source_a = sources.empty()
      ? std::nullopt : std::optional<Uuid>{sources[0]};
  const auto source_b = sources.size() < 2
      ? std::nullopt : std::optional<Uuid>{sources[1]};
  if (blend.source_a == source_a && blend.source_b == source_b) return;
  blend.source_a = source_a;
  blend.source_b = source_b;
  blend.start_anchor_a.reset();
  blend.start_anchor_b.reset();
  blend.start_index_a = blend.start_index_b = 0;
  blend.segment_pairs.clear();
}

using detail::finite_transform;

Point anchor_point(double width, double height, ResizeAnchor anchor) noexcept {
  const auto column = static_cast<unsigned>(anchor) % 3U;
  const auto row = static_cast<unsigned>(anchor) / 3U;
  return {width * static_cast<double>(column) * 0.5,
          height * static_cast<double>(row) * 0.5};
}

bool contains_id(const std::vector<Uuid>& values, const Uuid& value) noexcept {
  return std::ranges::find(values, value) != values.end();
}

template <class Value>
const Value* find_id(const std::vector<Value>& values, const Uuid& id) noexcept {
  const auto found = std::ranges::find(values, id, &Value::id);
  return found == values.end() ? nullptr : &*found;
}

template <class Value>
Value* find_id(std::vector<Value>& values, const Uuid& id) noexcept {
  const auto found = std::ranges::find(values, id, &Value::id);
  return found == values.end() ? nullptr : &*found;
}

template <class Value>
const Value* find_id(const detail::CowVector<Value>& values, const Uuid& id) noexcept {
  return find_id(values.values(), id);
}

// Detaches the shared values only when the id is present.
template <class Value> Value* find_id(detail::CowVector<Value>& values, const Uuid& id) {
  const auto* found = find_id(values.values(), id);
  return found ? &values[static_cast<std::size_t>(found - values.values().data())] : nullptr;
}

}  // namespace

// Hashed membership for an erase set; ids appended after construction are
// still found by scanning only the unhashed tail.
class Document::ErasedIds {
public:
  explicit ErasedIds(const std::vector<Uuid>& ids) : ids_(ids), hashed_(ids.size()) {
    lookup_.reserve(ids.size());
    for (const auto& id : ids) lookup_.insert(id);
  }
  bool operator()(const std::vector<Uuid>& values, const Uuid& value) const noexcept {
    if (&values != &ids_) return contains_id(values, value);
    return lookup_.contains(value) ||
           std::find(ids_.begin() + static_cast<std::ptrdiff_t>(hashed_), ids_.end(), value) != ids_.end();
  }
private:
  const std::vector<Uuid>& ids_;
  std::size_t hashed_;
  std::unordered_set<Uuid> lookup_;
};

Document::Document() : Document(true) {}
Document::Document(const Document&) = default;
Document::Document(Document&&) noexcept = default;
Document& Document::operator=(const Document&) = default;
Document& Document::operator=(Document&&) noexcept = default;
Document::~Document() = default;

Document::Document(bool create_default_artboard) {
  if (!create_default_artboard) return;
  id_ = make_uuid_v7();
  ArtboardIntent artboard;
  artboard.id = make_uuid_v7();
  artboard.batch_selected = true;
  artboards_.push_back(std::move(artboard));
  rebuild_artboard_roots();
}

Document Document::make_new() { return Document(true); }
const ArtboardIntent* Document::find_artboard(const Uuid& id) const noexcept { return find_id(artboards_, id); }
detail::DocumentIndex& Document::writable_index() {
  if (!index_) {
    index_ = std::make_shared<detail::DocumentIndex>();
  } else if (index_.use_count() > 1) {
    index_ = std::make_shared<detail::DocumentIndex>(*index_);
  } else {
    // Pairs with the release in another copy's final reference drop.
    std::atomic_thread_fence(std::memory_order_acquire);
  }
  return *index_;
}

void Document::rebuild_stale_index() {
  if (!index_ || !index_->stale()) return;
  auto index = std::make_shared<detail::DocumentIndex>();
  const auto add = [&](const auto& store) {
    using Store = std::remove_cvref_t<decltype(store)>;
    for (std::size_t position = 0; position < store.size(); ++position)
      index->add(Store::kind, Store::key(store[position]), position);
  };
  add(physics_forces_); add(physics_constraints_); add(texts_); add(groups_);
  add(instances_); add(bends_); add(booleans_); add(blends_); add(generate_modifiers_); add(effectors_);
  add(fields_); add(primitives_); add(paths_); add(images_); add(paint_layers_); add(point_generators_);
  add(point_clouds_); add(masks_); add(splines_3d_); add(appearances_);
  index_ = std::move(index);
}

const TextIntent* Document::find_text(const Uuid& id) const noexcept { return indexed(texts_, id); }
const GroupIntent* Document::find_group(const Uuid& id) const noexcept { return indexed(groups_, id); }
const InstanceIntent* Document::find_instance(const Uuid& id) const noexcept { return indexed(instances_, id); }

const ObjectAppearanceIntent* AppearanceFamily::appearance_of(const Uuid& owner) const noexcept {
  if (const auto* overlaid = doc().overlaid_appearance(owner)) return overlaid;
  const auto* position = doc().index_ ? doc().index_->appearance(owner) : nullptr;
  return position ? &doc().appearances_[*position] : nullptr;
}

const VectoObjectIntent* Document::object_of(const Uuid& id) const noexcept {
  using detail::IndexedKind;
  const auto* entry = index_ ? index_->object(id) : nullptr;
  if (!entry) return nullptr;
  if (node_overlay_)
    if (const auto* record = node_overlay_->find(id); record && record->kind == entry->kind) return record->object;
  switch (const auto at = entry->position; entry->kind) {
  case IndexedKind::physics_force: return &physics_forces_[at];
  case IndexedKind::physics_constraint: return &physics_constraints_[at];
  case IndexedKind::text: return &texts_[at];
  case IndexedKind::group: return &groups_[at];
  case IndexedKind::instance: return &instances_[at];
  case IndexedKind::bend: return &bends_[at];
  case IndexedKind::boolean: return &booleans_[at];
  case IndexedKind::blend: return &blends_[at];
  case IndexedKind::generate_modifier: return &generate_modifiers_[at];
  case IndexedKind::effector: return &effectors_[at];
  case IndexedKind::field: return &fields_[at];
  case IndexedKind::primitive: return &primitives_[at];
  case IndexedKind::path: return &paths_[at];
  case IndexedKind::image: return &images_[at];
  case IndexedKind::paint_layer: return &paint_layers_[at];
  case IndexedKind::point_generator: return &point_generators_[at];
  case IndexedKind::point_cloud: return &point_clouds_[at];
  case IndexedKind::mask: return &masks_[at];
  case IndexedKind::spline_3d: return &splines_3d_[at];
  case IndexedKind::appearance: break;
  }
  return nullptr;
}
bool Document::contains_node(const Uuid& id) const noexcept {
  return object_of(id) != nullptr;
}

std::optional<NodeKind> Document::node_kind(const Uuid& id) const noexcept {
  using detail::IndexedKind;
  const auto* entry = index_ ? index_->object(id) : nullptr;
  if (!entry) return std::nullopt;
  switch (entry->kind) {
  case IndexedKind::physics_force: return NodeKind::physics_force;
  case IndexedKind::physics_constraint: return NodeKind::physics_constraint;
  case IndexedKind::text: return NodeKind::text;
  case IndexedKind::group: return groups_[entry->position].layout ? NodeKind::layout : NodeKind::group;
  case IndexedKind::instance: return NodeKind::instance;
  case IndexedKind::bend: return NodeKind::bend;
  case IndexedKind::boolean: return NodeKind::boolean_compound;
  case IndexedKind::blend: return NodeKind::blend;
  case IndexedKind::generate_modifier: return NodeKind::generate_modifier;
  case IndexedKind::effector: return NodeKind::effector;
  case IndexedKind::field: return NodeKind::field;
  case IndexedKind::primitive:
    return static_cast<NodeKind>(static_cast<unsigned>(NodeKind::rectangle) +
                                 static_cast<unsigned>(primitives_[entry->position].kind));
  case IndexedKind::path: return NodeKind::path;
  case IndexedKind::image: return NodeKind::image;
  case IndexedKind::paint_layer: return NodeKind::paint_layer;
  case IndexedKind::point_generator: return NodeKind::point_generator;
  case IndexedKind::point_cloud: return NodeKind::point_cloud;
  case IndexedKind::mask: return NodeKind::mask;
  case IndexedKind::spline_3d: return NodeKind::spline_3d;
  case IndexedKind::appearance: break;
  }
  return std::nullopt;
}

std::optional<Uuid> Document::parent_of(const Uuid& node) const noexcept {
  const auto* object = object_of(node);
  return object ? object->parent : std::nullopt;
}

const std::vector<Uuid>* Document::children_of(const Uuid& node) const noexcept {
  const auto* object = object_of(node);
  return object ? &object->children : nullptr;
}

const TransformIntent* Document::transform_of(const Uuid& node) const noexcept {
  const auto* object = object_of(node);
  return object ? &object->transform : nullptr;
}

std::optional<Visibility> Document::visibility_of(const Uuid& node) const noexcept {
  const auto* object = object_of(node);
  return object ? std::optional{object->visibility} : std::nullopt;
}

std::optional<LockScopes> Document::locks_of(const Uuid& node) const noexcept {
  const auto* object = object_of(node);
  return object ? std::optional{object->locks} : std::nullopt;
}

std::string_view Document::name_of(const Uuid& node) const noexcept {
  const auto* object = object_of(node);
  return object ? std::string_view{object->name} : std::string_view{};
}

void Document::rebuild_artboard_roots() {
  try {
    auto index = std::make_shared<detail::ArtboardRootIndex>();
    for (std::size_t board = 0; board < artboards_.size(); ++board)
      for (std::size_t child = 0; child < artboards_[board].children.size(); ++child)
        index->roots.try_emplace(artboards_[board].children[child],
            detail::ArtboardRootIndex::Slot{static_cast<std::uint32_t>(board), static_cast<std::uint32_t>(child)});
    artboard_roots_ = std::move(index);
  } catch (...) {
    artboard_roots_.reset();
  }
}

const ArtboardIntent* Document::owning_artboard(const Uuid& node) const noexcept {
  Uuid cursor = node;
  // Hierarchies are acyclic in valid documents; the bound only stops invalid input.
  const std::size_t nodes = index_ ? index_->object_count() : 0;
  for (std::size_t depth = 0; depth <= nodes; ++depth) {
    const auto parent = parent_of(cursor);
    if (parent) { cursor = *parent; continue; }
    if (artboard_roots_) {
      const auto found = artboard_roots_->roots.find(cursor);
      if (found != artboard_roots_->roots.end() && found->second.artboard < artboards_.size()) {
        const auto& board = artboards_[found->second.artboard];
        if (found->second.child < board.children.size() && board.children[found->second.child] == cursor) return &board;
      }
    }
    for (const auto& artboard : artboards_) {
      if (contains_id(artboard.children, cursor)) return &artboard;
    }
    return nullptr;
  }
  return nullptr;
}

std::vector<Uuid> Document::visible_order() const {
  std::vector<Uuid> result;
  auto visit = [&](auto&& self, const Uuid& id) -> void {
    result.push_back(id);
    if (const auto* children = children_of(id)) {
      for (const auto& child : *children) self(self, child);
    }
  };
  for (const auto& board : artboards_) for (const auto& root : board.children) visit(visit, root);
  return result;
}

std::vector<Uuid> Document::hierarchy_roots(const std::vector<Uuid>& ids) const {
  const std::unordered_set<Uuid> selected(ids.begin(), ids.end());
  std::vector<Uuid> result;
  // Visible order; a selected node's descendants have a selected ancestor.
  auto visit = [&](auto&& self, const Uuid& id) -> void {
    if (selected.contains(id)) { result.push_back(id); return; }
    if (const auto* children = children_of(id)) {
      for (const auto& child : *children) self(self, child);
    }
  };
  for (const auto& board : artboards_) for (const auto& root : board.children) visit(visit, root);
  return result;
}

std::optional<AffineTransform> Document::world_matrix(const Uuid& node) const noexcept {
  const auto* board = owning_artboard(node);
  if (!board) return std::nullopt;
  std::vector<AffineTransform> chain;
  std::optional<Uuid> cursor=node;
  // Hierarchies and maze sources are acyclic in valid documents; the bound stops invalid input.
  for (std::size_t depth = 0, nodes = index_ ? index_->object_count() : 0; cursor; ++depth) {
    if (depth > nodes || !transform_of(*cursor)) return std::nullopt;
    const auto source=maze_solution_transform_source(*this,*cursor);
    chain.push_back(compose(source?AffineTransform{}:layout_input_matrix(*this,*cursor),
                            attachment_local_matrix(*this,*cursor)));
    if (source) {board=owning_artboard(*source);if(!board)return std::nullopt;}
    cursor=source?source:parent_of(*cursor);
  }
  auto result = affine_from(board->transform);
  for (auto iterator = chain.rbegin(); iterator != chain.rend(); ++iterator) {
    result = compose(result, *iterator);
  }
  return result;
}

const AffineTransform* Document::rig_mapping(const Uuid& node) const noexcept {
  const auto& rig = frame_state_.get().rig;
  const auto found = rig.find(node);
  return found == rig.end() ? nullptr : &found->second;
}

std::optional<double> Document::rig_stretch(const Uuid& bone) const noexcept {
  const auto& stretch = frame_state_.get().rig_stretch;
  const auto found = stretch.find(bone);
  return found == stretch.end() ? std::nullopt : std::optional{found->second};
}

double Document::rig_depth(const Uuid& node) const noexcept {
  const auto& depth = frame_state_.get().rig_depth;
  const auto found = depth.find(node);
  return found == depth.end() ? 0.0 : found->second;
}

std::string_view Document::alembic_diagnostic(const Uuid& proxy) const noexcept {
  const auto& diagnostics = frame_state_.get().alembic_diagnostics;
  const auto found = diagnostics.find(proxy);
  return found == diagnostics.end() ? std::string_view{} : std::string_view{found->second};
}

std::optional<TransformIntent> Document::world_transform(const Uuid& node) const noexcept {
  const auto matrix = world_matrix(node);
  return matrix ? decompose(*matrix) : std::nullopt;
}

bool Document::effective_visibility(const Uuid& node) const noexcept {
  const auto* board = owning_artboard(node);
  if (!board || board->visibility == Visibility::off) return false;
  std::optional<Uuid> cursor = node;
  while (cursor) {
    const auto value = visibility_of(*cursor);
    if (!value || *value == Visibility::off) return false;
    if (*value == Visibility::on) return true;
    cursor = parent_of(*cursor);
  }
  return true;
}

bool Document::effective_lock(const Uuid& node, LockScope scope, bool for_children) const noexcept {
  if (surface_materials.find(node) || data.find(node)) return false; // Document resources have no hierarchy locks.
  // A Node Group definition (the owner of the fills and FX settings of the nodes inside it) is
  // as locked as the objects whose graphs place it.
  if (!node_groups_.empty() && find_node_group(node)) {
    const auto users = graph_group_owners(*this, node);
    return std::ranges::any_of(users, [&](const Uuid& user) { return effective_lock(user, scope, for_children); });
  }
  // A Motion Tracker follows its footage: its own transform is fixed at identity, so every
  // transform edit and transform key refuses it like a transform lock.
  if (scope == LockScope::transform && motion_tracking.find(node)) return true;
  if (const auto* g = find_group(node); g && g->alembic_proxy && scope != LockScope::selection && !(for_children && scope == LockScope::hierarchy && g->alembic_proxy->schema == AlembicSchema::xform)) return true;
  std::optional<Uuid> cursor = node;
  bool self = true;
  while (cursor) {
    const auto locks = locks_of(*cursor);
    if (!locks) return true;
    if ((self && locks->contains(scope)) || (!self && locks->contains(LockScope::full_branch))) {
      return true;
    }
    self = false;
    cursor = parent_of(*cursor);
  }
  const auto* board = owning_artboard(node);
  return board && (board->locks.contains(scope) || board->locks.contains(LockScope::full_branch));
}

std::vector<Uuid>* Document::mutable_children(const Uuid& node) noexcept {
  auto* object = mutable_object_of(node);
  return object ? &object->children : nullptr;
}

std::vector<Uuid>* Document::mutable_children(const HierarchyTarget& target) noexcept {
  if (target.parent) return mutable_children(*target.parent);
  auto* board = find_id(artboards_, target.artboard);
  return board ? &board->children : nullptr;
}

VectoObjectIntent* Document::mutable_object_of(const Uuid& id) {
  VectoObjectIntent* found = nullptr;
  mutable_visit_node(id, [&](VectoObjectIntent& object) { found = &object; });
  return found;
}

ObjectAppearanceIntent* AppearanceFamily::mutable_appearance_of(const Uuid& owner) {
  const auto* position = doc().index_ ? doc().index_->appearance(owner) : nullptr;
  return position ? &doc().appearances_[*position] : nullptr;
}

TransformIntent* Document::mutable_transform(const Uuid& node) {
  auto* object = mutable_object_of(node);
  return object ? &object->transform : nullptr;
}

bool Document::can_attach(const Uuid& id, const std::optional<Uuid>& parent) const noexcept {
  // glTF node proxies hold only proxies and the reference's Gaussian Splat objects
  // (gaussian-splats.md section 11, GS-002), which live nowhere else.
  const auto* image = raster.find_image(id);
  const bool gltf_splat = image && image->splat && image->splat->gltf_mesh >= 0;
  const bool proxy = find_group(id) && find_group(id)->gltf_proxy;
  const auto* group = parent ? find_group(*parent) : nullptr;
  if (gltf_splat && !(group && group->gltf_proxy)) return false;
  if (group && (group->composition || (group->gltf_proxy && !gltf_splat && !proxy))) return false;
  if (parent) {
    if (find_instance(*parent) && !instance_modifier_child(*this, id))
      return false;
  }
  if (parent && find_blend(*parent) &&
      !blend_child(*this, id))
    return false;
  if(parent&&attachments.attachment_tag(*parent))return false;
  // A 3D Spline lives under a Group or an artboard and holds no children, so no
  // 2D-only consumer (Boolean, Blend, modifier, generator, Instance) receives it.
  if (parent && splines_3d.find(*parent)) return false;
  if (parent && !group && splines_3d.find(id)) return false;
  return object_of(id) != nullptr;
}

bool Document::attach(Uuid id, const HierarchyTarget& target) noexcept {
  if (!can_attach(id, target.parent)) return false;
  auto* siblings = mutable_children(target);
  if (!siblings || target.index > siblings->size()) return false;
  auto* object = mutable_object_of(id);
  if (!object) return false;
  object->parent = target.parent;
  (void)enroll_layout_item(id);
  siblings->insert(siblings->begin() + static_cast<std::ptrdiff_t>(target.index), std::move(id));
  if (target.parent)
    if (auto* blend = mutable_find<BlendIntent>(*target.parent))
      synchronize_blend_sources(*this, *blend);
  return true;
}

void Document::detach(const Uuid& id) noexcept {
  if (const auto parent = parent_of(id)) {
    if (auto* children = mutable_children(*parent)) std::erase(*children, id);
    if (auto* blend = mutable_find<BlendIntent>(*parent))
      synchronize_blend_sources(*this, *blend);
  } else {
    for (auto& board : artboards_) std::erase(board.children, id);
  }
}

Uuid Document::create_rectangle(Point center) { return create_rectangle(artboards_.front().id, center); }

Uuid Document::create_rectangle(const Uuid& artboard_id, Point center) {
  const auto* board = find_artboard(artboard_id);
  if (!board || !is_finite(center.x) || !is_finite(center.y)) return {};
  return create_rectangle({artboard_id, std::nullopt, board->children.size()},
                          TransformIntent{center});
}

Uuid Document::create_rectangle(const HierarchyTarget& target, TransformIntent transform) {
  return create_primitive(PrimitiveKind::rectangle, target, transform);
}

Uuid Document::create_text(const HierarchyTarget& target, TransformIntent transform) {
  const auto* board = find_artboard(target.artboard);
  if (!finite_transform(transform) || !board || board->locks.contains(LockScope::hierarchy) ||
      (target.parent && effective_lock(*target.parent, LockScope::hierarchy, true))) return {};
  TextIntent value;
  value.id = make_uuid_v7(); value.transform = transform;
  append(texts_, value);
  if (!attach(value.id, target)) { pop_back(texts_); return {}; }
  appearance.add_default_appearance(value.id, FillIntent{make_uuid_v7(), {34, 34, 34, 255}});
  mark_changed({value.id}, true);
  return value.id;
}

Uuid Document::create_group(const HierarchyTarget& target, TransformIntent transform,
                            std::string name) {
  const auto* board = find_artboard(target.artboard);
  if (!finite_transform(transform) || blank(name) || !board ||
      board->locks.contains(LockScope::hierarchy) ||
      (target.parent && effective_lock(*target.parent, LockScope::hierarchy, true))) return {};
  GroupIntent value;
  value.id = make_uuid_v7();
  value.name = std::move(name);
  value.transform = transform;
  append(groups_, value);
  if (!attach(value.id, target)) { pop_back(groups_); return {}; }
  mark_object_changed({value.id}, true);
  return value.id;
}

Uuid Document::create_instance(const Uuid& source, const HierarchyTarget& target,
                               TransformIntent transform) {
  const auto* board = find_artboard(target.artboard);
  if (!contains_node(source) || !finite_transform(transform) || !board ||
      board->locks.contains(LockScope::hierarchy) ||
      (target.parent && effective_lock(*target.parent, LockScope::hierarchy, true))) return {};
  InstanceIntent value;
  value.id = make_uuid_v7();
  value.source = source;
  value.transform = transform;
  append(instances_, value);
  if (!attach(value.id, target) || !finite()) {
    detach(value.id);
    pop_back(instances_);
    return {};
  }
  mark_changed({value.id}, true);
  return value.id;
}

bool Document::create_artboard_after(const Uuid& after, Uuid id, std::string name) {
  const auto found = std::ranges::find(artboards_, after, &ArtboardIntent::id);
  if (found == artboards_.end() || !is_uuid_v7(id.text()) || id == id_ ||
      find_artboard(id) || contains_node(id)) return false;
  ArtboardIntent created = *found;
  created.id = std::move(id);
  created.batch_selected = false;
  for (auto& setting : created.render_settings) setting.batch_selected = !setting.inactive;
  // The source's settings, never its content: duplicates copy that (copy_artboard_identity).
  created.children.clear(); created.output_camera.reset(); created.editorial.reset(); created.markers.clear();
  created.visibility = Visibility::on; created.locks = {};  // a new board starts visible and unlocked
  if (name.empty()) name = "Artboard " + std::to_string(artboards_.size() + 1);
  if (blank(name)) return false;
  created.name = std::move(name);
  const auto old_right = transform_point(affine_from(found->transform), {found->width, 0.0});
  created.transform.position.x = old_right.x + 128.0;
  created.transform.position.y = old_right.y;
  artboards_.write().insert(std::next(found), std::move(created));
  arrange_artboards();
  mark_changed({}, true);
  return true;
}

bool Document::rename_artboard(const Uuid& id, std::string name) {
  auto* found = find_id(artboards_, id);
  if (!found || blank(name) || found->name == name) return false;
  found->name = std::move(name);
  record_change({}, true, true, false);  // Only the canvas label (EvaluatedArtboard::name) shows it.
  return true;
}

bool Document::reorder_artboard(const Uuid& id, std::size_t index) noexcept {
  if (index >= artboards_.size()) return false;
  const auto found = std::ranges::find(artboards_, id, &ArtboardIntent::id);
  if (found == artboards_.end() || static_cast<std::size_t>(found - artboards_.begin()) == index) return false;
  auto moved = std::move(*found);
  artboards_.write().erase(found);
  artboards_.write().insert(artboards_.begin() + static_cast<std::ptrdiff_t>(index), std::move(moved));
  arrange_artboards();
  mark_changed({}, true);
  return true;
}

bool Document::resize_artboard(const Uuid& id, double width, double height,
                               ResizeAnchor anchor) noexcept {
  auto* found = find_id(artboards_, id);
  if (!found || !valid_artboard_settings(found->settings,width,height) ||
      (found->width == width && found->height == height)) return false;
  const auto old_anchor = transform_point(affine_from(found->transform),
                                          anchor_point(found->width, found->height, anchor));
  const auto new_anchor = transform_point(affine_from(found->transform),
                                          anchor_point(width, height, anchor));
  const Point next{found->transform.position.x + old_anchor.x - new_anchor.x,
                   found->transform.position.y + old_anchor.y - new_anchor.y};
  if (!is_finite(next.x) || !is_finite(next.y)) return false;
  found->transform.position = next;
  found->width = width;
  found->height = height;
  arrange_artboards();
  mark_changed({}, true);
  return true;
}

bool Document::fit_artboard(const Uuid& id, Rect page) {
  auto* board = find_id(artboards_, id);
  if (!board || !valid_artboard_settings(board->settings, page.width, page.height) ||
      board->locks.contains(LockScope::full_branch)) return false;
  if (page.x == 0.0 && page.y == 0.0 && page.width == board->width && page.height == board->height) return false;
  const auto to_canvas = affine_from(board->transform);
  const auto old_corner = transform_point(to_canvas, Point{});
  const auto new_corner = transform_point(to_canvas, Point{page.x, page.y});
  const Point next{board->transform.position.x + new_corner.x - old_corner.x,
                   board->transform.position.y + new_corner.y - old_corner.y};
  if (!is_finite(next.x) || !is_finite(next.y)) return false;

  std::unordered_set<Uuid> keyed_position;
  for (const auto& track : base_animation_tracks())
    if (track.property.starts_with("transform.position")) keyed_position.insert(track.owner);

  board->transform.position = next;
  board->width = page.width;
  board->height = page.height;
  // Children follow the board, so each moves back by the same amount and the artwork
  // stays put on the canvas. A plain Position stays readable; keys keep their values
  // through the input space, as hierarchy moves do.
  for (const auto& child : board->children) {
    if (maze_solution_transform_source(*this, child)) continue;
    auto* transform = mutable_transform(child);
    if (!transform) continue;
    if (transform->animation_space || !transform->prefixes.empty() || keyed_position.contains(child)) {
      auto space = transform->animation_space.value_or(std::array<double, 6>{1.0, 0.0, 0.0, 1.0, 0.0, 0.0});
      space[4] -= page.x;
      space[5] -= page.y;
      transform->animation_space = space;
    } else if (transform->affine) {
      (*transform->affine)[4] -= page.x;
      (*transform->affine)[5] -= page.y;
    } else {
      transform->position.x -= page.x;
      transform->position.y -= page.y;
    }
  }
  ++output_settings_revision_;
  arrange_artboards();
  mark_changed(board->children, true);  // named, so no cached branch keeps its old transform
  return true;
}

// Removes the collected nodes and releases every reference to them. Callers
// run their deletion guards and detach roots first.
void Document::erase_collected_nodes(std::vector<Uuid>& erased,
                                     const ErasedIds& contains_id) noexcept {
  erase_where(images_, [&](const auto& value) { return contains_id(erased, value.id); });
  erase_where(paint_layers_, [&](const auto& value) { return contains_id(erased, value.id); });
  erase_where(point_clouds_, [&](const auto& value) { return contains_id(erased, value.id); });
  erase_where(point_generators_, [&](const auto& value) { return contains_id(erased, value.id); });
  for (auto& cloud : point_clouds_) std::erase_if(cloud.effectors, [&](const auto& a) { return contains_id(erased, a.effector_id); });
  for (auto& generator : point_generators_) {
    for(auto* ref:{&generator.cloner_area_reference,&generator.cloner_path_reference,&generator.cloner_point_cloud_reference})
      if(*ref && contains_id(erased,**ref))ref->reset();
    std::erase_if(generator.effectors, [&](const auto& a) { return contains_id(erased, a.effector_id); });
  }
  for (auto& board : artboards_)
    if (board.output_camera && contains_id(erased, *board.output_camera)) board.output_camera.reset();
  erase_where(texts_, [&](const auto& value) { return contains_id(erased, value.id); });
  for (auto& group : groups_) if (group.particles_3d) for (auto* reference : {&group.particles_3d->target, &group.particles_3d->condition, &group.particles_3d->source})
    if (contains_id(erased, *reference)) *reference = Uuid{};
  for (auto& group : groups_) if (group.particles_3d)
    for (auto* objects : {&group.particles_3d->avoid_objects, &group.particles_3d->surface_objects, &group.particles_3d->form_objects})
      std::erase_if(*objects, [&](const Uuid& object) { return contains_id(erased, object); });
  erase_where(groups_, [&](const auto& value) { return contains_id(erased, value.id); });
  erase_where(instances_, [&](const auto& value) { return contains_id(erased, value.id); });
  erase_where(bends_, [&](const auto& value) { return contains_id(erased, value.id); });
  for (auto& bend:bends_) if (bend.slice_extend.cutters && contains_id(erased,*bend.slice_extend.cutters))
    bend.slice_extend.cutters.reset();
  erase_where(booleans_, [&](const auto& value) { return contains_id(erased, value.id); });
  erase_where(blends_, [&](const auto& value) { return contains_id(erased, value.id); });
  erase_where(generate_modifiers_, [&](const auto& value) { return contains_id(erased, value.id); });
  erase_where(effectors_, [&](const auto& value) { return contains_id(erased, value.id); });
  erase_where(fields_, [&](const auto& value) { return contains_id(erased, value.id); });
  erase_where(physics_forces_, [&](const auto& value) { return contains_id(erased, value.id); });
  erase_where(physics_constraints_, [&](const auto& value) { return contains_id(erased, value.id); });
  masks.erase_references([&](const Uuid& id) { return contains_id(erased, id); });
  for (auto& text : texts_) std::erase_if(text.effectors, [&](const auto& a) { return contains_id(erased, a.effector_id); });
  for (auto& blend : blends_) std::erase_if(blend.effectors, [&](const auto& a) { return contains_id(erased, a.effector_id); });
#include "field_layer_reference_cleanup.inc"
#include "halftone_reference_cleanup.inc"
  erase_where(primitives_, [&](const auto& value) { return contains_id(erased, value.id); });
  erase_where(paths_, [&](const auto& value) { return contains_id(erased, value.id); });
  erase_where(splines_3d_, [&](const auto& value) { return contains_id(erased, value.id); });
  for (auto& path : paths_) for (auto& contour : path.contours) for (auto& anchor : contour.anchors)
    if (anchor.binding && contains_id(erased, anchor.binding->controller)) anchor.binding.reset();
  const auto clear_material_references = [&](AppearanceEntry& entry) {
    for (auto* source : {&entry.material.sdf_source, &entry.material.pattern_source,
                         &entry.material.curvature_source, &entry.material.thickness_source})
      if (*source && contains_id(erased, **source)) source->reset();
    std::erase_if(entry.material.curvature_occluders, [&](const Uuid& id) { return contains_id(erased, id); });
  };
  for (auto& record : appearances_)
    for (auto& entry : record.base_entries) clear_material_references(entry);
  for (auto& definition : style_definitions_)
    for (auto& entry : definition.entries) clear_material_references(entry);
  ropes_.erase_if([&](const auto& r) { return contains_id(erased, r.owner); });
  fluids_.erase_if([&](const auto& f) { return contains_id(erased, f.owner); });
  for (auto& f : fluids_) if (f.source && contains_id(erased, *f.source)) f.source.reset();
  rigid_bodies_.erase_if([&](const auto& body) { return contains_id(erased, body.owner); });
  solids_.erase_if([&](const auto& solid) { return contains_id(erased, solid.owner); });
  planes_.erase_if([&](const auto& plane) { return contains_id(erased, plane.owner); });
  area_lights_.erase_if([&](const auto& light) { return contains_id(erased, light.owner); });
  layers_3d_.erase_if([&](const auto& layer) { return contains_id(erased, layer.owner); });
  motion_tracking.erase_owners(erased);
  object_constraints.erase_references([&](const Uuid& id) { return contains_id(erased, id); });
  custom_properties.erase_references([&](const Uuid& id) { return contains_id(erased, id); });
  rig_symmetry.erase_references([&](const Uuid& id) { return contains_id(erased, id); });
  characters.erase_references([&](const Uuid& id) { return contains_id(erased, id); });
  for (auto& layer : layers_3d_)
    if (layer.environment_image && contains_id(erased, *layer.environment_image)) layer.environment_image.reset();
  this->appearance.erase_appearances(erased);
#include "path_blur_reference_cleanup.inc"
  for (auto& blend : blends_) {
    if (blend.spine && contains_id(erased, *blend.spine)) {
      blend.spine.reset();
      blend.align = BlendAlign::page;
      erased.push_back(blend.id);
    }
  }
}

bool Document::erase_nodes(const std::vector<Uuid>& roots) noexcept {
  const auto selected = hierarchy_roots(roots);
  if (selected.empty()) return false;
  for (const auto& root : selected) if (effective_lock(root, LockScope::hierarchy) ||
      (find_group(root) && find_group(root)->gltf_proxy)) return false;
  std::vector<Uuid> erased;
  auto collect = [&](auto&& self, const Uuid& id) -> void {
    if (const auto* children = children_of(id)) for (const auto& child : *children) self(self, child);
    erased.push_back(id);
  };
  for (const auto& root : selected) collect(collect, root);
  // The ancestors that stay lose a descendant. They are named as changed below, as a move
  // names them: an erased id has no parent afterwards, so nothing else leads from it to them.
  std::vector<Uuid> ancestors;
  std::unordered_set<Uuid> ancestor_ids;
  for (const auto& root : selected) {
    for (auto cursor = parent_of(root); cursor; cursor = parent_of(*cursor)) {
      // A chain is recorded whole: from a known ancestor up, it is already there.
      if (!ancestor_ids.insert(*cursor).second) break;
      ancestors.push_back(*cursor);
    }
  }
  const bool unrendered = std::ranges::all_of(erased, [&](const Uuid& id) { return unrendered_object(*this, id) != UnrenderedObject::none; });
  // Shadows the linear helper so every pass below, including the shared cleanup
  // includes, tests erase membership in O(1): large deletions stay O(N + E).
  const ErasedIds contains_id{erased};
#include "instance_reference_deletion_guard.inc"
  if (!physics.release_hinge_owners(erased)) return false;
  attachment_tags_.erase_if([&](const auto& tag){return contains_id(erased,tag.owner);});
  for (const auto& root : selected) detach(root);
  erase_collected_nodes(erased, contains_id);
  // A deleted drawing's exposures become gaps in its Drawing Layer.
  for (auto& group : groups_) if (group.drawing_sheet) {
    std::erase_if(group.drawing_sheet->exposures, [&](const auto& e) { return contains_id(erased, e.drawing); });
    std::erase_if(group.drawing_sheet->library_links, [&](const auto& l) { return contains_id(erased, l.drawing); });
    for (auto& take : group.drawing_sheet->takes)
      std::erase_if(take.exposures, [&](const auto& e) { return contains_id(erased, e.drawing); });
    std::erase_if(group.drawing_sheet->roles, [&](const auto& r) { return contains_id(erased, r.drawing); });
    if (contains_id(erased, group.drawing_sheet->show)) group.drawing_sheet->show = {};
    if (auto& chart = group.drawing_sheet->mouth_chart) {
      for (auto& phoneme : chart->phonemes) if (contains_id(erased, phoneme.drawing)) phoneme.drawing = {};
      if (contains_id(erased, chart->dialogue)) chart->dialogue = {};
    }
  }
  prune_animation_layers();
  prune_animation_clips();
  std::erase_if(mutable_animation_tracks(), [&](const auto& track) {
    return !contains_node(track.owner) && !appearance.find_style_definition(track.owner) &&
           !find_artboard(track.owner) && !swatches.find_swatch(track.owner) &&
           !surface_materials.find(track.owner) && !find_animation_layer(track.owner) &&
           !find_animation_clip(track.owner);
  });
  std::vector<Uuid> changed = std::move(erased);
  changed.insert(changed.end(), ancestors.begin(), ancestors.end());
  if (unrendered) record_change(std::move(changed), true, true, false);
  else mark_changed(std::move(changed), true);
  return true;
}

bool Document::erase_artboard(const Uuid& id) noexcept {
  if (artboards_.size() <= 1) return false;
  auto found = std::ranges::find(artboards_, id, &ArtboardIntent::id);
  if (found == artboards_.end()) return false;
  std::vector<Uuid> erased;
  auto collect = [&](auto&& self, const Uuid& node) -> void {
    if (const auto* children = children_of(node)) {
      for (const auto& child : *children) self(self, child);
    }
    erased.push_back(node);
  };
  for (const auto& root : found->children) collect(collect, root);
  // Shadows the linear helper so every pass below, including the shared cleanup
  // includes, tests erase membership in O(1): large deletions stay O(N + E).
  const ErasedIds contains_id{erased};
  for (const auto& group : groups_)
    if (group.composition && group.composition->source == id && !contains_id(erased, group.id)) return false;
#include "instance_reference_deletion_guard.inc"
  if (!physics.release_hinge_owners(erased)) return false;
  attachment_tags_.erase_if([&](const auto& tag){return contains_id(erased,tag.owner);});
  erase_collected_nodes(erased, contains_id);
  physics_worlds_.erase_if([&](const auto& world) { return world.artboard == id; });
  artboards_.write().erase(found);
  arrange_artboards();
  prune_animation_layers();
  prune_animation_clips();
  std::erase_if(mutable_animation_tracks(), [&](const auto& track) {
    return !contains_node(track.owner) && !appearance.find_style_definition(track.owner) &&
           !find_artboard(track.owner) && !swatches.find_swatch(track.owner) &&
           !surface_materials.find(track.owner) && !find_animation_layer(track.owner) &&
           !find_animation_clip(track.owner);
  });
  mark_changed(erased, true);
  return true;
}

bool Document::replace_artboard(ArtboardIntent replacement) noexcept {
  auto* found = find_id(artboards_, replacement.id);
  if (!found || replacement.children != found->children) return false;
  const bool resized = found->width != replacement.width || found->height != replacement.height ||
                      found->transform.position != replacement.transform.position;
  *found = std::move(replacement);
  if (resized) arrange_artboards();
  validation_required_ = true;
  mark_changed({}, true);
  return true;
}

bool Document::set_visibility(const std::vector<Uuid>& ids, Visibility value) {
  if (ids.empty()) return false;
  for (const auto& id : ids) if (!contains_node(id)) return false;
  bool changed = false;
  for (const auto& id : ids) {
    auto* object = mutable_object_of(id);
    changed |= object->visibility != value;
    object->visibility = value;
  }
  if (changed) mark_object_changed(ids);
  return changed;
}

bool Document::set_locks(const std::vector<Uuid>& ids, LockScopes value) {
  if (ids.empty()) return false;
  for (const auto& id : ids) if (!contains_node(id)) return false;
  bool changed = false;
  for (const auto& id : ids) {
    auto* object = mutable_object_of(id);
    changed |= object->locks != value;
    object->locks = value;
  }
  if (changed) record_change(ids, false, true, false);  // Evaluation never reads locks.
  return changed;
}
const std::vector<PointGeneratorIntent>& Document::point_generators() const noexcept { return point_generators_; }
const std::vector<NodeGraphTag>& Document::node_groups() const noexcept { return node_groups_; }

}  // namespace vecto::core
