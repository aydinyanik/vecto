#include "vecto/core/automation_splat_points.hpp"
#include "automation_command_scope.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/splat_point_commands.hpp"

#include <utility>

// Point Cloud > Mesh (docs/features/gaussian-splats.md section 12): the point selection, Delete
// Points and the Mesh job of one explicit Gaussian Splat through SplatPointCommands, exactly as the
// canvas marquee, the Delete key and the inspector's Mesh / Stop button run them. The desktop's own
// timer advances the job and places the finished mesh; nothing here places an object.
namespace vecto::core {
namespace {

LifecycleRefusal refuse(std::string code, std::string message) {
  return {std::move(code), std::move(message)};
}

// The Gaussian Splat an ID names; `code` says why it names none.
const ImageIntent* splat_of(const Document& document, const std::string& text, const char*& code) {
  for (const auto& id : document.visible_order()) {
    if (id.text() != text) continue;
    const auto* image = document.raster.find_image(id);
    if (image && image->splat) return image;
    code = "not_splat";
    return nullptr;
  }
  code = "not_found";
  return nullptr;
}

// Whether the Mesh job of `owner` is being built or waits to be placed.
bool mesh_running(const SplatPointCommands& points, const Uuid& owner) {
  return points.meshing() && points.progress().owner == owner;
}

}  // namespace

SplatPointsStatus AutomationCommands::splat_points_status(const std::string& target) const {
  SplatPointsStatus result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) {
    result.refusal = refuse("document_closed", "No document is open");
    return result;
  }
  const char* code{};
  const auto* image = splat_of(session.document, target, code);
  if (!image) {
    result.refusal = refuse(code, "Name a Gaussian Splat");
    return result;
  }

  const auto owner = image->id;
  const SplatPointCommands& points = editor_.splat_points;
  const auto& progress = points.progress();
  result.target = std::string(owner.text());
  result.selected = points.selected(owner).size();
  result.running = mesh_running(points, owner);
  // The last job's message belongs to the object it meshed.
  if (progress.owner == owner) {
    result.message = progress.message;
    result.fraction = progress.fraction;
  }
  return result;
}

SplatPointsReceipt AutomationCommands::edit_splat_points(const AutomationState& expected,
                                                         const SplatPointsRequest& request) {
  using Action = SplatPointsAction;
  auto& points = editor_.splat_points;
  SplatPointsReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };

  const auto action = request.action;
  if (action == Action::stop) {
    // The inspector's Stop works in any editing state, so it does not compare `expected`.
    if (!editor_.session_.document_open) return finish(refuse("document_closed", "No document is open"));
  } else if (auto refusal = edit_precondition(expected)) {
    return finish(std::move(refusal));
  }

  const auto& document = editor_.session_.document;
  const char* code{};
  const auto* image = splat_of(document, request.target, code);
  if (!image) {
    receipt.refused.push_back({request.target, {}, code});
    return finish(refuse("refused_targets", "Name a Gaussian Splat; nothing changed"));
  }
  const auto owner = image->id;
  receipt.target = owner;

  if (action == Action::select) {
    if (request.points.has_value() == request.box.has_value()) {
      return finish(refuse("invalid_request", "Name either points or a box"));
    }
    if (request.points && request.points->size() > kSplatPointIndices) {
      return finish(refuse("limit_exceeded",
                           "Name at most 1024 point indices per call; add more with mode add or select with a box"));
    }
    const auto gesture = request.gesture;
    if (gesture != SelectionGesture::replace && gesture != SelectionGesture::add &&
        gesture != SelectionGesture::toggle) {
      return finish(refuse("invalid_request", "Points are selected by replacing, adding or toggling"));
    }
  }
  if (action == Action::delete_selected && document.effective_lock(owner, LockScope::full_branch)) {
    receipt.refused.push_back({request.target, {}, "locked"});
    return finish(refuse("refused_targets", "The Gaussian Splat is locked; nothing changed"));
  }
  if (action == Action::mesh && points.meshing()) {
    return finish(refuse("busy", "A mesh is being built; wait for it or stop it first"));
  }

  ActionResult result{true, {}};
  switch (action) {
    case Action::select:
      if (request.points) {
        result = points.select(owner, *request.points, request.gesture);
      } else {
        result = points.select_box(owner, request.box->minimum, request.box->maximum, request.gesture);
      }
      break;
    case Action::clear:
      // Another object's point selection is not this target's to clear.
      if (!points.selected(owner).empty()) points.clear_selection();
      break;
    case Action::delete_selected: {
      AutomationCommandScope scope(editor_);
      result = points.delete_selected(owner);
      const auto outcome = scope.finish(result.ok);
      receipt.committed = result.ok;
      receipt.history_recorded = result.ok && outcome.recorded;
      receipt.label = outcome.label;
      break;
    }
    case Action::mesh:
      result = points.mesh(owner, request.all);
      break;
    case Action::stop:
      // Only this target's job: a mesh of another object keeps running.
      if (mesh_running(points, owner)) points.stop_mesh();
      break;
  }
  if (!result.ok) return finish(refuse("operation_failed", result.message));

  const bool job_message = action == Action::mesh || action == Action::stop;
  if (!job_message) {
    receipt.message = result.message;
  } else if (points.progress().owner == owner) {
    receipt.message = points.progress().message;
  }
  receipt.selected = points.selected(owner).size();
  receipt.running = mesh_running(points, owner);
  return finish();
}

}  // namespace vecto::core
