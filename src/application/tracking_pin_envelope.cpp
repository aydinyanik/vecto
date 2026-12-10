// Pin to Surface · Envelope and Follow Surface (TRACK-002; docs/features/motion-tracking.md 4.8, 8.2,
// 9): vector artwork is wrapped in a new Envelope through the shared selection-aware wrap (one
// Envelope over the selected roots, its cage fitted to their bounds; AGENTS.md rule 6), switched to
// Destinations mode resting on its cage corners, and an Envelope Surface Pin graph drives its corners
// (surface_pin.hpp), captured so nothing moves on the pin frame. Pin to Surface keeps the Bilinear
// interior; Follow Surface uses the Perspective one (the homography of the cage onto the corners),
// so the wrapped shape's own animated outline, including anchors added later, moves with the surface
// in perspective. The wrap and the pin are one undo step; a refused pin leaves undo and redo as they
// were.
#include "tracking_surface_capture.hpp"

#include "vecto/core/creation_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/envelope_coordinates.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/surface_pin.hpp"
#include "vecto/core/tracking_commands.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
// Vector artwork an Envelope can wrap (the deformer host kinds, not raster, video or Masks).
bool vector_artwork(const Document& doc, const Uuid& id) {
  return doc.find_text(id) || doc.find_group(id) || doc.find_boolean(id) || doc.find_primitive(id) ||
         doc.find_path(id) || doc.find_generate_modifier(id) || doc.find_instance(id);
}
}  // namespace

bool TrackingCommands::envelope_pinnable(const std::vector<Uuid>& artworks) const {
  const auto& doc = editor_.session_.document;
  return !artworks.empty() &&
         std::ranges::all_of(artworks, [&](const Uuid& id) { return pinnable(id) && vector_artwork(doc, id); });
}

ActionResult wrap_in_surface_envelope(EditorCore& editor, const std::vector<Uuid>& artworks, const TrackRef& surface,
                                      const SurfaceEnvelopeWrap& wrap) {
  auto& session = editor.session_;
  const double frame = editor.timeline_.current_frame;
  const auto* tracker = session.document.motion_tracking.find(surface.tracker);
  const auto* track = tracker ? tracker->points.find(surface.track) : nullptr;
  if (!track) return {false, "Pick a surface track"};
  if (!track->surface) return {false, "\"" + track->name + "\" is a point track: pick a surface track"};
  if (session.transaction) return {false, "Finish the current edit first"};
  if (std::ranges::any_of(artworks, [&](const Uuid& id) { return tracking_carries(session.document, surface.tracker, id); }))
    return {false, "Select artwork to pin (not the footage or its Motion Tracker)"};
  const auto before = editor.snapshot();
  // The wrap pushes its own entry, which would clear redo: redo is set aside and put back, so a
  // refused pin leaves it intact and a successful one clears it through its own single entry.
  auto redo = std::move(session.redo);
  session.redo.clear();
  const auto roots = session.document.hierarchy_roots(artworks);
  session.selection.ordered = roots;
  session.selection.primary = roots.front();
  // The established wrap: Create as parent (one undo entry, replaced below by the whole pin).
  const auto wrapped = editor.creation.create_deformer(DeformerKind::envelope, CreationMode::parent);
  const auto fail = [&](std::string message, bool pushed) -> ActionResult {
    if (pushed) session.undo.pop_back();  // the wrap's own entry
    editor.restore(before);
    session.redo = std::move(redo);
    return {false, std::move(message)};
  };
  if (!wrapped.ok) return fail(wrapped.message, false);
  const auto envelope = session.selection.primary.value_or(Uuid{});
  auto candidate = session.document;
  const auto* created = candidate.find_bend(envelope);
  if (!created || created->kind != DeformerKind::envelope) return fail("Cannot wrap the artwork in an Envelope", true);
  // Destinations resting on the cage corners: the content is unchanged.
  auto bend = *created;
  bend.envelope_coordinate_mode = EnvelopeCoordinateMode::destinations;
  bend.envelope_interpolation = wrap.interpolation;
  for (std::size_t i = 0; i < 4; ++i) bend.envelope_corners[i] = envelope_rest_corner(bend.envelope_coordinate_mode, bend.width, bend.height, i);
  const auto cage = bend.envelope_corners;
  if (!candidate.replace_bend(envelope, std::move(bend))) return fail("Cannot set up the Envelope", true);
  if (!wrap.name.empty()) (void)candidate.rename_node(envelope, wrap.name + " · " + track->name);
  auto tag = make_surface_pin_envelope(candidate, envelope, surface, kSurfaceUnitCorners);
  if (!tag) return fail("Cannot build the Surface Pin graph", true);
  // The capture pass reads a genuinely tracked sample (Hold off); the pin keeps Hold on.
  for (auto& node : tag->nodes) if (graph_is_surface_sample(node.kind)) node.boolean_values[0] = false;
  const NodeGraphRef ref{envelope, tag->id};
  auto graphs = candidate.object_of(envelope)->node_graphs;
  graphs.push_back(std::move(*tag));
  if (!candidate.replace_node_graphs(envelope, std::move(graphs))) return fail("Cannot pin artwork on a locked object", true);
  const auto pin = parse_surface_pin(*node_graph(candidate, ref));
  if (!pin) return fail("Cannot build the Surface Pin graph", true);
  std::string problem;
  const auto captured = capture_surface_samples(candidate, frame, {{ref, pin->sample}}, surface, problem);
  if (!captured) return fail(problem, true);
  // Placements: the cage corners in the surface's UV on this frame, so nothing moves now.
  auto next = *node_graph(candidate, ref);
  graph_node(next, pin->sample)->boolean_values[0] = true;
  for (std::size_t c = 0; c < 4; ++c) {
    const auto uv = surface_uv(captured->front().quad, cage[c], captured->front().lens);
    if (!uv || !std::isfinite(uv->x) || !std::isfinite(uv->y) || std::abs(uv->x) > 1000 || std::abs(uv->y) > 1000)
      return fail("The artwork lies beyond the surface's horizon on this frame", true);
    auto* node = graph_node(next, pin->placements[c]);
    node->input_values[0] = uv->x; node->input_values[1] = uv->y;
  }
  if (!candidate.replace_graph(ref, std::move(next))) return fail("Cannot build the Surface Pin graph", true);
  session.document = std::move(candidate);
  editor.evaluate();
  session.undo.pop_back();
  session.redo = std::move(redo);
  editor.push_history(std::string(wrap.label), before);
  return {true, wrap.message};
}

ActionResult TrackingCommands::pin_to_surface_envelope(const std::vector<Uuid>& artworks, const TrackRef& surface) {
  if (!envelope_pinnable(artworks))
    return {false, "An Envelope pin wraps vector shapes or groups: pin raster artwork with Corner Pin (perspective)"};
  return wrap_in_surface_envelope(editor_, artworks, surface,
      {EnvelopeInterpolation::bilinear, "Pin to Surface · Envelope", {},
       "Pinned with an Envelope: its corners follow the surface; inside it is a bilinear deformation"});
}
}  // namespace vecto::core
