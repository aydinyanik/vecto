#include "vecto/core/automation_commands.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/cmyk_conversion.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>

namespace vecto::core {
namespace {
constexpr std::array properties{kPrimitiveWidth, kPrimitiveHeight, kTransformPositionX,
                                 kTransformPositionY, kBaseFillColor};

ActionResult validate(std::span<const RectangleStep> steps) {
  if (steps.empty() || steps.size() > 32 || steps.front().kind != RectangleStepKind::create)
    return {false, "A rectangle batch requires one initial create and at most 32 steps"};
  const auto& alias = steps.front().target;
  if (alias.empty() || alias.size() > 64 || !steps.front().property.empty())
    return {false, "Create requires a nonempty alias of at most 64 bytes"};
  for (std::size_t index = 1; index < steps.size(); ++index) {
    const auto& step = steps[index];
    if ((step.kind != RectangleStepKind::set && step.kind != RectangleStepKind::key) || step.target != alias)
      return {false, "Only set/key steps referencing the initial rectangle alias are supported"};
    if (std::ranges::find(properties, step.property) == properties.end())
      return {false, "Unsupported rectangle property: " + step.property};
    const auto binding = bind_authored_property(step.property);
    if (!binding || !binding.property->accepts(step.value))
      return {false, "Invalid typed value for " + step.property};
    if (const auto* color = std::get_if<Color>(&step.value); color && color->space != ColorSpace::srgb)
      return {false, "Rectangle automation currently accepts explicitly tagged sRGB colors"};
    if (step.kind == RectangleStepKind::key && (!std::isfinite(step.frame) ||
        (step.interpolation != AnimationInterpolation::step && step.interpolation != AnimationInterpolation::linear &&
         step.interpolation != AnimationInterpolation::spline)))
      return {false, "Invalid key frame or interpolation"};
  }
  return {true, {}};
}
}  // namespace

std::span<const std::string_view> AutomationCommands::rectangle_properties() noexcept { return properties; }

AutomationState AutomationCommands::state() const {
  const auto& session = editor_.session_;
  return {session.document.id(), session.active_artboard_id, session.document_session_generation,
          session.document_restore_generation, session.document.mutation_revision(), session.history_revision,
          session.selection_intent_generation, editor_.timeline_.current_frame, editor_.timeline_.auto_key};
}

bool AutomationCommands::busy() const noexcept {
  return editor_.session_.transaction.has_value() || editor_.session_.text_edit.has_value() ||
      editor_.session_.text_edit_start.has_value() || editor_.tools_.pencil_stroke.has_value() ||
      editor_.tools_.pen_session.has_value() || static_cast<bool>(editor_.timeline_.motion_audition) ||
      static_cast<bool>(editor_.tools_.effect_compare);
}

ActionResult AutomationCommands::history(const AutomationState& expected, bool redo) {
  if (!editor_.session_.document_open || busy()) return {false, "Editor is busy or the document is closed"};
  if (state() != expected) return {false, "Stale document or history context"};
  return redo ? editor_.session.redo() : editor_.session.undo();
}

RectangleReceipt AutomationCommands::rectangle_batch(const AutomationState& expected,
                                                       std::span<const RectangleStep> steps) {
  RectangleReceipt receipt;
  receipt.state = state();
  receipt.selection = editor_.session_.selection.ordered;
  const auto refuse = [&](std::string message) {
    receipt.result = {false, std::move(message)};
    // Candidate IDs and successful intermediate steps are not committed changes.
    receipt.steps.clear();
    for (const auto& step : steps)
      receipt.steps.push_back({{{}, step.property}, AutomationChange::refused, {}, receipt.result.message});
    receipt.alias.clear();
    receipt.created = {};
    return receipt;
  };
  if (!editor_.session_.document_open || busy()) return refuse("Editor is busy or the document is closed");
  if (receipt.state != expected) return refuse("Stale document or editing context");
  if (const auto result = validate(steps); !result.ok) return refuse(result.message);
  const auto* board = editor_.session_.document.find_artboard(expected.artboard);
  if (!board) return refuse("The requested artboard no longer exists");

  try {
    auto candidate = editor_.session_.document;
    const auto created = candidate.create_primitive(PrimitiveKind::rectangle,
        {expected.artboard, std::nullopt, board->children.size()});
    if (created.text().empty()) return refuse("Rectangle insertion was refused");
    receipt.alias = steps.front().target;
    receipt.created = created;
    receipt.steps.push_back({{created, {}}, AutomationChange::applied, {}});
    for (std::size_t index = 1; index < steps.size(); ++index) {
      const auto& step = steps[index];
      const auto binding = bind_authored_property(step.property);
      if (!animation_component_editable(candidate, {created, step.property}))
        return refuse("The rectangle property is not editable: " + step.property);
      RectangleStepResult result{{created, step.property}, AutomationChange::applied, {}};
      if (step.kind == RectangleStepKind::set) {
        const auto old = animation_base_value(candidate, created, step.property);
        if (!old || !store_bound(binding, candidate, created, step.value))
          return refuse("Base value was refused: " + step.property);
        if (*old == step.value) result.change = AutomationChange::unchanged;
      } else {
        result.key = candidate.upsert_animation_key(created, step.property, step.frame, step.value, step.interpolation);
        if (!result.key) return refuse("Key value was refused: " + step.property);
        const auto* track = candidate.find_container_animation_track(result.key->track);
        result.address.property = track->property;  // Includes the stable fill-entry UUID.
      }
      receipt.steps.push_back(std::move(result));
    }
    // Only the created rectangle changed; the rest of the session document is already finite.
    if (const std::unordered_set<Uuid> changed{created}; !candidate.finite({}, &changed))
      return refuse("The rectangle candidate is invalid");

    // Allocate the complete history and receipt before evaluating/publishing. Only the
    // candidate is edited; the live selection, tool state and dirty baseline remain intact.
    auto before = editor_.snapshot_state();
    auto after = before;
    after.selection = {};
    after.selection.ordered = {created};
    after.selection.primary = after.selection.range_anchor = created;
    after.selected_effect.reset();
    after.path_components.clear();
    after.primary_path_component.reset();
    after.selected_point_tag.reset();
    after.point_tag_editing = false;
    after.selected_constraint_tags.clear();
    const auto epoch = editor_.render_rebase_epoch();
    HistoryEntry entry{"Create Animated Rectangle",
        {before, std::make_shared<const Document>(editor_.session_.document), epoch},
        {after, std::make_shared<const Document>(candidate), epoch}};
    editor_.session_.undo.reserve(EditorCore::history_limit + 1);
    receipt.selection = {created};
    receipt.result = {true, {}};
    receipt.state.revision = candidate.mutation_revision();
    ++receipt.state.history;
    ++receipt.state.selection;

    const auto evaluate = [&](RectangleEvaluator& evaluator, const Document& document) {
      const PlaybackForeground foreground;
      const CmykConversionScope cmyk(document);
      evaluator.set_uncached_preview(false);
      return evaluator.evaluate_frame(document, expected.frame, expected.artboard).warning;
    };
    const auto warning = editor_.evaluation_.run_candidate(
        [&](RectangleEvaluator& evaluator) { return evaluate(evaluator, candidate); },
        [&](RectangleEvaluator& evaluator) { return evaluate(evaluator, editor_.session_.document); });
    if (warning) {
      receipt.state = state();
      receipt.selection = editor_.session_.selection.ordered;
      return refuse("Candidate evaluation failed: " + warning->detail);
    }

    // No event-loop reentry: the accepted frame, intent and one history entry become
    // observable together when this editor-thread command returns.
    auto& session = editor_.session_;
    session.document = std::move(candidate);
    session.selection = std::move(after.selection);
    session.selected_effect.reset();
    session.path_components.clear();
    session.primary_path_component.reset();
    session.selected_point_tag.reset();
    session.point_tag_editing = false;
    session.selected_constraint_tags.clear();
    session.freeform_point_entry.reset();
    session.freeform_point_selection.clear();
    ++session.selection_intent_generation;
    editor_.append_history(std::move(entry));
    session.redo.clear();
    ++session.history_revision;
    editor_.timeline_.keyframe_commit_feedback.reset();
    receipt.committed = true;
    return receipt;
  } catch (const std::exception& error) {
    receipt.state = state();
    receipt.selection = editor_.session_.selection.ordered;
    return refuse(error.what());
  }
}

}  // namespace vecto::core
