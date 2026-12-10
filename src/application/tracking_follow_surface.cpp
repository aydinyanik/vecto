// Follow Surface (TRACK-002; docs/features/motion-tracking.md 9): vector shapes are wrapped in a
// Perspective Envelope whose corners an Envelope Surface Pin graph drives from a surface track
// (tracking_pin_envelope.cpp), captured on the playhead's frame. The Envelope maps the shapes'
// evaluated (animated) outlines through the surface's motion relative to that frame, at evaluation
// time and perspective-exactly (envelope_path_projection.hpp): a keyed roto shape keeps its own
// animation, anchors added later follow, and authored points are never rewritten.
#include "tracking_surface_capture.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/surface_pin.hpp"
#include "vecto/core/tracking_commands.hpp"

#include <algorithm>

namespace vecto::core {
bool TrackingCommands::followable(const Uuid& object) const { return envelope_pinnable({object}); }

ActionResult TrackingCommands::follow_surface(const std::vector<Uuid>& shapes, const TrackRef& surface) {
  const auto& document = editor_.session_.document;
  if (shapes.empty() || !envelope_pinnable(shapes))
    return {false, "Follow Surface wraps vector shapes or groups: select the mask or shape to follow"};
  // A shape already following (its Envelope is surface-pinned) would follow twice.
  for (const auto& id : document.hierarchy_roots(shapes))
    if (const auto parent = document.parent_of(id); parent && !surface_pins(document, *parent).empty())
      return {false, "\"" + std::string(document.name_of(id)) +
                         "\" already moves with a surface: edit its Envelope's corners on the canvas, or remove that Envelope first"};
  return wrap_in_surface_envelope(editor_, shapes, surface,
      {EnvelopeInterpolation::perspective, "Follow Surface", "Follow Surface",
       "The shape follows the surface in perspective, keeping its own animation"});
}
}  // namespace vecto::core
