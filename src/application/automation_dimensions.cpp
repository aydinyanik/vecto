#include "vecto/core/automation_dimensions.hpp"

#include "automation_command_scope.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <tuple>
#include <unordered_map>

// API-043 (docs/slices/API-043-remaining-creation.md): Live Dimensions through the Dimension tool's and inspector's
// own commands, and Create Selection Object from explicit members.
namespace vecto::core {
namespace {
using Nodes = std::unordered_map<std::string_view, Uuid>;
Nodes node_index(const Document& document) {
  Nodes nodes;  // existing nodes only, so untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  return nodes;
}

// The attachment point an endpoint request names among the points the Dimension tool offers on its object, or the
// refusal code: not_found (no such object), invalid_request (not exactly one locator), not_applicable (no such point).
std::optional<PointAttachment> resolve_endpoint(const Document& document, const Nodes& nodes,
                                                const AttachmentGeometry& geometry,
                                                const DimensionEndpointRequest& request, std::string& code) {
  const auto found = nodes.find(request.object);
  if (found == nodes.end()) { code = "not_found"; return std::nullopt; }
  if (int{request.anchor.has_value()} + int{request.semantic.has_value()} + int{request.ordinal.has_value()} != 1) {
    code = "invalid_request";
    return std::nullopt;
  }
  for (const auto& point : attachment_points(document, found->second, geometry(found->second))) {
    const auto& reference = point.reference;
    if ((request.ordinal && point.ordinal == *request.ordinal) ||
        (request.anchor && !reference.anchor.empty() && reference.anchor.text() == *request.anchor) ||
        (request.semantic && reference.anchor.empty() && reference.semantic == *request.semantic))
      return reference;
  }
  code = "not_applicable";
  return std::nullopt;
}
}  // namespace

DimensionDescribeResult AutomationCommands::describe_dimensions(std::span<const std::string> targets) const {
  DimensionDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) { result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result; }
  if (targets.empty() || targets.size() > kDimensionTargets) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Describe 1 to 64 objects"};
    return result;
  }
  // The displayed document and the published frame: the points and measurement the canvas shows at the playhead.
  const auto& document = editor_.session.displayed_document();
  const auto nodes = node_index(editor_.session_.document);
  const auto geometry = attachment_geometry(editor_.frame.scene().items.view());
  std::vector<Uuid> ids;
  for (const auto& text : targets) {
    const auto found = nodes.find(text);
    if (found == nodes.end()) result.refused.push_back({text, {}, "not_found"});
    else if (std::ranges::find(ids, found->second) != ids.end()) result.refused.push_back({text, {}, "duplicate"});
    else ids.push_back(found->second);
  }
  if (!result.refused.empty()) {
    result.refusal = LifecycleRefusal{"refused_targets", "Unknown targets; nothing was described"};
    return result;
  }
  for (const auto& id : ids) {
    DimensionObjectState entry;
    entry.id = id;
    if (const auto* dimension = dimension_of(document, id)) {
      entry.dimension = *dimension;
      entry.start_label = attachment_label(document, dimension->start);
      entry.end_label = attachment_label(document, dimension->end);
      entry.measurement = measure_dimension(document, *dimension, entry.problem, geometry);
    }
    auto points = attachment_points(document, id, geometry(id));
    entry.point_count = points.size();
    if (points.size() > kDimensionPoints) points.resize(kDimensionPoints);
    entry.points = std::move(points);
    result.objects.push_back(std::move(entry));
  }
  return result;
}

HierarchyReceipt AutomationCommands::create_dimension(const AutomationState& expected, const DimensionCreateRequest& request) {
  HierarchyReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (request.offset && !(*request.offset >= -1000000 && *request.offset <= 1000000))
    return finish(LifecycleRefusal{"out_of_range", "offset is -1000000 to 1000000"});
  const auto& document = editor_.session_.document;
  const auto nodes = node_index(document);
  const auto geometry = attachment_geometry(editor_.frame.scene().items.view());
  DimensionIntent dimension;
  for (const auto& [name, endpoint, into] : {std::tuple{"start", &request.start, &dimension.start},
                                             std::tuple{"end", &request.end, &dimension.end}}) {
    std::string code;
    if (const auto point = resolve_endpoint(document, nodes, geometry, *endpoint, code)) *into = *point;
    else receipt.refused.push_back({name, {}, code});
  }
  if (!receipt.refused.empty())
    return finish(LifecycleRefusal{"refused_targets", "An endpoint is not an attachment point; nothing changed"});
  // The tool's second click only offers points on the start point's artboard, and never the start point itself.
  const auto* first = document.owning_artboard(dimension.start.object);
  const auto* last = document.owning_artboard(dimension.end.object);
  if (!first || !last || first->id != last->id)
    return finish(LifecycleRefusal{"not_applicable", "Endpoints must belong to the same artboard"});
  if (dimension.start == dimension.end) return finish(LifecycleRefusal{"invalid_request", "Pick two different points"});
  if (request.offset) dimension.offset = *request.offset;
  return create_in_context(expected, request.context, false,
                           [&](CreationMode mode) { return editor_.creation.create_dimension(dimension, mode); });
}

HierarchyReceipt AutomationCommands::attach_dimension(const AutomationState& expected, const DimensionAttachRequest& request) {
  auto& session = editor_.session_;
  HierarchyReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (request.targets.empty() || request.targets.size() > kDimensionTargets)
    return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 64 Dimensions"});
  const auto& document = session.document;
  const auto nodes = node_index(document);
  std::vector<Uuid> owners;
  for (const auto& text : request.targets) {
    const auto found = nodes.find(text);
    if (found == nodes.end()) receipt.refused.push_back({text, {}, "not_found"});
    else if (std::ranges::find(owners, found->second) != owners.end()) receipt.refused.push_back({text, {}, "duplicate"});
    else if (!dimension_of(document, found->second)) receipt.refused.push_back({text, {}, "not_applicable"});
    else if (document.effective_lock(found->second, LockScope::full_branch)) receipt.refused.push_back({text, {}, "locked"});
    else owners.push_back(found->second);
  }
  std::string code;
  const auto point = resolve_endpoint(document, nodes, attachment_geometry(editor_.frame.scene().items.view()),
                                      request.point, code);
  if (!point) receipt.refused.push_back({request.start ? "start" : "end", {}, code});
  if (!receipt.refused.empty())
    return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot be edited; nothing changed"});
  const auto history = session.history_revision;
  const auto result = editor_.creation.attach_dimension_point(owners, request.start, *point);
  if (!result.ok) return finish(LifecycleRefusal{"operation_failed", result.message});
  receipt.committed = true;
  receipt.history_recorded = session.history_revision != history;
  if (receipt.history_recorded) receipt.label = std::string(editor_.session.undo_label());
  return finish();
}

HierarchyReceipt AutomationCommands::create_selection_object(const AutomationState& expected, const CreateRequest& members) {
  // The Object Manager's Create Selection Object: the members are the command's selection; it creates normally with
  // one include rule (the hierarchy path) per member root.
  if (members.references.empty()) {
    HierarchyReceipt receipt;
    receipt.refusal = edit_precondition(expected).value_or(LifecycleRefusal{"invalid_request", "Name 1 to 256 members"});
    receipt.state = state();
    return receipt;
  }
  auto request = members;
  request.mode = CreationMode::selection_aware;
  return create_in_context(expected, request, false,
                           [&](CreationMode) { return editor_.creation.create_selection_object_from_selection(); });
}
}  // namespace vecto::core
