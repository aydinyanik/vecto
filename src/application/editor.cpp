#include "vecto/core/surface_material.hpp"
#include "vecto/core/material_commands.hpp"
#include "vecto/core/mask_commands.hpp"
#include "vecto/core/spline_3d.hpp"
#include "vecto/core/editor.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/perspective.hpp"
#include "vecto/core/transform_prefix_space.hpp"
#include "vecto/core/unrendered_objects.hpp"
#include "vecto/core/proof_setup.hpp"
#include "vecto/core/spatial.hpp"
#include "object_intent_edit.hpp"
#include "layer_3d_authoring.hpp"
#include "solved_channel_edits.hpp"
#include "held_children.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <utility>
namespace vecto::core {
namespace {

ActionResult success(std::string message = {}) {
  return {true, std::move(message)};
}
ActionResult failure(std::string message) {
  return {false, std::move(message)};
}

bool contains(const std::vector<Uuid> &values, const Uuid &value) noexcept {
  return std::ranges::find(values, value) != values.end();
}

bool parameter_widget_node(const Document &document, const Uuid &id) noexcept {
  return document.find_bend(id) != nullptr ||
         layout_of(document, id) != nullptr ||
         document.find_generate_modifier(id) != nullptr ||
         document.find_boolean(id) != nullptr ||
         document.find_field(id) != nullptr;
}

CanvasWidgetMode preferred_widget_mode(const Document &document,
                                       const Uuid &primary) noexcept {
  return parameter_widget_node(document, primary)
             ? CanvasWidgetMode::parameter_widgets
             : CanvasWidgetMode::transform_box;
}

} // namespace

Editor::Editor() : Editor(Document::make_new()) {}

EditorCore::EditorCore(EditorServices areas, Document document)
    : EditorServices(areas), session_(std::move(document)) {}

Editor::Editor(Document document)
    : EditorCore(EditorServices{session_commands_, properties_commands_, evaluation_commands_, frame_, tools_commands_, paint_layers_commands_, point_tags_commands_, text_commands_, styles_commands_, appearance_commands_, paths_commands_, deformers_commands_, hierarchy_commands_, fields_commands_, creation_commands_, timeline_commands_, effects_commands_, motion_commands_, alignment_commands_, editorial_commands_, references_commands_, images_commands_, perspective_commands_, cameras_commands_, drawing_layers_commands_, pencil_commands_, artboards_commands_, colors_commands_, physics_commands_, node_graphs_commands_, swatches_commands_, materials_commands_, solids_commands_, constraints_commands_, tracking_commands_, masks_commands_, automation_commands_, splat_points_commands_, data_sources_commands_}, std::move(document)) {
  evaluation_.evaluator().enable_playback_cache();
  evaluation_.evaluator().enable_workspace_playback();
  timeline_.current_frame = session_.document.timeline().playback_start;
  reset_session_artboard();
  session_.saved_document = session_.document;
  evaluation_.evaluator().prune_to(session_.document);
  evaluate();
}

const Document &SessionCommands::document() const noexcept { return editor_.session_.document; }
const Document &SessionCommands::evaluated_document() const {
  (void)editor_.evaluation_.evaluator();  // waits for a pending evaluation and adopts its frame
  return displayed_document();
}
const Document &SessionCommands::displayed_document() const noexcept {
  // The adopted frame's sampled intent, a stable object: references stay valid across evaluations.
  const auto& frame=editor_.evaluation_.frame().sampled;
  const Document& shown = frame && frame->id()==editor_.session_.document.id() ? *frame : editor_.session_.document;
  return editor_.view_selection() ? editor_.view_document(shown) : shown;
}
const SelectionState &SessionCommands::selection() const noexcept { return editor_.session_.selection; }
const SelectionState &SessionCommands::inspected_selection() const { return editor_.inspected_selection(); }
std::string SessionCommands::take_notice() { return std::exchange(editor_.session_.notice, {}); }
const std::optional<EffectSelection> &SessionCommands::selected_effect() const noexcept {
  return editor_.session_.selected_effect;
}

const std::optional<GraphNodeSelection> &SessionCommands::selected_graph_nodes() const noexcept {
  return editor_.session_.selected_graph_nodes;
}
const std::vector<PathComponentRef> &
SessionCommands::selected_path_components() const noexcept {
  return editor_.session_.path_components;
}
const std::optional<PathComponentRef> &
SessionCommands::primary_path_component() const noexcept {
  return editor_.session_.primary_path_component;
}
const std::optional<PenSession> &PathCommands::pen_session() const noexcept {
  return editor_.tools_.pen_session;
}
bool PathCommands::pen_active() const noexcept { return editor_.tools_.pen_active; }
const RectangleEvaluator &EvaluationCommands::evaluator() const {
  return editor_.evaluation_.evaluator();
}
void EvaluationCommands::reevaluate_owners(const std::vector<Uuid>& owners) {
  auto& evaluation = editor_.evaluation_;
  const auto warning = evaluation.evaluation_warning;
  evaluation.run([&](RectangleEvaluator& evaluator) {
    evaluator.invalidate_owners(owners);
    return warning;
  });
  editor_.evaluate();
}

void EvaluationCommands::set_asynchronous_evaluation(bool enabled, std::function<void()> published) {
  editor_.evaluation_.set_published_callback(std::move(published));
  editor_.evaluation_.set_asynchronous(enabled);
}
bool EvaluationCommands::adopt_published_frame() { return editor_.adopt_published_frame(); }
std::uint64_t EvaluationCommands::frame_generation() const noexcept {
  return editor_.evaluation_.frame().generation;
}
EvaluationSession::ContinuousInput EvaluationCommands::continuous_input() {
  return EvaluationSession::ContinuousInput(editor_.evaluation_);
}
std::uint64_t EvaluationCommands::continuous_input_waits() const noexcept {
  return editor_.evaluation_.continuous_waits();
}

Uuid EvaluationCommands::canvas_selection_owner(const DrawItem &item) const noexcept {
  const auto contains_owner = [&](const Uuid &root) {
    std::optional<Uuid> cursor{item.owner};
    while (cursor) {
      if (*cursor == root)
        return true;
      cursor = editor_.session_.document.parent_of(*cursor);
    }
    return false;
  };
  for (auto modifier = item.modifiers.rbegin();
       modifier != item.modifiers.rend(); ++modifier) {
    if (editor_.session_.document.find_bend(*modifier) && contains_owner(*modifier))
      return *modifier;
  }
  return item.owner;
}

void EvaluationCommands::set_evaluation_view_scale(double scale) {
  if (editor_.evaluation_.set_view_scale(scale))
    editor_.evaluate();
}
bool SessionCommands::dirty() const {
  return !(editor_.session_.document == editor_.session_.saved_document) ||
      editor_.session_.view_settings != editor_.session_.saved_view_settings;
}
bool SessionCommands::transaction_active() const noexcept {
  return editor_.session_.transaction.has_value();
}
std::size_t SessionCommands::undo_size() const noexcept { return editor_.session_.undo.size(); }
std::uint64_t SessionCommands::history_revision() const noexcept { return editor_.session_.history_revision; }
std::uint64_t SessionCommands::undo_count() const noexcept { return editor_.session_.undo_count; }
std::uint64_t SessionCommands::redo_count() const noexcept { return editor_.session_.redo_count; }
std::string_view SessionCommands::undo_label() const noexcept {
  return editor_.session_.undo.empty() ? std::string_view{} : std::string_view{editor_.session_.undo.back().label};
}
std::size_t SessionCommands::redo_size() const noexcept { return editor_.session_.redo.size(); }
CanvasResizeMode ToolCommands::canvas_resize_mode() const noexcept {
  // A composition's native frame belongs to its source; resize the placement.
  for (const auto& id : editor_.session_.selection.ordered)
    if (const auto* group = editor_.session_.document.find_group(id); group && group->composition)
      return CanvasResizeMode::transform;
  return editor_.tools_.canvas_resize_mode;
}
void ToolCommands::set_canvas_resize_mode(CanvasResizeMode mode) noexcept {
  if (!editor_.session_.transaction) editor_.tools_.canvas_resize_mode = mode;
}
CanvasWidgetMode ToolCommands::widget_mode() const noexcept { return editor_.tools_.widget_mode; }
void ToolCommands::set_canvas_widget_mode(CanvasWidgetMode mode) noexcept {
  editor_.tools_.widget_mode = mode;
}
bool ToolCommands::move_select_active() const noexcept { return editor_.tools_.move_select_active; }
void ToolCommands::set_keep_children_in_place(bool keep) noexcept { editor_.tools_.keep_children_in_place = keep; }
bool ToolCommands::keep_children_in_place() const noexcept { return editor_.tools_.keep_children_in_place; }
void ToolCommands::hold_children_for_gesture() {
  if (editor_.tools_.keep_children_in_place && editor_.session_.transaction) capture_held_children(editor_);
}
const std::optional<EvaluationWarning> &
EvaluationCommands::evaluation_warning() const noexcept {
  return editor_.evaluation_.evaluation_warning;
}
std::vector<ImageDefects> EvaluationCommands::image_defects() const {
  return core::image_defects(editor_.session_.document, editor_.evaluation_.image_defects);
}
std::optional<ImageDefects> EvaluationCommands::image_defects(const Uuid& owner) const {
  return core::image_defects(editor_.session_.document, editor_.evaluation_.image_defects, owner);
}
std::uint64_t EvaluationCommands::image_defects_revision() const noexcept {
  return editor_.evaluation_.image_defects.revision();
}
bool SessionCommands::document_open() const noexcept { return editor_.session_.document_open; }
const Uuid &SessionCommands::active_artboard_id() const noexcept {
  return editor_.session_.active_artboard_id;
}

ActionResult ArtboardCommands::create_artboard(Uuid id) {
  if (!editor_.session_.document_open)
    return failure("cannot create an artboard in a closed document");
  if (editor_.session_.transaction)
    return failure(
        "cannot create an artboard while an edit transaction is active");
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.create_artboard_after(editor_.session_.active_artboard_id, id)) {
    return failure(
        "artboard creation requires a unique UUIDv7 and a current artboard");
  }
  editor_.session_.active_artboard_id = std::move(id);
  const auto found = std::ranges::find(
      editor_.session_.document.artboards(), editor_.session_.active_artboard_id, &ArtboardIntent::id);
  editor_.session_.active_artboard_index_hint =
      static_cast<std::size_t>(found - editor_.session_.document.artboards().begin());
  editor_.evaluate();
  editor_.push_history("Create Artboard", before);
  return success();
}

ActionResult ArtboardCommands::duplicate_artboard(const Uuid &source, Uuid id,
                                                  std::optional<std::size_t> index) {
  if (!editor_.session_.document_open)
    return failure("cannot duplicate an artboard in a closed document");
  if (editor_.session_.transaction)
    return failure(
        "cannot duplicate an artboard while an edit transaction is active");
  const auto *source_board = editor_.session_.document.find_artboard(source);
  if (!source_board)
    return failure("source artboard does not exist");
  const auto source_children = source_board->children;
  const std::string name = source_board->name + " copy";
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  if (!candidate.create_artboard_after(source, id, name))
    return failure("artboard duplication failed");
  if (!candidate.physics.duplicate_physics_world(source, id)) {
    return failure("artboard physics settings could not be duplicated");
  }
  std::vector<Uuid> created;
  if (!source_children.empty()) {
    std::string error;
    created =
        candidate.hierarchy.duplicate_hierarchy(source_children, {id, std::nullopt, 0, true}, &error);
    if (created.size() != source_children.size()) {
      return failure(error.empty() ? "artboard contents could not be duplicated" : std::move(error));
    }
  }
  if (!copy_artboard_identity(candidate, source, id, source_children, created))
    return failure("artboard sequence or output camera could not be duplicated");
  const auto normalization = plan_layer_3d_normalization(editor_.session_.document, candidate, created);
  if (const auto result = Layer3DAuthoring(editor_.hierarchy).apply(candidate, normalization); !result.ok) return result;
  if (index) {
    const auto& boards = candidate.artboards();
    const auto at = static_cast<std::size_t>(std::ranges::find(boards, id, &ArtboardIntent::id) - boards.begin());
    const auto wanted = std::min(*index, boards.size() - 1);
    if (at != wanted && !candidate.reorder_artboard(id, wanted))
      return failure("the artboard copy could not be moved there");
  }
  editor_.session_.document = std::move(candidate);
  editor_.session_.active_artboard_id = std::move(id);
  const auto found = std::ranges::find(
      editor_.session_.document.artboards(), editor_.session_.active_artboard_id, &ArtboardIntent::id);
  editor_.session_.active_artboard_index_hint =
      static_cast<std::size_t>(found - editor_.session_.document.artboards().begin());
  editor_.session_.selection = {};
  editor_.evaluate();
  editor_.push_history("Duplicate Artboard", before);
  return success();
}

ActionResult ArtboardCommands::activate_artboard(const Uuid &id) {
  if (!editor_.session_.document_open)
    return failure("cannot activate an artboard in a closed document");
  const auto found =
      std::ranges::find(editor_.session_.document.artboards(), id, &ArtboardIntent::id);
  if (found == editor_.session_.document.artboards().end())
    return failure("artboard does not exist");
  if (id == editor_.session_.active_artboard_id)
    return success();
  if (editor_.tools_.pencil_stroke) {
    editor_.tools_.pencil_stroke.reset();
    editor_.evaluation_.set_quality(EvaluationQuality::preview);
  }
  editor_.session_.active_artboard_id = id;
  editor_.session_.active_artboard_index_hint =
      static_cast<std::size_t>(found - editor_.session_.document.artboards().begin());
  const auto& timeline = editor_.timeline.active_timeline();
  editor_.timeline_.current_frame = std::clamp(editor_.timeline_.current_frame, timeline.playback_start,
                              timeline.playback_end);
  editor_.evaluate();
  return success();
}

ActionResult ColorCommands::set_document_color_profile(ColorProfile profile) {
  if (!parse_color_profile(color_profile_name(profile)))
    return failure("unsupported document color profile");
  if (editor_.session_.document.color.color_profile() == profile) return success();
  return editor_.structural_action("Document Color Profile", [&] {
    return editor_.session_.document.color.set_color_profile(profile);
  });
}

ActionResult ColorCommands::set_proof_setup(ProofSetup setup) {
  if (!valid_proof_setup(setup)) return failure("invalid proof setup");
  if (editor_.session_.document.color.proof_setup() == setup) return success();
  return editor_.structural_action("Proof Setup", [&] { return editor_.session_.document.color.set_proof_setup(std::move(setup)); });
}

ActionResult ColorCommands::set_cmyk_profile(IccProfileRef profile) {
  if (profile && !valid_icc_reference(profile)) return failure("invalid CMYK profile");
  if (editor_.session_.document.color.cmyk_profile() == profile) return success();
  return editor_.structural_action("CMYK Profile", [&] { return editor_.session_.document.color.set_cmyk_profile(std::move(profile)); });
}

ActionResult ColorCommands::set_blend_mode_space(BlendModeSpace space) {
  if (!parse_blend_mode_space(blend_mode_space_name(space)))
    return failure("unsupported blend mode space");
  if (editor_.session_.document.color.blend_mode_space() == space) return success();
  return editor_.structural_action("Blend Mode Space", [&] { return editor_.session_.document.color.set_blend_mode_space(space); });
}

ActionResult ColorCommands::convert_cmyk_profile(IccProfileRef profile) {
  if (profile && !valid_icc_reference(profile)) return failure("invalid CMYK profile");
  if (editor_.session_.document.color.cmyk_profile() == profile) return success();
  std::string error;
  const auto result = editor_.structural_action("Convert CMYK Profile", [&] {
    auto changed = DocumentCodec::convert_cmyk_profile(editor_.session_.document, std::move(profile));
    if (!changed.ok) error = std::move(changed.message);
    return changed.ok;
  });
  return error.empty() ? result : failure(std::move(error));
}

ActionResult ColorCommands::change_document_color_profile(ColorProfile profile, ColorProfileChange change) {
  if (!parse_color_profile(color_profile_name(profile)))
    return failure("unsupported document color profile");
  std::string error;
  const auto result = editor_.structural_action(
      change == ColorProfileChange::assign ? "Assign Profile" : "Convert to Profile", [&] {
        auto changed = DocumentCodec::change_color_profile(editor_.session_.document, profile, change);
        if (!changed.ok) error = std::move(changed.message);
        return changed.ok;
      });
  return error.empty() ? result : failure(std::move(error));
}

ActionResult ArtboardCommands::rename_artboard(const Uuid &id, std::string name) {
  if (!editor_.session_.document.find_artboard(id))
    return failure("artboard does not exist");
  return editor_.structural_action(
      "Rename Artboard", [&, name = std::move(name)]() mutable {
        return editor_.session_.document.rename_artboard(id, std::move(name));
      });
}

ActionResult ArtboardCommands::reorder_artboard(const Uuid &id, std::size_t index) {
  if (!editor_.session_.document.find_artboard(id) || index >= editor_.session_.document.artboards().size())
    return failure("artboard order index is out of range");
  return editor_.structural_action("Reorder Artboard", [&] {
    return editor_.session_.document.reorder_artboard(id, index);
  });
}

ActionResult ArtboardCommands::resize_artboard(const Uuid &id, double width,
                                               double height, ResizeAnchor anchor) {
  if (!editor_.session_.document.find_artboard(id))
    return failure("artboard does not exist");
  if (!is_finite(width) || !is_finite(height) || width <= 0.0 || height <= 0.0)
    return failure("artboard size must be finite and positive");
  return editor_.structural_action("Resize Artboard", [&] {
    return editor_.session_.document.resize_artboard(id, width, height, anchor);
  });
}

ActionResult ArtboardCommands::delete_artboard(const Uuid &id) {
  if (!editor_.session_.document.find_artboard(id))
    return failure("artboard does not exist");
  if (editor_.session_.document.artboards().size() == 1)
    return failure("the final artboard cannot be deleted");
  std::size_t uses{}; std::string placements;
  for (const auto& group : editor_.session_.document.groups()) if (group.composition && group.composition->source == id) {
    if (++uses <= 6) {
      if (!placements.empty()) placements += ", ";
      placements += group.name;
      if (const auto* board = editor_.session_.document.owning_artboard(group.id)) placements += " in " + board->name;
    }
  }
  if (uses) return failure("Artboard is used by " + std::to_string(uses) + " placement(s): " + placements +
      (uses > 6 ? ", …" : "") + ". Relink or remove these placements before deleting it.");
  const auto found =
      std::ranges::find(editor_.session_.document.artboards(), id, &ArtboardIntent::id);
  const auto deletion_index =
      static_cast<std::size_t>(found - editor_.session_.document.artboards().begin());
  const auto result = editor_.structural_action("Delete Artboard", [&] {
    editor_.session_.active_artboard_index_hint = deletion_index;
    return editor_.session_.document.erase_artboard(id);
  });
  if (result.ok) {
    editor_.repair_session_artboard();
    editor_.evaluation_.evaluator().prune_to(editor_.session_.document);
  }
  return result;
}

ActionResult HierarchyCommands::delete_selection() {
  if (editor_.session_.selection.ordered.empty())
    return failure("select one or more objects to delete");
  return delete_nodes(editor_.session_.selection.ordered);
}

ActionResult SessionCommands::set_selection(std::optional<Uuid> id) {
  return id ? set_selection(std::vector<Uuid>{*id}, id) : clear_selection();
}

ActionResult SessionCommands::set_selection(std::vector<Uuid> ids,
                                            std::optional<Uuid> primary, bool record_history) {
  if (!editor_.session_.document_open)
    return failure("cannot select in a closed document");
  std::vector<Uuid> unique;
  for (const auto &id : ids) {
    if (!editor_.session_.document.contains_node(id))
      return failure("selection contains an absent node");
    if (!contains(unique, id))
      unique.push_back(id);
  }
  if (primary && !contains(unique, *primary))
    return failure("primary must belong to selection");
  auto before = editor_.snapshot(true);
  ++editor_.session_.selection_intent_generation;
  editor_.evaluation_.graph_viewport_preview.reset();
  if (editor_.tools_.effect_compare) { editor_.effects.clear_effect_compare_preview(); editor_.evaluate(); }
  editor_.session_.selection.ordered = std::move(unique);
  editor_.session_.selected_audio_fx.clear();
  editor_.timeline_.timeline_selection.inspect_tracks = false;
  editor_.timeline_.timeline_selection.layer.reset();
  editor_.timeline_.timeline_selection.clips.clear();
  editor_.session_.selected_effect.reset();
  editor_.session_.selected_graph_nodes.reset();
  editor_.session_.selected_point_tag.reset(); editor_.session_.point_tag_editing = false; editor_.session_.selected_constraint_tags.clear();
  editor_.session_.selection.primary =
      primary ? primary
              : (editor_.session_.selection.ordered.empty()
                     ? std::nullopt
                     : std::optional<Uuid>{editor_.session_.selection.ordered.back()});
  editor_.session_.selection.range_anchor = editor_.session_.selection.primary;
  editor_.repair_selection();
  if (editor_.session_.selection.primary)
    editor_.tools_.widget_mode = preferred_widget_mode(editor_.session_.document, *editor_.session_.selection.primary);
  if (editor_.session_.selection.primary && !editor_.session_.transaction && !editor_.tools_.pen_session && !editor_.tools_.pencil_stroke && !editor_.session_.text_edit)
    if (const auto plane = perspective_ancestor(editor_.session_.document, *editor_.session_.selection.primary, PerspectiveRole::plane))
      editor_.tools_.drawing_plane = plane;
  if (record_history) editor_.push_selection_history(std::move(before));
  editor_.masks.sync_selection_preview();
  return success();
}

ActionResult SessionCommands::select(const Uuid &id, SelectionGesture gesture) {
  if (!editor_.session_.document.contains_node(id))
    return failure("selection target is absent");
  if (gesture == SelectionGesture::replace)
    return set_selection({id}, id);
  auto before = editor_.snapshot(true);
  editor_.evaluation_.graph_viewport_preview.reset();
  editor_.timeline_.timeline_selection.inspect_tracks = false;
  editor_.timeline_.timeline_selection.layer.reset();
  editor_.timeline_.timeline_selection.clips.clear();
  if (editor_.tools_.effect_compare) { editor_.effects.clear_effect_compare_preview(); editor_.evaluate(); }
  editor_.session_.selected_effect.reset();
  editor_.session_.selected_graph_nodes.reset();
  editor_.session_.selected_point_tag.reset(); editor_.session_.point_tag_editing = false; editor_.session_.selected_constraint_tags.clear();
  ++editor_.session_.selection_intent_generation;
  editor_.session_.selected_audio_fx.clear();
  if (gesture == SelectionGesture::add) {
    if (!contains(editor_.session_.selection.ordered, id))
      editor_.session_.selection.ordered.push_back(id);
    editor_.session_.selection.primary = id;
    editor_.session_.selection.range_anchor = id;
    editor_.tools_.widget_mode = preferred_widget_mode(editor_.session_.document, id);
    editor_.push_selection_history(std::move(before));
    return success();
  }
  if (gesture == SelectionGesture::toggle) {
    if (contains(editor_.session_.selection.ordered, id)) {
      std::erase(editor_.session_.selection.ordered, id);
      editor_.session_.selection.primary = editor_.session_.selection.ordered.empty()
                               ? std::nullopt
                               : std::optional<Uuid>{editor_.session_.selection.ordered.back()};
    } else {
      editor_.session_.selection.ordered.push_back(id);
      editor_.session_.selection.primary = id;
    }
    if (!editor_.session_.selection.range_anchor)
      editor_.session_.selection.range_anchor = editor_.session_.selection.primary;
    if (editor_.session_.selection.primary)
      editor_.tools_.widget_mode = preferred_widget_mode(editor_.session_.document, *editor_.session_.selection.primary);
    editor_.repair_selection();
    editor_.push_selection_history(std::move(before));
    return success();
  }
  const auto order = editor_.session_.document.visible_order();
  if (gesture == SelectionGesture::range) {
    const auto anchor = editor_.session_.selection.range_anchor ? editor_.session_.selection.range_anchor
                                                : std::optional<Uuid>{id};
    auto first = std::ranges::find(order, *anchor),
         last = std::ranges::find(order, id);
    if (first > last)
      std::swap(first, last);
    editor_.session_.selection.ordered.assign(first, std::next(last));
    editor_.session_.selection.primary = id;
    editor_.session_.selection.range_anchor = anchor;
    editor_.tools_.widget_mode = preferred_widget_mode(editor_.session_.document, id);
    editor_.repair_selection();
    editor_.push_selection_history(std::move(before));
    return success();
  }
  std::vector<Uuid> branch;
  auto append = [&](auto &&self, const Uuid &node) -> void {
    branch.push_back(node);
    if (const auto *children = editor_.session_.document.children_of(node))
      for (const auto &child : *children)
        self(self, child);
  };
  append(append, id);
  const auto result = set_selection(std::move(branch), id, false);
  if (result.ok) editor_.push_selection_history(std::move(before));
  return result;
}

ActionResult SessionCommands::clear_selection() {
  auto before = editor_.snapshot(true);
  ++editor_.session_.selection_intent_generation;
  editor_.evaluation_.graph_viewport_preview.reset();
  if (editor_.tools_.effect_compare) { editor_.effects.clear_effect_compare_preview(); editor_.evaluate(); }
  editor_.session_.selection = {};
  editor_.session_.selected_audio_fx.clear();
  editor_.timeline_.timeline_selection.inspect_tracks = false;
  editor_.timeline_.timeline_selection.layer.reset();
  editor_.timeline_.timeline_selection.clips.clear();
  editor_.session_.selected_effect.reset();
  editor_.session_.selected_graph_nodes.reset();
  editor_.session_.selected_point_tag.reset(); editor_.session_.point_tag_editing = false; editor_.session_.selected_constraint_tags.clear();
  editor_.session_.path_components.clear();
  editor_.session_.primary_path_component.reset();
  if (editor_.tools_.pen_session && !find_curve(editor_.session_.document, editor_.tools_.pen_session->owner))
    editor_.tools_.pen_session.reset();
  editor_.push_selection_history(std::move(before));
  return success();
}

ActionResult SessionCommands::select_effect(std::optional<EffectSelection> effect) {
  if (!effect) {
    if (editor_.tools_.effect_compare) { editor_.effects.clear_effect_compare_preview(); editor_.evaluate(); }
    editor_.session_.selected_effect.reset();
    return success();
  }
  // A Style's FX, or an FX node of an object's graph (graph_effects.hpp).
  const auto& document = editor_.session_.document;
  const auto *effects = effect_list_of(document, effect->definition, effect->effect);
  if (!effects || std::ranges::find(*effects, effect->effect,
                                    &EffectEntry::id) == effects->end())
    return failure("effect selection target is absent");
  // The objects it shows on: a Style's wearers, the objects placing a Node Group (for a node
  // inside the group, whose member the definition holds), or the object itself.
  const auto owners = document.appearance.find_style_definition(effect->definition)
      ? document.appearance.style_owners(effect->definition)
      : document.find_node_group(effect->definition) ? graph_group_owners(document, effect->definition)
                                                     : std::vector<Uuid>{effect->definition};
  if (owners.empty())
    return failure("effect has no Style owner");
  if (editor_.tools_.effect_compare) { editor_.effects.clear_effect_compare_preview(); editor_.evaluate(); }
  if (!editor_.session_.selection.primary ||
      std::ranges::find(owners, *editor_.session_.selection.primary) == owners.end()) {
    editor_.session_.selection.ordered = {owners.front()};
    editor_.session_.selection.primary = owners.front();
    editor_.session_.selection.range_anchor = owners.front();
  }
  editor_.session_.selected_point_tag.reset(); editor_.session_.point_tag_editing = false; editor_.session_.selected_constraint_tags.clear();
  editor_.session_.selected_effect = *effect;
  editor_.session_.selected_graph_nodes.reset();
  editor_.session_.selected_audio_fx.clear();
  editor_.tools_.widget_mode = CanvasWidgetMode::parameter_widgets;
  return success();
}

ActionResult SessionCommands::select_graph_nodes(std::optional<GraphNodeSelection> nodes) {
  if (!nodes || nodes->nodes.empty()) {
    editor_.session_.selected_graph_nodes.reset();
    return success();
  }
  const auto& document = editor_.session_.document;
  const auto* graph = node_graph(document, nodes->graph);
  if (!graph) return failure("graph node selection target is absent");
  for (const auto& id : nodes->nodes)
    if (!graph_node(*graph, id)) return failure("graph node selection target is absent");
  // A Material's graph (shader-graph.md 10.1) has no document object to select: its nodes are
  // selected on their own and edits target the Material (begin_transaction).
  const bool material = document.surface_materials.graph(nodes->graph.owner) != nullptr;
  if (!material && !document.contains_node(nodes->graph.owner)) return failure("graph node selection has no owner");
  if (!material && editor_.session_.selection.primary != nodes->graph.owner) {
    editor_.session_.selection.ordered = {nodes->graph.owner};
    editor_.session_.selection.primary = nodes->graph.owner;
    editor_.session_.selection.range_anchor = nodes->graph.owner;
  }
  if (editor_.tools_.effect_compare) { editor_.effects.clear_effect_compare_preview(); editor_.evaluate(); }
  editor_.session_.selected_effect.reset();
  editor_.session_.selected_point_tag.reset(); editor_.session_.point_tag_editing = false; editor_.session_.selected_constraint_tags.clear();
  editor_.session_.selected_audio_fx.clear();
  editor_.session_.selected_graph_nodes = std::move(*nodes);
  return success();
}

ActionResult SessionCommands::begin_transaction(std::string label, bool keep_quality) {
  if (editor_.session_.transaction)
    return failure("an edit transaction is already active");
  auto targets = editor_.session_.selection.ordered;
  const auto& document = editor_.session_.document;
  // Selected nodes of a Material graph target their Material, even while objects stay
  // selected (selecting objects clears the graph node selection). Without an object
  // selection, the Materials the Materials panel inspects are the targets.
  if (const auto& nodes = editor_.session_.selected_graph_nodes; nodes && document.surface_materials.graph(nodes->graph.owner))
    targets = {nodes->graph.owner};
  else if (targets.empty())
    for (const auto& id : editor_.materials.inspected_materials())
      if (document.surface_materials.find(id)) targets.push_back(id);
  if (targets.empty())
    return failure("a selection is required before editing");
  return open_transaction(std::move(label), std::move(targets), keep_quality);
}

ActionResult SessionCommands::begin_artboard_transaction(std::string label) {
  if (editor_.session_.transaction)
    return failure("an edit transaction is already active");
  if (!editor_.session_.document.find_artboard(editor_.session_.active_artboard_id))
    return failure("an artboard is required before editing");
  return open_transaction(std::move(label), {});
}

ActionResult SessionCommands::open_transaction(std::string label, std::vector<Uuid> targets, bool keep_quality) {
  if (editor_.tools_.effect_compare) { editor_.effects.clear_effect_compare_preview(); editor_.evaluate(); }
  editor_.motion.end_motion_audition();
  // A gesture on objects nothing reads (unrendered_objects.hpp) changes no rendered frame. It
  // keeps the shown quality: Interactive would draw the whole scene again at its start and end.
  const auto& document = editor_.session_.document;
  const bool unrendered_targets = !targets.empty() && std::ranges::all_of(targets, [&](const Uuid& id) {
    return unrendered_object(document, id, UnrenderedEdit::values) != UnrenderedObject::none;
  });
  keep_quality = keep_quality || unrendered_targets;
  editor_.session_.transaction = Transaction{
      std::move(label), editor_.snapshot(), std::move(targets), std::nullopt};
  editor_.session_.transaction->position_feedback_excluded = editor_.timeline_.auto_key;
  if (editor_.session_.text_edit) editor_.session_.transaction->typing_before = editor_.session_.text_edit->typing;
  if (keep_quality) editor_.session_.transaction->kept_quality = editor_.evaluation_.settings().quality;
  else editor_.evaluation_.set_quality(EvaluationQuality::interactive);
  return success();
}

ActionResult PropertyCommands::stream_properties(const std::vector<PropertyEdit> &edits) {
  if (!editor_.session_.transaction)
    return failure("streamed property edits require an active transaction");
  for (const auto &target : editor_.session_.transaction->captured_targets) {
    if (!editor_.session_.document.contains_node(target) && !editor_.session_.document.surface_materials.find(target)) {
      const auto before = editor_.session_.transaction->history_before.value_or(
          editor_.session_.transaction->before);
      editor_.session_.transaction.reset();
      editor_.restore(before);
      return failure(
          "captured edit target became unavailable; transaction cancelled");
    }
  }
  if (editor_.view_edits(edits)) return editor_.apply_view_node_edits(edits);
  if (const auto colors = editor_.colors.edit_color_properties(edits, "Set Color")) return *colors;
  const auto previous_revision = editor_.session_.document.mutation_revision();
  // Each streamed step publishes a new revision, which invalidates the
  // playback cache on the next step; retaining its scene copy is pure waste.
  editor_.evaluation_.defer_playback_retention();
  auto result = apply_unsolved_edits(editor_, edits, editor_.session_.transaction->captured_targets);
  if (!result.ok) return result;
  if (const auto held = keep_held_children_in_place(editor_); !held.ok) return held;
  editor_.session_.transaction->position_feedback_excluded |= editor_.timeline_.auto_key || edits.empty() ||
      !std::ranges::all_of(edits, [](const PropertyEdit& edit) {
        return edit.id == kTransformPositionX || edit.id == kTransformPositionY;
      }) || previous_revision != editor_.session_.transaction->position_revision.value_or(
          editor_.session_.transaction->before.document.mutation_revision());
  editor_.session_.transaction->position_revision = editor_.session_.document.mutation_revision();
  return result;
}

ActionResult PropertyCommands::stream_move(Point position) {
  if (!is_finite(position.x) || !is_finite(position.y))
    return failure("move coordinates must be finite");
  if (editor_.session_.transaction) {
    const auto previous_revision = editor_.session_.document.mutation_revision();
    const auto &before = editor_.session_.transaction->before.document;
    if (!editor_.session_.transaction->before.selection.primary) {
      return failure("primary transform became unavailable");
    }
    const auto primary = *editor_.session_.transaction->before.selection.primary;
    auto& sampled_cache = editor_.session_.transaction->sampled_before;
    if (!sampled_cache || sampled_cache->first != editor_.timeline_.current_frame)
      sampled_cache.emplace(editor_.timeline_.current_frame,
          sampled_document_at_frame(before, editor_.timeline_.current_frame, before.mutation_revision(), {}));
    const Document& sampled_before = sampled_cache->second;
    const auto *primary_transform = sampled_before.transform_of(primary);
    if (!primary_transform)
      return failure("primary transform became unavailable");
    auto transform_vector = [](AffineTransform matrix, Point vector) {
      const auto origin = transform_point(matrix, {});
      const auto endpoint = transform_point(matrix, vector);
      return Point{endpoint.x - origin.x, endpoint.y - origin.y};
    };
    const auto primary_parent = transform_input_world_matrix(sampled_before, primary);
    if (!primary_parent)
      return failure("primary parent transform became unavailable");
    const Point primary_delta{position.x - primary_transform->position.x,
                              position.y - primary_transform->position.y};
    const Point world_delta = transform_vector(*primary_parent, primary_delta);
    Document candidate = editor_.session_.document;
    auto roots = before.hierarchy_roots(editor_.session_.transaction->captured_targets);
    drop_solved_targets(editor_, roots, {kTransformPositionX, kTransformPositionY});
    for (const auto &id : roots) {
      if (candidate.effective_lock(id, LockScope::transform)) {
        return failure("transform is locked");
      }
      for (const auto property : {kTransformPositionX, kTransformPositionY})
        if (auto refusal = selected_layer_channel_refusal(before, id, property); !refusal.empty())
          return failure(std::move(refusal));
      const auto root_parent = transform_input_world_matrix(sampled_before, id);
      const auto root_inverse =
          root_parent ? inverse(*root_parent) : std::nullopt;
      if (!root_inverse)
        return failure("selected parent transform cannot be inverted");
      Point delta = transform_vector(*root_inverse, world_delta);
      const auto* sampled_transform = sampled_before.transform_of(id);
      if (!sampled_transform) return failure("selected transform became unavailable");
      // Stage only the moved channels. Active tracks use the gesture-start sample;
      // disabled tracks keep their keys and receive ordinary base edits instead.
      for (const auto property : {kTransformPositionX, kTransformPositionY}) {
        // Setup Mode edits a Bone's setup: never a key.
        if ((editor_.tools_.rig_setup_mode && bone_of(before, id)) ||
            !animation_edit_keys(before, id, property, editor_.timeline_.auto_key)) continue;
        auto& component_delta = property == kTransformPositionX ? delta.x : delta.y;
        const double start = property == kTransformPositionX
            ? sampled_transform->position.x : sampled_transform->position.y;
        if (!candidate.upsert_animation_key(id, std::string(property), editor_.timeline_.current_frame,
                start + component_delta, editor_.timeline_.default_interpolation)) {
          const auto restore_point = editor_.session_.transaction->history_before.value_or(editor_.session_.transaction->before);
          editor_.session_.transaction.reset();
          std::string refusal;
          if (const auto* layer = editor_.session_.document.animation_layer_record_target(id, property))
            refusal = animation_layer_record_refusal(editor_.session_.document, *layer, id, property, editor_.timeline_.current_frame);
          editor_.restore(restore_point);
          return failure(refusal.empty() ? "Animated move failed atomically" : refusal);
        }
        component_delta = 0.0;
      }
      auto translate = [delta](TransformIntent &transform) {
        transform.position.x += delta.x;
        transform.position.y += delta.y;
        if (transform.affine) {
          (*transform.affine)[4] += delta.x;
          (*transform.affine)[5] += delta.y;
        }
      };
      if (replace_object_transform(candidate, before, id, translate) !=
          TransformReplace::replaced)
        return failure("collective move failed");
    }
    editor_.session_.document = std::move(candidate);
    if (const auto held = keep_held_children_in_place(editor_); !held.ok) return held;
    editor_.session_.transaction->position_feedback_excluded |= editor_.timeline_.auto_key ||
        previous_revision != editor_.session_.transaction->position_revision.value_or(before.mutation_revision());
    editor_.session_.transaction->position_revision = editor_.session_.document.mutation_revision();
    editor_.evaluate();
    return success();
  }
  return stream_properties({{std::string(kTransformPositionX), position.x},
                            {std::string(kTransformPositionY), position.y}});
}

ActionResult SessionCommands::commit_transaction(bool evaluate_after_commit) {
  if (!editor_.session_.transaction)
    return failure("no edit transaction is active");
  auto transaction = std::move(*editor_.session_.transaction);
  editor_.session_.transaction.reset();
  Snapshot history_before = transaction.history_before
      ? std::move(*transaction.history_before)
      : std::move(transaction.before);
  if (!editor_.session_.text_edit && (!(history_before.document == editor_.session_.document) ||
                      !(history_before.selection == editor_.session_.selection) || !(history_before.pixel_selection == editor_.session_.pixel_selection))) {
    const bool position_only = !transaction.position_feedback_excluded &&
        transaction.position_revision == editor_.session_.document.mutation_revision() && !editor_.timeline_.auto_key;
    editor_.push_history(std::move(transaction.label), std::move(history_before),
                 position_only ? transaction.captured_targets : std::vector<Uuid>{});
    for (auto color = transaction.recent_colors.rbegin(); color != transaction.recent_colors.rend(); ++color)
      editor_.session_.document.swatches.note_recent_color(*color);
  }
  editor_.evaluation_.set_quality(transaction.kept_quality.value_or(EvaluationQuality::preview));
  if (evaluate_after_commit) editor_.evaluate();
  return success();
}

ActionResult SessionCommands::cancel_transaction() {
  if (!editor_.session_.transaction)
    return failure("no edit transaction is active");
  const auto before = editor_.session_.transaction->history_before.value_or(
      editor_.session_.transaction->before);
  const auto keys = editor_.session_.transaction->explicit_key_targets ? std::optional{before.timeline_selection} : editor_.session_.transaction->key_selection;
  const auto typing = editor_.session_.transaction->typing_before;
  const auto background = editor_.session_.transaction->artboard_background && !editor_.session_.transaction->captured_targets.empty()
      ? std::optional<Uuid>{editor_.session_.transaction->captured_targets.front()} : std::nullopt;
  const auto quality = editor_.session_.transaction->kept_quality.value_or(EvaluationQuality::preview);
  editor_.session_.transaction.reset();
  editor_.evaluation_.set_quality(quality);
  if(background) {
    // Roll back only this backdrop. Keep navigation/selection made while closing
    // the picker, and do not prune live object geometry for a paint-only cancel.
    if(const auto* board=before.document.find_artboard(*background))
      (void)editor_.session_.document.set_artboard_background(*background,board->background,board->transparent_background);
    editor_.evaluate();
  } else editor_.restore(before);
  if (keys) editor_.timeline_.timeline_selection = *keys;
  if (typing && editor_.session_.text_edit) editor_.session_.text_edit->typing = *typing;
  return success();
}

ActionResult PropertyCommands::set_properties(const std::vector<PropertyEdit> &edits,
                                              std::string label) {
  if (editor_.session_.transaction)
    return failure("a separate edit transaction is already active");
  if (editor_.session_.selection.ordered.empty())
    return failure("a selection is required before editing");
  if (editor_.view_edits(edits)) {
    const auto before = editor_.snapshot();
    const auto result = editor_.apply_view_node_edits(edits);
    if (result.ok && !(before.document == editor_.session_.document)) editor_.push_history(std::move(label), before);
    return result;
  }
  return set_target_properties(edits, editor_.session_.selection.ordered, std::move(label));
}



std::uint64_t SessionCommands::document_session_generation() const noexcept { return editor_.session_.document_session_generation; }

std::uint64_t SessionCommands::document_restore_generation() const noexcept { return editor_.session_.document_restore_generation; }

std::uint64_t SessionCommands::selection_intent_generation() const noexcept { return editor_.session_.selection_intent_generation; }

} // namespace vecto::core
