#pragma once
// Placement capture shared by Pin to Surface (Corner Pin and Envelope) and Follow Surface: graphs
// built on a candidate document with a Surface Sample at the unit placements (Hold off) are
// evaluated once on the playhead's frame, and each requested sample's four corners in its owner's
// space (with the tracker's lens converted there) give the quad the placements are captured in,
// exactly as playback converts it, so nothing moves on that frame.
#include "vecto/core/action_result.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/track_ref.hpp"
#include "vecto/core/tracking_lens.hpp"
#include "vecto/core/tracking_surface.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {
class Document;
class EditorCore;

struct SurfaceCaptured final {
  SurfaceQuad quad{};  // the surface's corners in the sample owner's space on the frame
  TrackingLens lens;   // the tracker's lens in that space (none: a plain homography)
};
// Whether `object` is `tracker` or lies on the footage carrying it (or contains it): a sample of
// the tracker driving it would be a cycle.
[[nodiscard]] bool tracking_carries(const Document&, const Uuid& tracker, const Uuid& object);
// One entry per `samples` (graph, Surface Sample node), or none with `error` (a lost frame, the
// surface out of the owner's coordinate domain).
[[nodiscard]] std::optional<std::vector<SurfaceCaptured>> capture_surface_samples(
    const Document& candidate, double frame, const std::vector<std::pair<NodeGraphRef, Uuid>>& samples, const TrackRef& surface,
    std::string& error);

// The Envelope route shared by Pin to Surface · Envelope (Bilinear) and Follow Surface (Perspective;
// tracking_pin_envelope.cpp): vector `artworks` are wrapped in a new Envelope (Destinations, resting
// on its cage) whose corners an Envelope Surface Pin graph drives from `surface`, captured on the
// playhead's frame so nothing moves; one undo entry `label`. A refusal leaves the document, the
// selection, undo and redo as they were.
struct SurfaceEnvelopeWrap final {
  EnvelopeInterpolation interpolation{EnvelopeInterpolation::bilinear};
  std::string_view label;  // the undo entry
  std::string name;        // the Envelope's name before " · <surface>" (empty: the wrap's own name)
  std::string message;     // the status on success
};
[[nodiscard]] ActionResult wrap_in_surface_envelope(EditorCore&, const std::vector<Uuid>& artworks, const TrackRef& surface,
                                                    const SurfaceEnvelopeWrap&);
}  // namespace vecto::core
