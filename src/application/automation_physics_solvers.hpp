#pragma once
// API-041 (docs/slices/API-041-granular-liquid-rope.md): the Rope and FLIP Fluid/Granular part of API-027's physics
// describe and edits. The edits only validate explicit targets and queue the desktop's own PhysicsCommands (or, for
// the animatable Rope Stretchiness, its PropertyCommands edit); automation_physics_edits.cpp runs them in one
// AutomationCommandScope.
#include "vecto/core/automation_physics.hpp"

#include <functional>
#include <optional>
#include <vector>

namespace vecto::core {
class Document;
class EditorCore;
namespace physics_solvers {
using Step = std::function<ActionResult()>;
[[nodiscard]] bool solver_kind(PhysicsEditKind kind) noexcept;
// Appends the Rope and FLIP Fluid/Granular tags whose owners `listed` accepts while `room` allows.
void describe(const Document& document, const std::function<bool(const Uuid&)>& listed,
              const std::function<bool()>& room, PhysicsDescribeResult& result);
// Validates a solver edit of the resolved `ids`: per-target or per-value refusals go to `refused`, a call-level
// refusal is returned; otherwise the native steps are appended to `steps`.
[[nodiscard]] std::optional<LifecycleRefusal> plan(EditorCore& editor, const PhysicsEditRequest& request,
                                                   const std::vector<Uuid>& ids,
                                                   std::vector<PropertyTargetRefusal>& refused,
                                                   std::vector<Step>& steps);
}  // namespace physics_solvers
}  // namespace vecto::core
