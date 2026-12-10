#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_progress.hpp"
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include "vecto/core/tracking_plate_warp.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vecto::core {
namespace {
constexpr std::array<const char*, 4> kCornerNames{"top-left", "top-right", "bottom-right", "bottom-left"};
std::string pick_prompt(std::size_t picked) {
  return "Click the surface's " + std::string(kCornerNames[std::min<std::size_t>(picked, 3)]) + " corner (" + std::to_string(picked + 1) +
      " of 4) — corners may lie outside the frame or on plain areas";
}
// A path's first contour as a polygon (curves subdivided), at most kSurfacePolygonLimit vertices.
std::vector<Point> contour_polygon(const CanonicalPath& path, const AffineTransform& world) {
  std::vector<Point> points;
  Point current{};
  for (const auto& element : path.elements) {
    if (element.verb == PathVerb::close || (element.verb == PathVerb::move && !points.empty())) break;
    switch (element.verb) {
      case PathVerb::move: case PathVerb::close: current = element.points[0]; points.push_back(current); break;
      case PathVerb::line: current = element.points[0]; points.push_back(current); break;
      case PathVerb::quadratic:
        for (int i = 1; i <= 8; ++i) {
          const double t = i / 8., u = 1 - t;
          points.push_back({u * u * current.x + 2 * u * t * element.points[0].x + t * t * element.points[1].x,
              u * u * current.y + 2 * u * t * element.points[0].y + t * t * element.points[1].y});
        }
        current = element.points[1]; break;
      case PathVerb::cubic:
        for (int i = 1; i <= 8; ++i) {
          const double t = i / 8., u = 1 - t;
          const double a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
          points.push_back({a * current.x + b * element.points[0].x + c * element.points[1].x + d * element.points[2].x,
              a * current.y + b * element.points[0].y + c * element.points[1].y + d * element.points[2].y});
        }
        current = element.points[2]; break;
    }
  }
  if (points.size() > 1 && points.front() == points.back()) points.pop_back();
  if (points.size() > kSurfacePolygonLimit) {
    std::vector<Point> fewer;
    for (std::size_t i = 0; i < kSurfacePolygonLimit; ++i) fewer.push_back(points[i * points.size() / kSurfacePolygonLimit]);
    points = std::move(fewer);
  }
  for (auto& p : points) p = transform_point(world, p);
  return points;
}
} // namespace
ActionResult TrackingCommands::arm_surface(Uuid footage, CreationMode mode) {
  const auto result = arm(footage, mode);
  if (!result.ok) return result;
  surface_mode_ = true; picks_.clear();
  status(pick_prompt(0));
  return {true, progress_->message};
}
bool TrackingCommands::sync_surface_picks() {
  if (!armed_ || !surface_mode_) return false;
  if (editor_.session_.selection.primary != std::optional{armed_tracker_}) {
    disarm();
    status("Surface Track ended: another object is selected");
    return true;
  }
  if (picks_.empty()) return false;
  const auto displayed = displayed_source_plate(editor_.frame.scene(), *armed_);
  if (displayed && displayed->frame == picks_frame_) return false;
  picks_.clear();
  status("The frame changed — " + pick_prompt(0));
  return true;
}
ActionResult TrackingCommands::pick_surface_corner(Point position, const SourcePlate& displayed) {
  if (!armed_ || !surface_mode_) return {false, "Activate Surface Track first"};
  if (job_) return {false, "Stop the current analysis before adding a surface"};
  if (!std::isfinite(position.x) || !std::isfinite(position.y)) return {false, "Click on the canvas to pick a corner"};
  // All four corners belong to one frame: a different displayed frame starts the quad again.
  if (!picks_.empty() && !(picks_frame_ == displayed.frame)) picks_.clear();
  if (picks_.empty()) picks_frame_ = displayed.frame;
  picks_.push_back(position);
  if (picks_.size() < 4) {
    status(pick_prompt(picks_.size()));
    return {true, progress_->message};
  }
  // Corners picked counter-clockwise keep the first one and are taken clockwise, so the surface's
  // UV (its region, grid and pinned artwork) is never mirrored.
  const auto quad = clockwise_surface({picks_[0], picks_[1], picks_[2], picks_[3]});
  picks_.clear();
  const auto* armed = editor_.session_.document.motion_tracking.find(armed_tracker_);
  if (!surface_quad_usable(quad, displayed.domain.width, displayed.domain.height, armed ? armed->lens : TrackingLens{})) {
    status("Those corners do not form a convex surface near the footage — pick the four corners again in order");
    return {false, progress_->message};
  }
  return add_surface(quad, displayed);
}
ActionResult TrackingCommands::add_surface(const SurfaceQuad& quad, const SourcePlate& displayed) {
  const auto footage = *armed_;
  auto& document = editor_.session_.document;
  const auto* image = document.raster.find_image(footage);
  const auto* current = document.motion_tracking.find(armed_tracker_);
  if (!image || !image->video_source || !image->video || !current || document.motion_tracking.footage(current->owner) != footage)
    return {false, "Footage is unavailable"};
  if (current->points.size() >= kTrackingPointLimit) return {false, "This tracker holds the maximum number of tracks"};
  if (document.effective_lock(current->owner, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  auto tracker = *current;
  const auto identity = tracking_source_identity(*image, displayed);
  if (!tracker.points.empty() && identity != tracker.source) return {false, "Different footage — restore this tracker's original video"};
  if (tracker.points.empty() && !(identity == tracker.source)) { tracker.frames.reset(); tracker.algorithm.clear(); }
  tracker.source = identity;
  PointTrackIntent surface;
  surface.id = make_uuid_v7(); surface.name = next_tracking_surface_name(tracker.points);
  surface.seed = surface_centre(quad, tracker.lens); surface.seed_frame = displayed.frame;
  surface.anchors = {{displayed.frame, surface.seed, 1, quad}};
  surface.surface = std::make_shared<const SurfaceTrackSettings>(default_surface_settings());
  const auto id = surface.id;
  tracker.points.push_back(std::move(surface));
  const auto result = editor_.structural_action("Add Surface Track", [&] { return document.motion_tracking.set(tracker); });
  if (result.ok) {
    *progress_ = {}; progress_->tracker = tracker.owner; progress_->footage = footage;
    select_tracks(tracker.owner, {id});
    status("Surface added — track it forward or backward, or pick four more corners for another surface");
  }
  return result;
}
ActionResult TrackingCommands::key_surfaces(Uuid tracker, const std::vector<SurfaceKey>& keys) {
  const auto footage = editor_.session_.document.motion_tracking.footage(tracker);
  const auto displayed = displayed_source_plate(editor_.frame.scene(), footage);
  if (!displayed) return {false, "No displayed source frame available"};
  return key_surfaces(tracker, keys, *displayed);
}
ActionResult TrackingCommands::key_surfaces(Uuid tracker, const std::vector<SurfaceKey>& keys, const SourcePlate& displayed) {
  std::vector<KeyEdit> edits;
  edits.reserve(keys.size());
  const auto* intent = editor_.session_.document.motion_tracking.find(tracker);
  std::size_t points{};
  for (const auto& key : keys) {
    const auto* track = intent ? intent->points.find(key.track) : nullptr;
    if (track && !track->is_surface()) { ++points; continue; }
    edits.push_back({key.track, surface_centre(key.corners, intent ? intent->lens : TrackingLens{}), key.corners});
  }
  if (edits.empty()) return {false, points ? "Point tracks have no surface corners" : "Select a surface track"};
  return commit_keys(tracker, edits, displayed);
}
ActionResult TrackingCommands::edit_surfaces(Uuid tracker_id, const std::vector<SurfaceEdit>& edits, const std::string& label) {
  if (job_ && tracker_ == tracker_id) return {false, "Stop the current analysis before editing a tracking region"};
  auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  if (!current) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  auto tracker = *current;
  const auto indices = [&] {
    std::unordered_map<Uuid, std::size_t> result;
    std::size_t i{};
    for (const auto& point : current->points) result.emplace(point.id, i++);
    return result;
  }();
  bool changed{};
  std::size_t locked{}, points{}, refused{};
  for (const auto& edit : edits) {
    const auto at = indices.find(edit.track);
    if (at == indices.end()) continue;
    const auto& stored = current->points[at->second];
    if (!stored.is_surface()) { ++points; continue; }
    if (stored.locked) { ++locked; continue; }
    auto settings = *stored.surface;
    if (edit.region) settings.region = *edit.region;
    if (edit.exclusion) settings.exclusion = *edit.exclusion;
    if (edit.model) settings.model = *edit.model;
    if (!valid_surface_settings(settings)) { ++refused; continue; }
    if (settings == *stored.surface) continue;
    // A setting for the next run: the accepted samples stay valid and current.
    tracker.points.write(at->second).surface = std::make_shared<const SurfaceTrackSettings>(std::move(settings));
    changed = true;
  }
  std::string notes;
  if (points) notes = std::to_string(points) + (points == 1 ? " point track skipped: regions apply to surfaces" : " point tracks skipped: regions apply to surfaces");
  if (locked) notes += (notes.empty() ? "" : " · ") + tracking_locked_text(locked);
  if (refused) notes += (notes.empty() ? "" : " · ") + std::string("a region needs at least three vertices near the surface");
  if (!changed) {
    if (!notes.empty()) status(notes);
    return {locked + points + refused == 0, notes};
  }
  const auto result = editor_.structural_action(label, [&] { return document.motion_tracking.set(tracker); });
  if (result.ok && !notes.empty()) status(notes);
  return result;
}
ActionResult TrackingCommands::surface_region_from_shape(Uuid tracker_id, const std::vector<Uuid>& tracks, Uuid shape, bool exclusion) {
  auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Select a Motion Tracker"};
  const auto footage = document.motion_tracking.footage(tracker_id);
  const auto* image = document.raster.find_image(footage);
  const auto plate = displayed_source_plate(editor_.frame.scene(), footage);
  const auto world = document.world_matrix(footage);
  const auto inverse = world ? core::inverse(*world) : std::optional<AffineTransform>{};
  if (!image || !plate || !inverse || image->width <= 0 || image->height <= 0) return {false, "The footage is not shown at the playhead"};
  // The shape as shown now (its evaluated outline in world space) -> footage source px.
  std::vector<Point> outline;
  for (const auto& item : editor_.frame.scene().items)
    if (item.owner == shape && item.path && !item.path->elements.empty()) { outline = contour_polygon(*item.path, item.world_matrix); break; }
  if (outline.size() < 3) return {false, "Pick a visible closed shape on this frame"};
  const Point source{double(plate->domain.width), double(plate->domain.height)}, object{image->width, image->height};
  // Drawn over a perspective-stabilized plate: back through its warp into the raw plate.
  const auto warp = tracking_plate_warp(editor_.session.displayed_document(), footage, editor_.node_graphs.graph_evaluation().writes);
  for (auto& p : outline) {
    const auto local = transform_point(*inverse, p);
    p = tracking_local_to_source(warp.to_raw(local).value_or(local), source, object);
  }
  std::vector<SurfaceEdit> edits;
  for (const auto id : tracks) {
    const auto* point = tracker->points.find(id);
    if (!point) continue;
    if (!point->is_surface()) { edits.push_back({id, {}, {}, {}}); continue; }
    const auto quad = shown_surface(*tracker, *point, plate->frame);
    if (!quad) continue;
    std::vector<Point> uv;
    for (const auto& p : outline) if (const auto mapped = surface_uv(*quad, p)) uv.push_back(*mapped);
    if (uv.size() < 3) continue;
    SurfaceEdit edit{id, {}, {}, {}};
    (exclusion ? edit.exclusion : edit.region) = std::move(uv);
    edits.push_back(std::move(edit));
  }
  if (edits.empty()) return {false, "Select a surface shown on this frame"};
  return edit_surfaces(tracker_id, edits, exclusion ? "Exclusion from Shape" : "Region from Shape");
}
} // namespace vecto::core
