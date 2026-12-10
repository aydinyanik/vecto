#pragma once
// Deformer commands: Grid Warp knots and handles, deformer targets, noise remaps and Spline references.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/tool_session.hpp"
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/motion_audition.hpp"
#include "vecto/core/motion_path_range.hpp"
#include "vecto/core/keyframe_commit_feedback.hpp"
#include "vecto/core/visibility_ranges.hpp"
#include "vecto/core/editorial.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/shape_builder.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

// Owned by Editor as `deformers`; borrows the owning Editor, which outlives it.
class DeformerCommands final {
 public:
  explicit DeformerCommands(EditorCore& editor) noexcept : editor_(editor) {}
  DeformerCommands(const DeformerCommands&) = delete;
  DeformerCommands& operator=(const DeformerCommands&) = delete;
  ActionResult set_spline_references(const Uuid& id, std::optional<Uuid> spline,
                                     std::optional<Uuid> rail = std::nullopt);
  ActionResult stream_noise_remap(const Uuid& id, std::vector<SplineProfilePoint> remap);
  ActionResult set_noise_remaps(const std::vector<Uuid>& ids,
      const std::vector<SplineProfilePoint>& remap, bool replace_values = false);
  ActionResult set_noise_remap(const Uuid& id, std::vector<SplineProfilePoint> remap);
  // Per-kind Affects defaults across the current heterogeneous selection.
  ActionResult reset_deformer_targets();
  ActionResult stream_grid_warp_handle(const Uuid& id, std::size_t index,
                                       bool vertical, Point normalized_vector);
  ActionResult stream_grid_warp_knot(const Uuid& id, std::size_t index,
                                     Point normalized_position);
  ActionResult set_grid_warp_knots(const Uuid& id,
                                   std::vector<GridWarpKnot> knots);
  ActionResult resize_grid_warp(const Uuid& id, std::uint32_t columns,
                                std::uint32_t rows);
  // Envelope Coordinate Mode of the selected Envelopes (envelope_coordinates.hpp): static corners
  // are converted so the content stays in place; keyed or graph-driven ones keep their values and
  // are counted in `kept`. One undo step through the ordinary active-track and Auto Key rules.
  ActionResult set_envelope_coordinate_mode(EnvelopeCoordinateMode mode, std::size_t& kept);
  // Resets one corner coordinate (0..7, TL x .. BL y) of each selected Envelope to its rest under
  // its own sampled mode and cage.
  ActionResult reset_envelope_corner(std::size_t component);
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
