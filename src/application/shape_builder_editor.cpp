#include "vecto/core/base_paint.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/perspective.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {

ActionResult success(std::string message = {}) { return {true, std::move(message)}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }

std::shared_ptr<const CanonicalPath> shape_builder_source_path(
    const Document& document, const Uuid& source, std::shared_ptr<const CanonicalPath> world_path) {
  if (perspective_ancestor(document, source, PerspectiveRole::plane)) {
    const auto forward = perspective_object_mapping(document, source);
    const auto inverse_world = forward ? forward->inverted() : std::nullopt;
    return inverse_world ? project_perspective_path(world_path, *inverse_world) : nullptr;
  }
  const auto world = document.world_matrix(source);
  const auto inverse_world = world ? inverse(*world) : std::nullopt;
  return inverse_world ? transform_canonical_path(world_path, *inverse_world) : nullptr;
}

// `sampled` is the evaluated document the plan's world geometry came from: its
// current-frame mapping returns the remainder to the source's local space, where
// the retained transform tracks map it back to the same world position.
std::optional<PathIntent> remainder_path(const Document& document, const Document& sampled,
                                         const ShapeBuilderSource& source,
                                         const CanonicalPath& world_path) {
  const auto local = shape_builder_source_path(sampled, source.id,
      std::make_shared<const CanonicalPath>(world_path));
  if (!local || local->elements.empty()) return std::nullopt;
  if (const auto* path = document.find_path(source.id)) {
    auto replacement = *path;
    replacement.contours = editable_path_from_canonical(
        *local, path->id, path->name, path->transform, path->parent, path->children).contours;
    return replacement;
  }
  if (const auto* primitive = document.find_primitive(source.id)) {
    auto replacement = editable_path_from_canonical(
        *local, primitive->id, primitive->name, primitive->transform,
        primitive->parent, primitive->children);
    static_cast<VectoObjectIntent&>(replacement) = *primitive;
    return replacement;
  }
  return std::nullopt;
}

bool replace_source_with_path(Document& document, const Uuid& id,
                              PathIntent replacement) {
  if (document.find_path(id)) return document.replace_path(id, std::move(replacement));
  return document.replace_with_path(id, std::move(replacement));
}

}  // namespace

ActionResult PathCommands::commit_shape_builder(
    ShapeBuilderMode mode, const std::vector<ShapeBuilderRegion>& regions,
    std::uint64_t expected_document_revision) {
  if (editor_.session_.transaction) return failure("finish the active edit before confirming Shape Builder");
  if (editor_.session_.document.mutation_revision() != expected_document_revision)
    return failure("Shape Builder sources changed; start the session again");
  if (regions.empty()) return failure("Paint at least one Shape Builder region before confirming");
  if (regions.size() > kMaxShapeBuilderGestureRegions)
    return failure("Shape Builder gestures are limited to 64 regions");

  auto prepared = prepare_shape_builder(editor_.session_.document, editor_.evaluation_.evaluator().scene(), editor_.session_.selection.ordered);
  if (!prepared.plan) return failure(prepared.message);
  auto& plan = *prepared.plan;
  if (plan.document_revision != expected_document_revision)
    return failure("Shape Builder sources changed; start the session again");

  auto selected_geometry = combine_shape_builder_regions(regions);
  if (!selected_geometry || selected_geometry->elements.empty())
    return failure("No Shape Builder region was selected");
  if (regions.size() > 1) {
    std::vector<std::shared_ptr<const CanonicalPath>> operands;
    operands.reserve(regions.size());
    for (const auto& region : regions) if (region.geometry)
      operands.push_back(region.geometry);
    const auto united_regions = evaluate_boolean_paths(operands, BooleanMode::union_);
    if (!united_regions.path || united_regions.warning)
      return failure(united_regions.warning.value_or(
          "Shape Builder could not combine the selected regions"));
    selected_geometry = united_regions.path;
  }

  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  std::optional<Uuid> result_id;
  if (mode != ShapeBuilderMode::erase) {
    const auto primary_source = std::ranges::find(
        plan.sources, plan.primary, &ShapeBuilderSource::id);
    const auto* primary_transform = candidate.transform_of(plan.primary);
    const auto primary_world = perspective_object_mapping(candidate, plan.primary);
    const auto primary_inverse = primary_world ? primary_world->inverted() : std::nullopt;
    const auto* board = candidate.find_artboard(plan.artboard);
    const auto* siblings = plan.parent ? candidate.children_of(*plan.parent)
                                      : (board ? &board->children : nullptr);
    if (primary_source == plan.sources.end() || !primary_transform || !primary_inverse ||
        !board || !siblings)
      return failure("Shape Builder primary source is unavailable");
    const auto primary_position = std::ranges::find(*siblings, plan.primary);
    if (primary_position == siblings->end())
      return failure("Shape Builder primary source left its hierarchy");
    const std::size_t insertion = static_cast<std::size_t>(primary_position - siblings->begin());
    const auto local = shape_builder_source_path(candidate, plan.primary, selected_geometry);
    if (!local || local->elements.empty())
      return failure("Shape Builder result could not be transformed to source space");
    const auto intent = editable_path_from_canonical(
        *local, make_uuid_v7(), "Shape Builder", *primary_transform, plan.parent, {});
    const Uuid created = candidate.create_path(
        {plan.artboard, plan.parent, insertion}, intent.transform, intent.contours);
    if (created.text().empty()) return failure("Shape Builder result could not be inserted");
    const auto* initial = base_stroke_entry(candidate, created);
    const Uuid initial_stroke = initial ? initial->id : Uuid{};
    const AppearanceTarget target{AppearanceOwnerKind::base, created};
    // Prepend in reverse order so the new entry is the first matching kind for
    // apply_appearance_entry, which copies all authored settings with independent IDs.
    for (auto source = primary_source->result_appearance.rbegin();
         source != primary_source->result_appearance.rend(); ++source) {
      auto source_entry = *source;
      // A boundary stroke becomes a fill; path-length material is stroke-only.
      if (primary_source->kind == ShapeBuilderSourceKind::boundary) {
        source_entry.path_length_material.reset();
      }
      const Uuid entry = candidate.appearance.add_appearance_entry(target, source_entry.kind, 0);
      if (entry.text().empty())
        return failure("Shape Builder result appearance could not be created");
      (void)candidate.appearance.apply_appearance_entry(created, source_entry);
    }
    if (!initial_stroke.text().empty() &&
        !candidate.appearance.delete_appearance_entry(target, initial_stroke))
      return failure("Shape Builder result default stroke could not be removed");
    if (!candidate.rename_node(created, "Shape Builder"))
      return failure("Shape Builder result could not be named");
    result_id = created;
  }

  std::vector<Uuid> survivors;
  if (mode != ShapeBuilderMode::create) {
    for (const auto& source : plan.sources) {
      if (!source.destructive_editable) {
        if (candidate.contains_node(source.id)) survivors.push_back(source.id);
        continue;
      }
      const auto remainder = evaluate_boolean_paths(
          {source.world_path, selected_geometry}, BooleanMode::difference);
      if (!remainder.path || remainder.warning)
        return failure(remainder.warning.value_or(
            "Shape Builder returned invalid remainder geometry"));
      if (remainder.path->elements.empty()) {
        if (!candidate.erase_nodes({source.id}))
          return failure("Shape Builder could not remove an empty source");
        continue;
      }
      auto replacement = remainder_path(candidate, editor_.session.evaluated_document(),
                                        source, *remainder.path);
      if (!replacement || !replace_source_with_path(candidate, source.id,
                                                     std::move(*replacement)))
        return failure("Shape Builder could not publish a source remainder");
      survivors.push_back(source.id);
    }
  }

  if (!result_id && candidate == editor_.session_.document)
    return failure("No Shape Builder region changed the sources");
  editor_.session_.document = std::move(candidate);
  if (result_id) {
    editor_.session_.selection.ordered = {*result_id};
    editor_.session_.selection.primary = *result_id;
  } else {
    editor_.session_.selection.ordered = std::move(survivors);
    editor_.session_.selection.primary = editor_.session_.selection.ordered.empty()
        ? std::nullopt : std::optional<Uuid>{editor_.session_.selection.ordered.back()};
  }
  editor_.session_.selection.range_anchor = editor_.session_.selection.primary;
  editor_.session_.selected_effect.reset();
  editor_.session_.path_components.clear();
  editor_.session_.primary_path_component.reset();
  editor_.repair_selection();
  editor_.evaluate();
  const std::string label = mode == ShapeBuilderMode::intersect
      ? "Intersect shape regions" : mode == ShapeBuilderMode::create
      ? "Create shape from regions" : "Erase shape regions";
  editor_.push_history(label, before);
  return success(label);
}

}  // namespace vecto::core
