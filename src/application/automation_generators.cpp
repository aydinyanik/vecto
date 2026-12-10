#include "layout_editor.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/layout.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/selection_object.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <array>
#include <tuple>
#include <unordered_map>

// API-008: generators over explicit targets through the desktop's creation, Convert menu,
// Point Generator and Layout commands (docs/slices/API-008-generators.md).
namespace vecto::core {
namespace {
enum class Family { blend, boolean, point_generator, point_cloud, layout, generate, particle_graph };
struct Entry final {
  CreationCatalogEntry public_entry;
  Family family{};
  std::size_t index{};  // Boolean operation or Generate modifier kind
};

const std::vector<Entry>& entries() {
  static const std::vector<Entry> catalog = [] {
    std::vector<Entry> result;
    result.push_back({{"blend", "Blend", "blend", true, {}}, Family::blend, 0});
    // The Live Boolean quick actions, in BooleanMode order (Union is also API-006's live_boolean).
    static constexpr std::array<std::pair<const char*, const char*>, 6> operations{{{"union", "Unite"},
        {"difference", "Subtract"}, {"intersection", "Intersect"}, {"xor", "Exclude"}, {"compound", "Compound"},
        {"punch", "Punch"}}};
    for (std::size_t i = 0; i < operations.size(); ++i)
      result.push_back({{std::string("boolean.") + operations[i].first, operations[i].second, "boolean", true, {}},
                        Family::boolean, i});
    result.push_back({{"point_generator", "Point Generator", "point", false, {}}, Family::point_generator, 0});
    result.push_back({{"point_cloud", "Point Cloud", "point", false, {}}, Family::point_cloud, 0});
    result.push_back({{"layout", "Layout", "layout", true, {}}, Family::layout, 0});
    // The desktop's generator entries outside the Generate menu (that menu is API-006's catalog).
    static constexpr std::array generators{GenerateModifierKind::packing, GenerateModifierKind::automata,
        GenerateModifierKind::circle_packing, GenerateModifierKind::image_trace, GenerateModifierKind::halftone,
        GenerateModifierKind::speed_lines, GenerateModifierKind::repeat, GenerateModifierKind::transform,
        GenerateModifierKind::maze, GenerateModifierKind::maze_solution, GenerateModifierKind::morph,
        GenerateModifierKind::point_loom, GenerateModifierKind::trail, GenerateModifierKind::edge_highlight,
        GenerateModifierKind::minimum_spanning_tree, GenerateModifierKind::shortest_path,
        GenerateModifierKind::space_colonization, GenerateModifierKind::diffusion_limited_aggregation,
        GenerateModifierKind::differential_growth, GenerateModifierKind::physarum, GenerateModifierKind::eden_growth,
        GenerateModifierKind::particle_system, GenerateModifierKind::bezier_handles, GenerateModifierKind::puzzle};
    for (const auto kind : generators) {
      const auto name = std::string(generate_modifier_kind_name(kind));
      result.push_back({{"modifier.generate." + name, name, "generator", true, {}}, Family::generate,
                        static_cast<std::size_t>(kind)});
    }
    // API-043: Create Particle System (the owner with its starter graph).
    result.push_back({{"particle_system.graph", "Particle System (Starter Graph)", "generator", true, {}},
                      Family::particle_graph, 0});
    return result;
  }();
  return catalog;
}

ActionResult run(CreationCommands& creation, const Entry& entry, CreationMode mode) {
  switch (entry.family) {
    case Family::blend: return creation.create_blend(mode);
    case Family::boolean: return creation.create_boolean(mode, static_cast<BooleanMode>(entry.index));
    case Family::point_generator: return creation.create_point_generator(mode);
    case Family::point_cloud: return creation.create_point_cloud(mode);
    case Family::layout: return creation.create_node(NodeKind::layout, mode);
    case Family::generate: return creation.create_generate(static_cast<GenerateModifierKind>(entry.index), mode);
    case Family::particle_graph: return creation.create_generate(GenerateModifierKind::particle_system, mode, true);
  }
  return {false, "Unknown generator kind"};
}

using Nodes = std::unordered_map<std::string_view, Uuid>;
Nodes node_index(const Document& document) {
  Nodes nodes;  // existing nodes only, so untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  return nodes;
}

std::vector<Uuid> resolve(const Nodes& nodes, std::span<const std::string> targets,
                          std::vector<PropertyTargetRefusal>& refused) {
  std::vector<Uuid> ids;
  for (const auto& text : targets) {
    const auto found = nodes.find(text);
    if (found == nodes.end()) { refused.push_back({text, {}, "not_found"}); continue; }
    if (std::ranges::find(ids, found->second) != ids.end()) { refused.push_back({text, {}, "duplicate"}); continue; }
    ids.push_back(found->second);
  }
  return ids;
}

// A catalog-style id (API-006 and generator catalog naming) and the generator's mode.
std::pair<std::string, std::optional<std::string>> kind_of(const Document& document, const Uuid& id) {
  // Modes use the shared catalog's tokens for cloner.distribution, blend.spacing_mode and boolean.mode.
  if (const auto* generate = document.find_generate_modifier(id)) {
    static constexpr std::array distributions{"grid", "radial", "path", "point-cloud"};
    if (generate->kind == GenerateModifierKind::cloner)
      return {"cloner", distributions[static_cast<std::size_t>(generate->cloner_distribution)]};
    return {"modifier.generate." + std::string(generate_modifier_kind_name(generate->kind)), std::nullopt};
  }
  if (const auto* blend = document.find_blend(id)) {
    static constexpr std::array spacing{"smooth-color", "specified-distance", "specified-steps"};
    return {"blend", spacing[static_cast<std::size_t>(blend->spacing_mode)]};
  }
  if (const auto* boolean = document.find_boolean(id)) {
    static constexpr std::array operations{"union", "difference", "intersection", "xor", "compound", "punch"};
    return {"live_boolean", operations[static_cast<std::size_t>(boolean->mode)]};
  }
  if (document.find_point_generator(id)) return {"point_generator", std::nullopt};
  if (document.find_point_cloud(id)) return {"point_cloud", std::nullopt};
  if (const auto* group = document.find_group(id)) {
    static constexpr std::array modes{"anchored", "row", "column", "grid", "wrap"};
    if (group->layout) return {"layout", modes[static_cast<std::size_t>(group->layout->settings.mode)]};
    if (group->pattern) return {"pattern", std::nullopt};
    if (group->live_paint) return {"live_paint", std::nullopt};
  }
  return {};
}

bool is_variant(GeneratorEditKind kind) {
  return kind == GeneratorEditKind::add_variant || kind == GeneratorEditKind::duplicate_variant ||
      kind == GeneratorEditKind::rename_variant || kind == GeneratorEditKind::remove_variant;
}
}  // namespace

GeneratorOutput generator_output(const Document& document, const EvaluatedScene& scene, const Uuid& id) {
  GeneratorOutput output;
  const auto belongs = [&](const Uuid& node) {
    for (std::optional<Uuid> cursor{node}; cursor; cursor = document.parent_of(*cursor))
      if (*cursor == id) return true;
    return false;
  };
  for (const auto& item : scene.items) {
    if (!item.paint_visible || (!belongs(item.owner) && !belongs(item.source))) continue;
    ++output.items;
    if (!item.transformed_bounds.empty())
      output.bounds = output.bounds ? united(*output.bounds, item.transformed_bounds) : item.transformed_bounds;
  }
  if (const auto found = scene.point_sources.find(id); found != scene.point_sources.end() && found->second) {
    output.points = found->second->points.size();
    output.warning = found->second->warning;
  }
  return output;
}

std::span<const CreationCatalogEntry> AutomationCommands::generator_catalog() {
  static const auto public_entries = [] {
    std::vector<CreationCatalogEntry> result;
    for (const auto& entry : entries()) result.push_back(entry.public_entry);
    return result;
  }();
  return public_entries;
}

HierarchyReceipt AutomationCommands::create_generator(const AutomationState& expected, const CreateRequest& request) {
  const auto& catalog = entries();
  const auto entry = std::ranges::find_if(catalog, [&](const Entry& e) { return e.public_entry.id == request.kind; });
  if (entry == catalog.end()) return create_in_context(expected, request, false, {});
  auto adjusted = request;
  if (entry->family == Family::blend) {
    // The desktop rule, checked before the context changes: Blend wraps two or more sources.
    if (request.mode != CreationMode::selection_aware || request.references.size() < 2) {
      HierarchyReceipt receipt;
      receipt.refusal = edit_precondition(expected).value_or(LifecycleRefusal{"invalid_request",
          "Blend takes selection_aware mode and at least two source references"});
      receipt.state = state();
      return receipt;
    }
    // The primary selection becomes the final source; by default the last named reference.
    if (!adjusted.primary) adjusted.primary = adjusted.references.back();
  }
  return create_in_context(expected, adjusted, entry->public_entry.wraps_by_default,
                           [&](CreationMode mode) { return run(editor_.creation, *entry, mode); });
}

GeneratorDescribeResult AutomationCommands::describe_generators(std::span<const std::string> targets) const {
  GeneratorDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) { result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result; }
  if (targets.empty() || targets.size() > kGeneratorTargets) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Describe 1 to 64 targets"};
    return result;
  }
  const auto& document = editor_.session_.document;
  const auto ids = resolve(node_index(document), targets, result.refused);
  if (!result.refused.empty()) {
    result.refusal = LifecycleRefusal{"refused_targets", "Unknown targets; nothing was described"};
    return result;
  }
  // Explicit inputs are the inspector pickers' set references (API-007's describe).
  const auto references = describe_references(targets);
  for (std::size_t i = 0; i < ids.size(); ++i) {
    const auto& id = ids[i];
    GeneratorDescription entry;
    entry.id = id;
    std::tie(entry.kind, entry.mode) = kind_of(document, id);
    entry.enabled = document.enabled_of(id).value_or(true);
    entry.releasable = document.hierarchy.is_releasable_modifier(id);
    entry.editable_point_cloud = document.find_point_generator(id) != nullptr;
    const auto* object = document.object_of(id);
    entry.layout_item = object && object->layout_item.initialized;
    if (const auto eligible = document.hierarchy.collapse_eligibility({id}); !eligible.ok)
      entry.collapse = eligible.message.empty() ? "Not collapsible" : eligible.message;
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children) {
        // The hierarchy evaluator's input rule: nested Fields and Effectors configure, everything else feeds.
        auto& list = !configures_modifier(document, child) ? entry.children
            : document.find_effector(child) ? entry.nested_effectors : entry.nested_fields;
        if (&list == &entry.children) ++entry.child_count;
        if (list.size() < kGeneratorChildren) list.push_back(child);
        else if (&list == &entry.children) entry.children_truncated = true;
      }
    if (!references.refusal && i < references.targets.size())
      for (const auto& reference : references.targets[i].references)
        if (reference.base) entry.references.push_back({reference.property, reference.label, *reference.base});
    if (const auto* layout = layout_of(document, id)) entry.layout = *layout;
    result.targets.push_back(std::move(entry));
  }
  return result;
}

GeneratorEditReceipt AutomationCommands::edit_generators(const AutomationState& expected,
                                                         const GeneratorEditRequest& request) {
  auto& session = editor_.session_;
  GeneratorEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto kind = request.kind;
  if (request.targets.empty() || request.targets.size() > kGeneratorTargets)
    return finish(LifecycleRefusal{"limit_exceeded", "Edit 1 to 64 targets"});
  if ((kind == GeneratorEditKind::editable_point_cloud || is_variant(kind)) && request.targets.size() != 1)
    return finish(LifecycleRefusal{"invalid_request", "Name exactly one Point Generator or Layout"});
  if (request.name.size() > kObjectNameBytes) return finish(LifecycleRefusal{"limit_exceeded", "Variant names are at most 256 bytes"});
  if (kind == GeneratorEditKind::rename_variant && request.name.empty())
    return finish(LifecycleRefusal{"invalid_request", "A variant needs a name"});
  if (is_variant(kind) && kind != GeneratorEditKind::add_variant && request.variant.empty())
    return finish(LifecycleRefusal{"invalid_request", "Name the variant"});

  const auto& document = session.document;
  const auto ids = resolve(node_index(document), request.targets, receipt.refused);
  const auto refuse = [&](const Uuid& id, const char* code) { receipt.refused.push_back({std::string(id.text()), {}, code}); };
  std::string reason;
  for (const auto& id : ids) {
    const auto* object = document.object_of(id);
    switch (kind) {
      case GeneratorEditKind::collapse:
        if (const auto eligible = document.hierarchy.collapse_eligibility({id}); !eligible.ok) {
          if (reason.empty()) reason = eligible.message;
          refuse(id, "not_collapsible");
        }
        break;
      case GeneratorEditKind::release:
        if (!document.hierarchy.is_releasable_modifier(id)) refuse(id, "not_applicable");
        else if (document.effective_lock(id, LockScope::hierarchy)) refuse(id, "locked");
        break;
      case GeneratorEditKind::editable_point_cloud:
        if (!document.find_point_generator(id)) refuse(id, "not_applicable");
        break;
      case GeneratorEditKind::layout_fit:
        if (!object || !object->layout_item.initialized) refuse(id, "not_applicable");
        else if (document.effective_lock(id, LockScope::transform)) refuse(id, "locked");
        break;
      default:
        if (!layout_of(document, id) || !document.find_group(id)) refuse(id, "not_applicable");
        else if (document.effective_lock(id, LockScope::transform)) refuse(id, "locked");
        break;
    }
  }
  if (!receipt.refused.empty())
    return finish(LifecycleRefusal{"refused_targets", reason.empty() ? "One or more targets cannot be edited; nothing changed"
                                                                     : "One or more targets cannot be collapsed: " + reason});
  if (kind == GeneratorEditKind::collapse)
    if (const auto eligible = document.hierarchy.collapse_eligibility(ids); !eligible.ok)
      return finish(LifecycleRefusal{"not_collapsible", eligible.message});
  if (is_variant(kind) && kind != GeneratorEditKind::add_variant) {
    const auto& variants = layout_of(document, ids.front())->variants;
    const auto variant = std::ranges::find(variants, request.variant, &LayoutVariant::id);
    if (variant == variants.end()) return finish(LifecycleRefusal{"unknown_variant", "The Layout has no such variant"});
    // Renaming to the current name is a no-op, as fitting already fitted frames is below.
    if (kind == GeneratorEditKind::rename_variant && variant->name == request.name) { receipt.committed = true; return finish(); }
  }
  if (kind == GeneratorEditKind::layout_fit) {
    const auto& frame_document = editor_.session.evaluated_document();
    const bool fitted = std::ranges::all_of(ids, [&](const Uuid& id) {
      const auto& item = document.object_of(id)->layout_item;
      const auto frame = capture_layout_frame(frame_document, id);
      return item.stored_frame && item.frame_x == frame.x && item.frame_y == frame.y &&
          item.frame_width == frame.width && item.frame_height == frame.height;
    });
    if (fitted) { receipt.committed = true; return finish(); }
  }

  // The targets are the desktop command's context; a refused command restores the selection.
  const auto selection = session.selection;
  const auto history = session.history_revision;
  if (kind != GeneratorEditKind::editable_point_cloud) {
    session.selection.ordered = ids;
    session.selection.primary = ids.front();
    session.selection.range_anchor = session.selection.primary;
    session.selection.view_nodes.clear();
  }
  ActionResult result;
  auto& creation = editor_.creation;
  switch (kind) {
    case GeneratorEditKind::collapse: result = editor_.hierarchy.collapse_selection(); break;
    case GeneratorEditKind::release: result = editor_.hierarchy.release_selected_modifiers(request.preserve_animation); break;
    case GeneratorEditKind::editable_point_cloud: result = creation.create_editable_point_cloud(ids.front()); break;
    case GeneratorEditKind::layout_fit: result = creation.edit_layout(LayoutEditAction::fit_item_frame); break;
    case GeneratorEditKind::add_variant: result = creation.edit_layout(LayoutEditAction::add_variant, {}, request.name); break;
    case GeneratorEditKind::duplicate_variant:
      result = creation.edit_layout(LayoutEditAction::duplicate_variant, request.variant);
      break;
    case GeneratorEditKind::rename_variant:
      result = creation.edit_layout(LayoutEditAction::rename_variant, request.variant, request.name);
      break;
    case GeneratorEditKind::remove_variant: result = creation.edit_layout(LayoutEditAction::remove_variant, request.variant); break;
  }
  if (!result.ok || session.history_revision == history) {
    session.selection = selection;
    return finish(LifecycleRefusal{"operation_failed", result.ok ? "The command made no change" : result.message});
  }
  ++session.selection_intent_generation;
  receipt.committed = receipt.history_recorded = true;
  receipt.label = std::string(editor_.session.undo_label());
  receipt.selection = session.selection.ordered;
  if (kind == GeneratorEditKind::editable_point_cloud) receipt.created = session.selection.ordered;
  if (kind == GeneratorEditKind::add_variant || kind == GeneratorEditKind::duplicate_variant) receipt.variant = result.message;
  return finish();
}

}  // namespace vecto::core
