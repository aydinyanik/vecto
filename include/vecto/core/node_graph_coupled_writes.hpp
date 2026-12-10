#pragma once
// Coupled property publication (docs/features/motion-tracking.md 6.6): bindings whose values only
// mean something together publish together or not at all. Scoped to coupled groups, never every
// graph output: a Corner Pin's Coordinate Mode, its eight coordinates and its lens
// ("effect.<id>.corner_pin.coordinate_mode", "....top_left_x" .. "....bottom_left_y"; Strength is
// independent); an Envelope's Coordinate Mode and corners ("envelope.*", per owner); and a path's
// points ("path.point.*", per owner: a Follow Surface write never leaves a mixed outline); and a
// Solved Camera's pose and intrinsics (TRACK-003 T3b: Position X/Y/Z, Rotation X/Y/Z, Focal Length
// and Shift X/Y of a camera whose graph reads a Solved Camera Sample: one coherent sample of one
// snapshot is never published in part; other cameras' writes stay independent). When any writer of a group genuinely fails (an evaluation error, a type or range
// failure, competing writers), every write of that group this pass is dropped, so the complete
// incoming (Animated) tuple stays; the failed writer keeps its own diagnostic. Ordinary
// Valid = false is not a failure: it selects a successful fallback upstream.
#include "vecto/core/animation.hpp"
#include "vecto/core/document_value_types.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
// The coupled group a property belongs to (a stable key), or none. `camera`: its owner is a Solved Camera.
[[nodiscard]] std::optional<std::string_view> graph_coupled_group(std::string_view property, bool camera = false) noexcept;
// A writer that failed this pass: the published owner and the property ids it would have written.
struct GraphFailedWrite final {
  Uuid owner;
  std::string first, second;
};
// Drops the writes of every coupled group a failed writer belongs to (`camera`: whether an owner is a Solved Camera).
void drop_coupled_graph_writes(std::vector<AnimationSample>& writes, const std::vector<GraphFailedWrite>& failed,
                               const std::function<bool(const Uuid&)>& camera = {});
}  // namespace vecto::core
