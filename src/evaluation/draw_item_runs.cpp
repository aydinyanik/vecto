#include "draw_item_runs.hpp"
#include "vecto/core/maze_solution_space.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/physics_family.hpp"
#include "vecto/core/eval_context.hpp"

#include <algorithm>
#include <iterator>

namespace vecto::core {
namespace {

bool translatable_entry(const EvaluatedAppearanceEntry& entry) noexcept {
  return !entry.blend_paint && !entry.perspective_stroke && !entry.material_mesh &&
      entry.sdf_sources.empty();
}

// Solid paint never samples its mapping; any other entry maps in world space.
bool world_mapped(const EvaluatedAppearanceEntry& entry) noexcept {
  return entry.material.type != FillMaterialType::solid || entry.path_length_material;
}

void translate_mappings(EvaluatedAppearanceProgram& program, Point offset) {
  if (std::ranges::none_of(program.view(), world_mapped)) return;
  for (auto& entry : program.edit()) {
    entry.mapping_world.tx += offset.x;
    entry.mapping_world.ty += offset.y;
  }
}

Rect translated(Rect value, Point offset) noexcept {
  return {value.x + offset.x, value.y + offset.y, value.width, value.height};
}

bool zero(Point offset) noexcept { return offset.x == 0.0 && offset.y == 0.0; }

// A Cloner whose clones follow from its own intent alone: no referenced area, path or
// point cloud, no Fields, no physics, and only Effectors whose output ignores where
// the Cloner sits (Plain, Random and Step, without Fields or time offsets, in member
// or distribution space). Its output moves with it (INSTANCE-002 shared replays).
bool placement_free_cloner(const Document& document, const GenerateModifierIntent& cloner) {
  if (cloner.kind != GenerateModifierKind::cloner || point_generation_reference(cloner) ||
      !cloner.field_assignments.empty() || document.physics.rigid_body(cloner.id) ||
      document.physics.physics_bake(cloner.id) ||
      (cloner.draw_order != GeneratedDrawOrder::automatic && cloner.draw_order != GeneratedDrawOrder::reverse))
    return false;
  return std::ranges::all_of(cloner.cloner_effectors, [&](const EffectorAssignment& assignment) {
    const auto* effector = document.find_effector(assignment.effector_id);
    return effector && effector->fields.empty() && effector->channels.time_offset == 0.0 &&
        (effector->kind == EffectorKind::plain || effector->kind == EffectorKind::random ||
         effector->kind == EffectorKind::step) &&
        (effector->transform_space == GeneratedMemberTransformSpace::member ||
         effector->transform_space == GeneratedMemberTransformSpace::distribution);
  });
}

}  // namespace

bool translatable_draw_item(const DrawItem& item) noexcept {
  const auto plain_style = [](const EvaluatedStyleProgram& style) {
    return style.effects.empty() && std::ranges::all_of(style.entries.view(), translatable_entry);
  };
  // Node rules decide which modifiers move with their output (translatable_node);
  // a mapping's world frame moves too, a perspective one cannot.
  return std::ranges::none_of(item.modifier_mappings, [](const ModifierMapping& mapping) { return mapping.projective.has_value(); }) &&
      !item.perspective_source_path && !item.perspective_source_item &&
      !item.perspective_source_to_world && item.appearance_layers.empty() &&
      std::ranges::all_of(item.appearance_program.view(), translatable_entry) &&
      std::ranges::all_of(item.style_program.view(), plain_style) &&
      !item.particle_instance &&
      !item.particle_paint && !item.particle_batch && !item.particle_pose && !item.spatial_card &&
      !item.halftone_mark && !item.knife_piece_owner && !item.continuous_blend_owner &&
      !item.paint_raster && !item.filter_input && !item.composition_input && !item.maze_solution &&
      std::ranges::none_of(item.composite_scopes, &ObjectCompositeScope::particle_source_plane);
}

bool translatable_node(const Document& document, const Uuid& node) {
  const auto* object = document.object_of(node);
  if (!object || !object->node_graphs.empty() || document.point_source(node) ||
      document.physics.find_physics_force(node) || document.physics.fluid(node) ||
      maze_solution_transform_source(document, node))
    return false;
  if (const auto* group = document.find_group(node))
    return !group->dimension && !group->filter_layer && !group->recording && !group->perspective &&
        !group->editorial && !group->composition && !group->camera && !group->alembic &&
        !group->alembic_proxy && !group->bone;
  // Field layers sample where the Text is and which clone it is in.
  if (const auto* text = document.find_text(node))
    return text->effectors.empty() && !text->path_binding && text->field_assignments.empty();
  // An Image's layers pick its file by clone.
  if (const auto* image = document.raster.find_image(node)) return !image->video && image->field_assignments.empty();
  if (const auto* generate = document.find_generate_modifier(node)) return placement_free_cloner(document, *generate);
  // An Effector draws nothing itself; the Cloner it drives decides (placement_free_cloner).
  if (document.find_effector(node)) return true;
  // Field layers sample where the shape is, so a moved source re-evaluates.
  if (const auto* primitive = document.find_primitive(node)) return primitive->field_assignments.empty();
  return document.find_path(node) != nullptr;
}

void translate_draw_item(DrawItem& item, Point offset) {
  item.world_matrix.tx += offset.x;
  item.world_matrix.ty += offset.y;
  item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
  item.transformed_bounds = translated(item.transformed_bounds, offset);
  item.visual_bounds = translated(item.visual_bounds, offset);
  for (auto& scope : item.composite_scopes)
    if (scope.clip || scope.shape_clip) {
      scope.clip_to_world.tx += offset.x;
      scope.clip_to_world.ty += offset.y;
    }
  for (auto& mapping : item.modifier_mappings) {
    mapping.host_world.tx += offset.x;
    mapping.host_world.ty += offset.y;
  }
  for (auto& occurrence : item.clone_occurrences) {
    occurrence.source_to_world.tx += offset.x;
    occurrence.source_to_world.ty += offset.y;
  }
  if (item.instance_placements) {
    auto placements = *item.instance_placements;
    for (auto& placement : placements) {
      placement.source_to_instance.tx += offset.x;
      placement.source_to_instance.ty += offset.y;
    }
    item.instance_placements = std::make_shared<const InstancePlacements>(std::move(placements));
  }
  translate_mappings(item.appearance_program, offset);
  if (std::ranges::any_of(item.style_program.view(), [](const EvaluatedStyleProgram& style) {
        return std::ranges::any_of(style.entries.view(), world_mapped);
      }))
    for (auto& style : item.style_program.edit()) translate_mappings(style.entries, offset);
}

void translate_proxy(ManipulationProxy& proxy, Point offset) {
  proxy.world_matrix.tx += offset.x;
  proxy.world_matrix.ty += offset.y;
  for (auto& mapping : proxy.modifier_mappings) {
    mapping.host_world.tx += offset.x;
    mapping.host_world.ty += offset.y;
  }
}

std::optional<Point> translation_between(AffineTransform from, AffineTransform to) noexcept {
  if (from.a != to.a || from.b != to.b || from.c != to.c || from.d != to.d) return std::nullopt;
  return Point{to.tx - from.tx, to.ty - from.ty};
}

DrawItemRuns::DrawItemRuns(std::vector<DrawItem> items) {
  if (!items.empty()) runs_.push_back({EvaluatedSharedVector<DrawItem>(std::move(items)), {}});
}

bool DrawItemRuns::empty() const noexcept {
  return std::ranges::all_of(runs_, [](const DrawItemRun& run) { return run.items.empty(); });
}

std::size_t DrawItemRuns::size() const noexcept {
  std::size_t count{};
  for (const auto& run : runs_) count += run.items.size();
  return count;
}

void DrawItemRuns::append(DrawItemRuns other) {
  if (runs_.empty()) { runs_ = std::move(other.runs_); return; }
  runs_.insert(runs_.end(), std::make_move_iterator(other.runs_.begin()),
               std::make_move_iterator(other.runs_.end()));
}

DrawItemRuns DrawItemRuns::translated(Point offset) const {
  auto result = *this;
  if (!zero(offset))
    for (auto& run : result.runs_) run.offset = {run.offset.x + offset.x, run.offset.y + offset.y};
  return result;
}

std::vector<DrawItem>& DrawItemRuns::edit() {
  if (runs_.size() != 1 || !zero(runs_.front().offset)) {
    std::vector<DrawItem> items;
    std::move(*this).move_into(items);
    runs_.assign(1, {EvaluatedSharedVector<DrawItem>(std::move(items)), {}});
  }
  return runs_.front().items.edit();
}

void DrawItemRuns::move_into(std::vector<DrawItem>& target) && {
  const auto movable = [](const DrawItemRun& run) {
    return !run.items.shared() && zero(run.offset);
  };
  if (runs_.size() == 1 && target.empty() && movable(runs_.front()) &&
      target.capacity() < runs_.front().items.size()) {
    target.swap(runs_.front().items.edit());
    runs_.clear();
    return;
  }
  target.reserve(target.size() + size());
  for (auto& run : runs_) {
    if (run.items.empty()) continue;
    if (movable(run)) {
      auto& items = run.items.edit();
      target.insert(target.end(), std::make_move_iterator(items.begin()),
                    std::make_move_iterator(items.end()));
      continue;
    }
    copy_draw_items({&run, 1}, {}, target);
  }
  runs_.clear();
}

void copy_draw_items(std::span<const DrawItemRun> runs, Point offset, std::vector<DrawItem>& target) {
  std::size_t count{};
  for (const auto& run : runs) count += run.items.size();
  target.reserve(target.size() + count);
  for (const auto& run : runs) {
    const auto first = target.size();
    const auto& items = run.items.view();
    target.insert(target.end(), items.begin(), items.end());
    const Point moved{run.offset.x + offset.x, run.offset.y + offset.y};
    if (!zero(moved))
      for (auto index = first; index < target.size(); ++index)
        translate_draw_item(target[index], moved);
  }
}

std::vector<DrawItem> DrawItemRuns::take() && {
  std::vector<DrawItem> items;
  std::move(*this).move_into(items);
  return items;
}

}  // namespace vecto::core
