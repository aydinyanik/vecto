// API-040 document color management: the describe of the document's color settings and per-object Precision, and
// one ColorCommands command per edit (docs/slices/API-040-color-management.md).
#include "vecto/core/automation_color.hpp"
#include "automation_command_scope.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/editor_core.hpp"

#include <algorithm>
#include <unordered_map>

namespace vecto::core {
namespace {
LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }
}  // namespace

ColorDescribeResult AutomationCommands::describe_color(std::span<const std::string> targets) const {
  ColorDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  if (targets.size() > kColorTargets) { result.refusal = refuse("limit_exceeded", "Name at most 256 targets"); return result; }
  const auto& document = editor_.session_.document;
  const auto& color = document.color;
  result.profile = color.color_profile();
  result.intent = color.color_intent();
  result.cmyk_profile = color.cmyk_profile();
  result.proof = color.proof_setup();
  result.blend_mode_space = color.blend_mode_space();
  result.compositing_precision = color.compositing_precision();
  result.rendering_space = color.rendering_space();
  const auto order = document.visible_order();
  const auto effective = document.precision_overrides();
  std::unordered_map<std::string_view, const Uuid*> nodes;  // untrusted text is never interned
  for (const auto& id : order) {
    nodes.emplace(id.text(), &id);
    const auto* object = document.object_of(id);
    if (!object || !object->precision) continue;
    if (result.overrides.size() == kColorOverrides) { result.overrides_truncated = true; continue; }
    result.overrides.emplace_back(id.text());
  }
  for (const auto& board : document.artboards())
    result.artboards.push_back({board.id, board.name, board.settings.output_profile, board.settings.output_icc});
  for (const auto& name : targets) {
    const auto found = nodes.find(name);
    const auto* object = found == nodes.end() ? nullptr : document.object_of(*found->second);
    if (!object) { result.refused.push_back({name, {}, "not_found"}); continue; }
    const auto inherited = effective.find(*found->second);
    result.objects.push_back({name, object->precision,
                              inherited == effective.end() ? result.compositing_precision : inherited->second});
  }
  if (!result.refused.empty()) result.refusal = refuse("refused_targets", "Some targets are not objects");
  return result;
}

ColorEditReceipt AutomationCommands::edit_color(const AutomationState& expected, const ColorEditRequest& request) {
  ColorEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  using Kind = ColorEditKind;
  const auto& document = editor_.session_.document;
  std::vector<Uuid> ids;
  switch (request.kind) {
    case Kind::cmyk_profile:
      if (request.change == ColorChange::editing)
        return finish(refuse("invalid_request", "A CMYK profile change is assign or convert"));
      if (request.cmyk_profile && !valid_icc_reference(request.cmyk_profile))
        return finish(refuse("invalid_value", "Invalid CMYK profile"));
      break;
    case Kind::proof_setup:
      if (!request.proof_profile && !request.proof_intent && !request.simulate_paper && !request.simulate_ink)
        return finish(refuse("invalid_request", "Name at least one proof setting"));
      if (request.proof_profile && *request.proof_profile && !valid_icc_reference(*request.proof_profile))
        return finish(refuse("invalid_value", "Invalid printer profile"));
      break;
    case Kind::object_precision: {
      if (request.targets.empty() || request.targets.size() > kColorTargets)
        return finish(refuse("limit_exceeded", "Name 1 to 256 targets"));
      std::unordered_map<std::string_view, Uuid> nodes;
      for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
      for (const auto& name : request.targets) {
        const auto found = nodes.find(name);
        if (found == nodes.end() || !document.object_of(found->second)) receipt.refused.push_back({name, {}, "not_found"});
        else if (std::ranges::find(ids, found->second) != ids.end()) receipt.refused.push_back({name, {}, "duplicate"});
        else if (document.effective_lock(found->second, LockScope::full_branch)) receipt.refused.push_back({name, {}, "locked"});
        else ids.push_back(found->second);
      }
      if (!receipt.refused.empty()) return finish(refuse("refused_targets", "Some targets cannot take a Precision"));
      break;
    }
    case Kind::artboard_output:
      if (request.output_profile && request.output_icc)
        return finish(refuse("invalid_request", "Name a built-in profile or a custom ICC profile, not both"));
      if (request.output_icc && !valid_icc_reference(request.output_icc))
        return finish(refuse("invalid_value", "Invalid output profile"));
      break;
    default: break;
  }
  // Artboard Settings › Output: the inspector edits a draft of the artboard and applies it as one step.
  std::optional<ArtboardIntent> draft;
  if (request.kind == Kind::artboard_output) {
    const auto& boards = document.artboards();
    const auto board = std::ranges::find_if(boards, [&](const ArtboardIntent& b) { return b.id.text() == request.artboard; });
    if (board == boards.end()) return finish(refuse("not_found", "No artboard " + request.artboard));
    draft = *board;
    draft->settings.output_profile = request.output_profile;
    draft->settings.output_icc = request.output_icc;
    if (draft->settings == board->settings) { receipt.committed = true; return finish(); }
  }

  auto& colors = editor_.colors;
  AutomationCommandScope scope(editor_);
  ActionResult result{true, {}};
  switch (request.kind) {
    case Kind::profile:
      result = request.change == ColorChange::editing
          ? colors.set_document_color_profile(request.profile)
          : colors.change_document_color_profile(request.profile, request.change == ColorChange::assign
                                                                      ? ColorProfileChange::assign
                                                                      : ColorProfileChange::convert);
      break;
    case Kind::cmyk_profile:
      result = request.change == ColorChange::assign ? colors.set_cmyk_profile(request.cmyk_profile)
                                                     : colors.convert_cmyk_profile(request.cmyk_profile);
      break;
    case Kind::proof_setup: {
      auto setup = document.color.proof_setup();
      if (request.proof_profile) setup.profile = *request.proof_profile;
      if (request.proof_intent) setup.intent = *request.proof_intent;
      if (request.simulate_paper) setup.simulate_paper = *request.simulate_paper;
      if (request.simulate_ink) setup.simulate_ink = *request.simulate_ink;
      result = colors.set_proof_setup(std::move(setup));
      break;
    }
    case Kind::blend_mode_space: result = colors.set_blend_mode_space(request.blend_mode_space); break;
    case Kind::compositing_precision: result = colors.set_compositing_precision(request.compositing_precision); break;
    case Kind::rendering_space: result = colors.convert_rendering_space(request.rendering_space); break;
    case Kind::object_precision: result = colors.set_object_precision(ids, request.object_precision); break;
    case Kind::artboard_output: result = editor_.artboards.apply_artboard_settings(*draft); break;
  }
  const auto outcome = scope.finish(result.ok);
  if (!result.ok) return finish(refuse("operation_failed", result.message));
  receipt.committed = true;
  receipt.history_recorded = outcome.recorded;
  receipt.label = outcome.label;
  return finish();
}
}  // namespace vecto::core
