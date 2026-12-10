#include "vecto/core/automation_commands.hpp"
#include "automation_command_scope.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/property_definitions.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <array>
#include <unordered_map>
#include <utility>

// API-006: creation and hierarchy moves over explicit references through the desktop's
// creation commands and Object Manager move (docs/workflows/modifier-key-creation.md).
namespace vecto::core {
namespace {
enum class Family {
  shape,
  parametric_3d,
  spline_3d,
  group,
  layer_3d,
  pattern,
  boolean,
  cloner,
  generate,
  deformer,
  fx_layer,
  selection_object,
};
struct Entry final {
  CreationCatalogEntry public_entry;
  Family family{};
  std::size_t index{};  // primitive or deformer kind
};

const std::vector<Entry>& entries() {
  static const std::vector<Entry> catalog = [] {
    std::vector<Entry> result;
    for (const auto& type : kPrimitiveTypes) {
      if (type.kind == PrimitiveKind::parametric_3d) continue;
      // A Material is not a shape: its kind is "material" (procedural-materials.md 8).
      const bool material = type.kind == PrimitiveKind::material;
      Entry entry{{material ? std::string("material") : "shape." + std::string(type.id), std::string(type.label),
                   material ? "material" : "shape", false, {}},
                  Family::shape, static_cast<std::size_t>(type.kind)};
      PrimitiveIntent primitive;
      primitive.kind = type.kind;
      for (const auto& definition : property_definitions())
        if (definition.id.starts_with("primitive.") &&
            (primitive.kind == PrimitiveKind::barcode ? primitive_has_property(primitive, definition.id)
                                                     : primitive_property_visible(primitive, definition.id)))
          entry.public_entry.properties.push_back(definition.id);
      result.push_back(std::move(entry));
    }
    for (const auto& type : parametric_3d_types()) {
      Entry entry{{"shape." + std::string(type.id) + "_3d", std::string(type.label), "shape", false, {}},
                  Family::parametric_3d, static_cast<std::size_t>(type.kind)};
      for (const auto& definition : property_definitions())
        if (parametric_3d_uses(type.kind, definition.id)) entry.public_entry.properties.push_back(definition.id);
      result.push_back(std::move(entry));
    }
    // Create › Objects › 3D Spline: an empty 3D Spline (docs/features/splines-3d.md). Its points
    // come from Convert to 3D Spline or the Pen, so the entry has no shape parameters.
    result.push_back({{"spline_3d", "3D Spline", "spline_3d", false, {}}, Family::spline_3d, 0});
    result.push_back({{"group", "Null", "group", true, {}}, Family::group, 0});
    result.push_back({{"live_boolean", "Live Boolean", "boolean", true, {}}, Family::boolean, 0});
    result.push_back({{"layer_3d", "3D Layer", "group", true, {}}, Family::layer_3d, 0});
    result.push_back({{"pattern", "Pattern", "generator", true, {}}, Family::pattern, 0});
    result.push_back({{"cloner", "Cloner", "generator", true, {}}, Family::cloner, 0});
    // API-043: Create › FX layer (wraps like a Null) and Selection Object (creates normally; rules via values).
    result.push_back({{"fx_layer", "FX Layer", "group", true, {}}, Family::fx_layer, 0});
    result.push_back({{"selection_object", "Selection Object", "group", false, {}}, Family::selection_object, 0});
    // The desktop's Generate menu (Path, Structure, then Connect Nearest Points).
    static constexpr std::array generate{GenerateModifierKind::path_offset, GenerateModifierKind::path_outline,
        GenerateModifierKind::rounding, GenerateModifierKind::vertex_bevel, GenerateModifierKind::extend_curve,
        GenerateModifierKind::trim, GenerateModifierKind::overlap_trim, GenerateModifierKind::cross_cut,
        GenerateModifierKind::subdivide, GenerateModifierKind::segmentize, GenerateModifierKind::interpolate,
        GenerateModifierKind::resampler,
        GenerateModifierKind::weld, GenerateModifierKind::bridge, GenerateModifierKind::close_gaps,
        GenerateModifierKind::symmetry, GenerateModifierKind::extrude, GenerateModifierKind::sdf_blend,
        GenerateModifierKind::grid_split, GenerateModifierKind::flow_trails, GenerateModifierKind::triangulate,
        GenerateModifierKind::delaunay, GenerateModifierKind::convex_hull, GenerateModifierKind::connect_nearest};
    for (const auto kind : generate) {
      const auto name = std::string(generate_modifier_kind_name(kind));
      result.push_back({{"modifier.generate." + name, name, "modifier", true, {}}, Family::generate,
                        static_cast<std::size_t>(kind)});
    }
    // The desktop's deformer menu: Bend, then every additional deformer (not Rig Binding).
    for (std::size_t kind = 0; kind <= static_cast<std::size_t>(DeformerKind::fit_curve); ++kind) {
      const auto name = std::string(deformer_kind_name(static_cast<DeformerKind>(kind)));
      result.push_back({{"modifier.deformer." + name, name, "modifier", true, {}}, Family::deformer, kind});
    }
    return result;
  }();
  return catalog;
}

ActionResult run(CreationCommands& creation, const Entry& entry, CreationMode mode) {
  switch (entry.family) {
    case Family::parametric_3d:
      return creation.create_primitive_3d(static_cast<Parametric3DKind>(entry.index), mode);
    case Family::shape:
      return creation.create_node(static_cast<NodeKind>(static_cast<std::size_t>(NodeKind::rectangle) + entry.index), mode);
    case Family::spline_3d: return creation.create_node(NodeKind::spline_3d, mode);
    case Family::group: return creation.create_group(mode);
    case Family::layer_3d: return creation.create_layer_3d(mode);
    case Family::pattern: return creation.create_pattern(mode);
    case Family::generate: {
      const auto kind = static_cast<GenerateModifierKind>(entry.index);
      return kind == GenerateModifierKind::connect_nearest ? creation.create_connect_nearest(mode)
                                                           : creation.create_generate(kind, mode);
    }
    case Family::boolean: return creation.create_boolean(mode);
    case Family::cloner: return creation.create_cloner(mode);
    case Family::fx_layer: return creation.create_filter_layer(mode);
    case Family::selection_object: return creation.create_selection_object(mode);
    case Family::deformer:
      return entry.index == 0 ? creation.create_bend(mode) : creation.create_deformer(static_cast<DeformerKind>(entry.index), mode);
  }
  return {false, "Unknown creation kind"};
}

// The desktop asks a transient menu when a move affects animation; automation answers it
// with the caller's choice and never shows UI. Restored on every exit.
class AnimationChoice final {
 public:
  AnimationChoice(HierarchyCommands& hierarchy, HierarchyAnimationMode mode)
      : hierarchy_(hierarchy), saved_(std::move(hierarchy.hierarchy_animation_prompt)) {
    hierarchy_.hierarchy_animation_prompt = [this, mode](const HierarchyAnimationChoices& choices)
        -> std::optional<HierarchyAnimationMode> {
      affected = affected || choices.affected;
      const auto& reason = choices.disabled_reason[static_cast<std::size_t>(mode)];
      if (reason.empty()) return mode;
      unavailable = reason;
      return std::nullopt;
    };
  }
  ~AnimationChoice() { hierarchy_.hierarchy_animation_prompt = std::move(saved_); }
  AnimationChoice(const AnimationChoice&) = delete;
  AnimationChoice& operator=(const AnimationChoice&) = delete;
  bool affected{};
  std::string unavailable;

 private:
  HierarchyCommands& hierarchy_;
  decltype(HierarchyCommands::hierarchy_animation_prompt) saved_;
};

std::optional<HierarchyPlacement> placement(const Document& document, const Uuid& id) {
  const auto* board = document.owning_artboard(id);
  if (!board) return std::nullopt;
  const auto parent = document.parent_of(id);
  const auto* siblings = parent ? document.children_of(*parent) : &board->children;
  if (!siblings) return std::nullopt;
  const auto found = std::ranges::find(*siblings, id);
  return HierarchyPlacement{id, board->id, parent, static_cast<std::size_t>(found - siblings->begin())};
}

void place(const Document& document, const std::vector<Uuid>& ids, HierarchyReceipt& receipt) {
  for (const auto& id : ids) {
    if (receipt.placements.size() == kPlacementReceipt) return;
    if (const auto value = placement(document, id)) receipt.placements.push_back(*value);
  }
}
}  // namespace

std::span<const CreationCatalogEntry> AutomationCommands::creation_catalog() {
  static const std::vector<CreationCatalogEntry> catalog = [] {
    std::vector<CreationCatalogEntry> result;
    for (const auto& entry : entries()) result.push_back(entry.public_entry);
    return result;
  }();
  return catalog;
}

std::span<const NotCreatable> AutomationCommands::not_creatable() noexcept {
  static constexpr std::array<NotCreatable, 5> items{{
      {"path", "Paths are drawn with the Pen or Pencil gesture"},
      {"text", "Point and area Text need a canvas position or frame gesture"},
      {"image", "Place Image needs a prepared source file"},
      {"instance", "Linked Instances need a source; use object_edit kind instance"},
      {"blend", "Blend needs at least two source references: use the generator catalog (generators.create)"},
  }};
  return items;
}

HierarchyReceipt AutomationCommands::create(const AutomationState& expected, const CreateRequest& request) {
  const auto& catalog = entries();
  const auto entry = std::ranges::find_if(catalog, [&](const Entry& e) { return e.public_entry.id == request.kind; });
  if (entry == catalog.end()) return create_in_context(expected, request, false, {});
  return create_in_context(expected, request, entry->public_entry.wraps_by_default,
                           [&](CreationMode mode) { return run(editor_.creation, *entry, mode); });
}

HierarchyReceipt AutomationCommands::create_with_values(
    const AutomationState& expected, const std::function<HierarchyReceipt(const AutomationState&)>& create,
    PropertyEditRequest values) {
  AutomationCommandScope scope(editor_);
  auto receipt = create(expected);
  if (receipt.refusal || values.edits.empty()) {
    (void)scope.finish(!receipt.refusal, {}, true);
    return receipt;
  }
  values.targets.clear();
  for (const auto& id : receipt.created) values.targets.emplace_back(id.text());
  values.inapplicable = InapplicableTargets::refuse;
  const auto edited = edit_properties(state(), values);
  if (edited.refusal) {
    (void)scope.finish(false);  // Rolls the creation back: nothing changes.
    HierarchyReceipt refused;
    refused.refusal = edited.refusal;
    refused.refused = edited.refused;
    refused.state = state();
    return refused;
  }
  const auto outcome = scope.finish(true, {}, true);
  receipt.history_recorded = outcome.recorded;
  receipt.label = outcome.label;
  receipt.state = state();
  return receipt;
}

HierarchyReceipt AutomationCommands::create_in_context(const AutomationState& expected, const CreateRequest& request,
                                                       bool wraps_by_default,
                                                       const std::function<ActionResult(CreationMode)>& run) {
  auto& session = editor_.session_;
  HierarchyReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (!run) return finish(LifecycleRefusal{"unknown_kind", "The kind is not in the creation catalog"});
  if (request.references.size() > kCreationReferences)
    return finish(LifecycleRefusal{"limit_exceeded", "Name at most 256 references"});
  const auto mode = request.mode;
  if (mode == CreationMode::normal && !request.references.empty())
    return finish(LifecycleRefusal{"invalid_request", "Normal creation takes no references"});
  if ((mode == CreationMode::child || mode == CreationMode::parent || mode == CreationMode::sibling) &&
      request.references.empty())
    return finish(LifecycleRefusal{"invalid_request", "Child, parent and sibling creation need references"});

  const auto& document = session.document;
  std::unordered_map<std::string_view, Uuid> nodes;
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  std::vector<Uuid> references;
  for (const auto& text : request.references) {
    const auto refuse = [&](const char* code) { receipt.refused.push_back({text, {}, code}); };
    const auto found = nodes.find(text);
    if (found == nodes.end()) { refuse("not_found"); continue; }
    if (std::ranges::find(references, found->second) != references.end()) { refuse("duplicate"); continue; }
    if (document.effective_lock(found->second, LockScope::hierarchy)) { refuse("locked"); continue; }
    references.push_back(found->second);
  }
  std::optional<Uuid> primary;
  if (request.primary) {
    const auto found = nodes.find(*request.primary);
    if (found == nodes.end() || std::ranges::find(references, found->second) == references.end())
      receipt.refused.push_back({*request.primary, {}, "primary_not_referenced"});
    else
      primary = found->second;
  }
  if (!receipt.refused.empty())
    return finish(LifecycleRefusal{"refused_targets", "One or more references cannot be used; nothing changed"});

  const auto roots = document.hierarchy_roots(references);
  receipt.resolved = roots.empty() ? CreationMode::normal
      : mode != CreationMode::selection_aware ? mode
      : wraps_by_default ? CreationMode::parent : CreationMode::normal;
  // The references are the desktop's creation context; a refused command restores the selection.
  const auto selection = session.selection;
  const auto history = session.history_revision;
  session.selection.ordered = references;
  session.selection.primary = primary ? primary : references.empty() ? std::nullopt : std::optional{references.front()};
  session.selection.range_anchor = session.selection.primary;
  session.selection.view_nodes.clear();
  ActionResult result;
  AnimationChoice choice(editor_.hierarchy, request.animation);
  result = run(mode);
  receipt.animation_affected = choice.affected;
  if (!result.ok || session.history_revision == history) {
    session.selection = selection;
    if (!choice.unavailable.empty())
      return finish(LifecycleRefusal{"animation_mode_unavailable", choice.unavailable});
    return finish(LifecycleRefusal{"operation_failed", result.ok ? "The creation command made no change" : result.message});
  }
  ++session.selection_intent_generation;
  receipt.committed = receipt.history_recorded = true;
  receipt.label = std::string(editor_.session.undo_label());
  receipt.created = session.selection.ordered;  // the desktop selects what it created
  place(session.document, receipt.created, receipt);
  place(session.document, roots, receipt);
  return finish();
}

HierarchyReceipt AutomationCommands::move(const AutomationState& expected, const HierarchyMoveRequest& request) {
  auto& session = editor_.session_;
  HierarchyReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (request.targets.empty() || request.targets.size() > kHierarchyTargets)
    return finish(LifecycleRefusal{"limit_exceeded", "Move 1 to 256 objects"});
  const int destinations = int{request.before.has_value()} + int{request.after.has_value()} +
      int{request.parent.has_value() || request.artboard.has_value()};
  if (destinations != 1 || ((request.before || request.after) && request.index))
    return finish(LifecycleRefusal{"invalid_request", "Name one destination: before, after, or parent/artboard with index"});
  const auto& document = session.document;
  std::unordered_map<std::string_view, Uuid> nodes;
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);

  // Resolve the destination first; per-target refusals are checked against it.
  HierarchyTarget target;
  if (request.before || request.after) {
    const auto& text = request.before ? *request.before : *request.after;
    const auto found = nodes.find(text);
    const auto where = found == nodes.end() ? std::nullopt : placement(document, found->second);
    if (!where) return finish(LifecycleRefusal{"not_found", "The sibling reference does not exist"});
    target = {where->artboard, where->parent, where->index + (request.after ? 1 : 0)};
  } else {
    std::optional<Uuid> parent;
    if (request.parent) {
      const auto found = nodes.find(*request.parent);
      if (found == nodes.end()) return finish(LifecycleRefusal{"not_found", "The parent does not exist"});
      parent = found->second;
    }
    const ArtboardIntent* board = parent ? document.owning_artboard(*parent) : nullptr;
    if (request.artboard) {
      const auto& boards = document.artboards();
      const auto found = std::ranges::find_if(boards, [&](const ArtboardIntent& b) { return b.id.text() == *request.artboard; });
      if (found == boards.end()) return finish(LifecycleRefusal{"not_found", "The artboard does not exist"});
      if (board && board->id != found->id)
        return finish(LifecycleRefusal{"invalid_request", "The parent belongs to another artboard"});
      board = &*found;
    }
    if (!board) return finish(LifecycleRefusal{"not_found", "The destination has no artboard"});
    const auto* children = parent ? document.children_of(*parent) : &board->children;
    if (!children) return finish(LifecycleRefusal{"not_applicable", "The parent cannot hold children"});
    const auto index = request.index.value_or(children->size());
    if (index > children->size()) return finish(LifecycleRefusal{"out_of_range", "The index is past the last child slot"});
    target = {board->id, parent, index};
  }

  std::vector<Uuid> ids;
  for (const auto& text : request.targets) {
    const auto refuse = [&](const char* code) { receipt.refused.push_back({text, {}, code}); };
    const auto found = nodes.find(text);
    if (found == nodes.end()) { refuse("not_found"); continue; }
    const auto id = found->second;
    if (std::ranges::find(ids, id) != ids.end()) { refuse("duplicate"); continue; }
    if (document.effective_lock(id, LockScope::hierarchy)) { refuse("locked"); continue; }
    // A node can never move into itself or its own descendants (a generator into its child).
    bool cycle{};
    for (auto cursor = target.parent; cursor && !cycle; cursor = document.parent_of(*cursor)) cycle = *cursor == id;
    if (cycle) { refuse("cycle"); continue; }
    ids.push_back(id);
  }
  if (!receipt.refused.empty())
    return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot move there; nothing changed"});
  if (target.parent && document.effective_lock(*target.parent, LockScope::hierarchy, true))
    return finish(LifecycleRefusal{"locked", "The destination hierarchy is locked"});

  const auto history = session.history_revision;
  const auto roots = document.hierarchy_roots(ids);
  AnimationChoice choice(editor_.hierarchy, request.animation);
  const auto result = editor_.hierarchy.move_hierarchy(ids, target);
  receipt.animation_affected = choice.affected;
  if (!result.ok) {
    if (!choice.unavailable.empty()) return finish(LifecycleRefusal{"animation_mode_unavailable", choice.unavailable});
    return finish(LifecycleRefusal{"operation_failed", result.message});
  }
  receipt.committed = true;
  receipt.history_recorded = session.history_revision != history;
  if (receipt.history_recorded) {
    ++session.selection_intent_generation;
    receipt.label = std::string(editor_.session.undo_label());
  }
  place(session.document, roots, receipt);
  return finish();
}

}  // namespace vecto::core
