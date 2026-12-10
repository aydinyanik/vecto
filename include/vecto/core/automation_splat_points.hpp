#pragma once
// Point Cloud > Mesh for the automation bridge (docs/features/gaussian-splats.md section 12): the
// point selection of one explicit Gaussian Splat, Delete Points and the start and stop of its Mesh
// job, each through SplatPointCommands exactly as the canvas and the inspector run them. The
// desktop's own timer advances the job and places the finished mesh as the one "Mesh Points" step.
#include "vecto/core/automation_commands.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {

// One select names at most this many indices, so that the request stays inside the bridge's 16 KiB
// per edit. Larger sets are built with the add gesture or selected with a box.
inline constexpr std::size_t kSplatPointIndices = 1024;

// A side-effect free read of one Gaussian Splat's point selection and Mesh job.
struct SplatPointsStatus final {
  std::optional<LifecycleRefusal> refusal;
  std::string target;
  std::size_t selected{};  // the selected points of the target
  bool running{};          // a mesh of the target is being built or waits to be placed
  std::string message;     // that job's stage, then its result or failure (empty: none ran)
  double fraction{};
  AutomationState state;
};

enum class SplatPointsAction { select, clear, delete_selected, mesh, stop };

// A box in the object's own space, like its crop box.
struct SplatPointBox final {
  std::array<double, 3> minimum{};
  std::array<double, 3> maximum{};
};

struct SplatPointsRequest final {
  SplatPointsAction action{SplatPointsAction::select};
  std::string target;
  // select: replace, add or toggle, with exactly one of `points` and `box`.
  SelectionGesture gesture{SelectionGesture::replace};
  std::optional<std::vector<std::uint32_t>> points;  // indices into the capture the object shows
  std::optional<SplatPointBox> box;
  bool all{};  // mesh: every shown point, whatever is selected
};

struct SplatPointsReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  Uuid target;
  bool committed{};         // delete_selected: the document changed
  bool history_recorded{};
  std::string label;
  std::string message;
  std::size_t selected{};   // the selected points of the target afterwards
  bool running{};           // a mesh of the target is being built or waits to be placed
  AutomationState state;
};

}  // namespace vecto::core
