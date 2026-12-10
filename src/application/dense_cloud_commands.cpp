// Dense Point Cloud commands (TRACK-005; motion-tracking.md 4.12): the job's launch and refusals, its
// progress and stale-result rejection, and the finished capture's placement as one undo step.
#include "camera_scene_content.hpp"
#include "dense_cloud_job.hpp"
#include "spatial_similarity.hpp"
#include "tracking_auto_masks.hpp"
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/editor.hpp"
#include "vecto/core/fx_bake.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/solved_camera.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_progress.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace vecto::core {
namespace {
constexpr const char* kDiscarded = "Dense Point Cloud discarded: the tracker's solve or scene alignment changed while it ran";

std::string percent(double fraction) {
  char text[16];
  std::snprintf(text, sizeof text, "%.0f%%", 100 * std::clamp(fraction, 0.0, 1.0));
  return text;
}

std::string point_count(std::size_t points) {
  return std::to_string(points) + (points == 1 ? " point" : " points");
}

std::string seconds_text(double seconds) {
  char text[32]{};
  std::snprintf(text, sizeof(text), "%.1f s", seconds);
  return text;
}

// Where the run's time went, like Camera Track's status.
std::string timing_text(const DenseCloudTiming& timing) {
  return "decode " + seconds_text(timing.decode) + ", frames " + seconds_text(timing.reduce) + ", flow " +
      seconds_text(timing.follow) + ", measure " + seconds_text(timing.measure) + ", write " + seconds_text(timing.write);
}

// The transform of an object whose own space is the artboard's 3-D space, under a parent placed at
// `parent_world`: the inverse of that placement as position, rotation and uniform scale (pivot 0).
// None when the inverse is no such similarity (a sheared, mirrored or unevenly scaled parent).
std::optional<TransformIntent> artboard_space_transform(const SpatialMatrix& parent_world) {
  if (same_spatial_matrix(parent_world, SpatialMatrix{})) return spatial_similarity_transform(SpatialMatrix{});
  const auto local = inverse(parent_world);
  if (!local) return std::nullopt;
  return spatial_similarity_transform(*local);
}
}  // namespace

bool TrackingCommands::dense_running() const noexcept { return dense_job_ != nullptr || !dense_file_.empty(); }

ActionResult TrackingCommands::dense_point_cloud(Uuid tracker_id) {
  if (!available()) return {false, unavailable_reason()};
  if (job_ || camera_job_ || dense_running()) return {false, "Analysis is running; Stop it first"};
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Select a Motion Tracker"};
  if (!tracker->solve) return {false, "Nothing is solved yet: run Camera Track first"};
  if (tracker->solve->outcome != CameraSolveOutcome::camera_and_depth) {
    return {false, "Dense Point Cloud needs a camera with depth — " +
                       std::string(camera_solve_outcome_label(tracker->solve->outcome))};
  }
  if (!editor_.session_.path) {
    return {false, "Save the document first: the point cloud file is stored in its Bakes folder"};
  }
  const auto footage = document.motion_tracking.footage(tracker->owner);
  const auto* image = document.raster.find_image(footage);
  if (!image || !image->video) return {false, "No footage — place this tracker inside a video"};
  if (!image->video_source) return {false, "Footage is still loading"};
  if (image->digest != tracker->source.digest ||
      image->interpretation + ":" + image_decode_settings(*image) != tracker->source.interpretation) {
    return {false, "Footage changed: restore this tracker's original video"};
  }

  // The saved document's Bakes folder ("<name> Bakes" beside the file): the bake store's own
  // convention. Telling it the saved path again is a no-op once it knows it.
  const auto saved = editor_.session_.path->u8string();
  auto& store = FxBakeStore::instance();
  store.set_document_path(document.id(), std::string(saved.begin(), saved.end()));
  const auto folders = store.document_folders(document.id());
  if (folders.empty()) {
    return {false, "Save the document first: the point cloud file is stored in its Bakes folder"};
  }

  DenseCloudRequest request;
  request.tracker = tracker_id;
  request.footage = footage;
  request.solve = tracker->solve;
  request.source = tracker->source;
  request.origin_pts = tracker->frames ? tracker->frames->origin_pts : 0;
  request.reader_source = image->video_source;
  request.settings = tracker->dense;
  request.scene = camera_scene_frame(*tracker->solve, tracker->scene);
  request.folder = reference_file_path(folders.front());
  if (const auto reason = tracking_auto_masks_unavailable(tracker->auto_masks); !reason.empty()) return {false, reason};
  request.auto_masks = TrackingAutoMaskProducer::make(tracker->auto_masks, tracking_auto_mask_footage(tracker->source));
  try {
    dense_job_ = std::make_unique<DenseCloudJob>(std::move(request));
  } catch (const std::exception& e) {
    return {false, e.what()};
  }
  disarm();
  document_ = document.id();
  tracker_ = tracker_id;
  session_generation_ = editor_.session.document_session_generation();
  dense_solve_ = tracker->solve;
  dense_scene_ = tracker->scene;
  dense_file_.clear();
  dense_points_ = 0;
  *progress_ = {};
  progress_->running = true;
  progress_->tracker = tracker_id;
  progress_->footage = footage;
  progress_->message = "Dense Point Cloud — starting";
  return {true, {}};
}

bool TrackingCommands::dense_inputs_kept() const {
  const auto& document = editor_.session_.document;
  if (!editor_.session_.document_open || document.id() != document_ ||
      session_generation_ != editor_.session.document_session_generation()) {
    return false;
  }
  const auto* tracker = document.motion_tracking.find(tracker_);
  return tracker && tracker->solve == dense_solve_ && tracker->scene == dense_scene_;
}

void TrackingCommands::end_dense() {
  dense_job_.reset();
  dense_file_.clear();
  dense_points_ = 0;
  dense_solve_.reset();
  progress_->running = false;
}

void TrackingCommands::stop_dense() {
  if (dense_job_) {
    dense_job_->stop();
    progress_->message = "Stopping — nothing is kept";
    return;
  }
  // The capture is written and waits for its decode: Stop still accepts nothing.
  end_dense();
  status("Stopped — nothing changed");
}

bool TrackingCommands::poll_dense() {
  // Stale-result rejection: only the same document, tracker, solve snapshot and alignment accept.
  if (!dense_inputs_kept()) {
    end_dense();
    status(kDiscarded);
    return true;
  }
  if (!dense_job_) return false;  // the written capture waits for the desktop (dense_cloud_file)

  const auto snapshot = dense_job_->snapshot();
  auto message = "Dense Point Cloud — " + (snapshot.stage.empty() ? std::string("starting") : snapshot.stage);
  if (snapshot.total && snapshot.stage == "Reconstructing points") {
    message += " " + std::to_string(snapshot.frames) + "/" + std::to_string(snapshot.total) + " frames";
  }
  message += " (" + percent(snapshot.fraction) + ")";
  const bool changed = message != progress_->message || snapshot.finished;
  progress_->message = std::move(message);
  progress_->completed = snapshot.frames;
  if (!snapshot.finished) return changed;

  dense_job_.reset();
  // Stop accepts nothing in every phase, also after the file was written.
  if (snapshot.stopped) {
    end_dense();
    status("Stopped — nothing changed");
    return true;
  }
  if (!snapshot.error.empty()) {
    end_dense();
    status("Dense Point Cloud failed — " + snapshot.error);
    return true;
  }
  dense_file_ = snapshot.file;
  dense_points_ = snapshot.stats.points;
  dense_timing_ = timing_text(snapshot.timing);
  // Which measurement made the points (motion-tracking.md 4.12): the learned dense matcher, the
  // multi-view depth model or matching.
  if (snapshot.stats.model_matched > 0) {
    dense_timing_ = "matched by the AI matcher · " + dense_timing_;
  } else if (snapshot.stats.learned > 0 || snapshot.stats.unscaled > 0) {
    std::string source = "depth from the AI model";
    if (snapshot.stats.unscaled > 0) {
      source += " (" + std::to_string(snapshot.stats.unscaled) + " of " + std::to_string(snapshot.stats.keyframes) +
          " keyframes left out: their landmarks disagreed with the model)";
    }
    dense_timing_ = source + " · " + dense_timing_;
  }
  progress_->message = "Dense Point Cloud — loading " + point_count(dense_points_);
  return true;
}

std::optional<std::filesystem::path> TrackingCommands::dense_cloud_file() const {
  if (dense_job_ || dense_file_.empty()) return std::nullopt;
  return dense_file_;
}

void TrackingCommands::fail_dense_cloud(const std::string& message) {
  if (dense_job_ || dense_file_.empty()) return;
  end_dense();
  status("Dense Point Cloud failed — " + message);
}

ActionResult TrackingCommands::place_dense_cloud(ImageIntent capture, std::shared_ptr<const ImagePixels> pixels) {
  if (dense_job_ || dense_file_.empty()) return {false, "No Dense Point Cloud is waiting to be placed"};
  // An open edit ends first: the capture keeps waiting and the caller tries again.
  if (editor_.session_.transaction || editor_.session_.text_edit) return {false, "Finish the active edit first"};
  const auto finish = [&](std::string message) {
    end_dense();
    status(message);
    return ActionResult{false, std::move(message)};
  };
  if (!dense_inputs_kept()) return finish(kDiscarded);
  if (!capture.splat || !capture.splat_source) {
    return finish("Dense Point Cloud failed — the written point cloud could not be read");
  }

  const auto& document = editor_.session_.document;
  const auto* board = document.owning_artboard(tracker_);
  if (!board) return finish("Dense Point Cloud failed — the tracker's artboard is gone");
  const auto board_id = board->id;
  capture.name = "Point Cloud";
  capture.relative_path = true;
  if (pixels) editor_.images.publish_image(image_content_key(capture), std::move(pixels));

  // Place's creation path on a staged copy: a Gaussian Splat at the top of the tracker's artboard,
  // which joins that artboard's 3D Layer (made when it has none). Nothing reaches history here.
  // It goes into the tracker's 3D Layer (made here when the artboard has none): created as that
  // layer's child. Without a usable layer the creation rule decides, as before.
  auto prepared = document;
  const auto tracker_layer = ensure_tracker_layer_3d(prepared, tracker_);
  const bool into_layer = !tracker_layer.empty() && !prepared.effective_lock(tracker_layer, LockScope::hierarchy);
  Editor staged(into_layer ? prepared : document);
  staged.session_.active_artboard_id = board_id;
  staged.session_.selection = {};
  if (into_layer) {
    staged.session_.selection.ordered = {tracker_layer};
    staged.session_.selection.primary = tracker_layer;
  }
  const auto created_node = staged.creation.create_node(NodeKind::image, into_layer ? CreationMode::child : CreationMode::normal,
                                                        ConstraintKind::hinge, &capture);
  if (!created_node.ok || !staged.session_.selection.primary) {
    return finish("Dense Point Cloud failed — " +
                  (created_node.message.empty() ? std::string("the point cloud could not be created") : created_node.message));
  }
  const auto created = *staged.session_.selection.primary;
  auto& candidate = staged.session_.document;

  // The points are written in the artboard's 3-D space: the object's placement is the identity
  // there (not Place's fit to 2 m), compensated for the 3D Layer it sits in.
  const auto parent = candidate.parent_of(created);
  const bool nested = parent && !candidate.find_artboard(*parent);
  if (nested && !document.find_group(*parent)) {
    // A 3D Layer made for this object took over Place's fitted placement: it starts unplaced instead.
    auto* layer = candidate.mutable_transform(*parent);
    if (!layer) return finish("Dense Point Cloud failed — the new 3D Layer could not be placed");
    *layer = TransformIntent{};
  }
  SpatialMatrix parent_world;
  if (nested) {
    const auto placed = spatial_world(candidate, *parent);
    if (!placed) return finish("Dense Point Cloud failed — the artboard's 3D Layer has no usable placement");
    parent_world = *placed;
  }
  const auto transform = artboard_space_transform(parent_world);
  const auto* image = candidate.raster.find_image(created);
  if (!transform || !image) {
    return finish("Dense Point Cloud failed — the artboard's 3D Layer is sheared or unevenly scaled, so the points "
                  "cannot be aligned inside it; the file stays in the Bakes folder and can be placed by hand");
  }
  auto aligned = *image;
  aligned.transform = *transform;
  if (!candidate.raster.replace_image(created, std::move(aligned))) {
    return finish("Dense Point Cloud failed — the point cloud could not be aligned");
  }

  // Seen through the Solved Camera, as Place in Scene: it becomes the artboard's output camera only
  // where the artboard has none; another output camera stays the user's choice.
  const auto camera = solved_camera_of(candidate, tracker_);
  const auto* destination = candidate.find_artboard(board_id);
  const bool other_camera = destination && destination->output_camera && *destination->output_camera != camera;
  const bool assigned = destination && !destination->output_camera && !camera.empty() &&
                        candidate.set_output_camera(board_id, camera);

  const auto points = dense_points_;
  const auto accepted = editor_.structural_action("Dense Point Cloud", [&] {
    editor_.session_.document = std::move(candidate);
    editor_.session_.selection.ordered = {created};
    editor_.session_.selection.primary = created;
    editor_.session_.selection.range_anchor = created;
    return true;
  });
  if (!accepted.ok) return finish("Dense Point Cloud failed — " + accepted.message);

  end_dense();
  std::string text = "Dense Point Cloud — " + point_count(points) + " as the Gaussian Splat “Point Cloud” · " + dense_timing_;
  if (assigned) {
    text += " · the Solved Camera is now the output camera";
  } else if (other_camera || camera.empty()) {
    text += " · make the Solved Camera the output camera to see it on the footage";
  }
  status(text);
  return {true, std::move(text)};
}

ActionResult TrackingCommands::set_dense_cloud_settings(Uuid tracker_id, const DenseCloudSettings& settings) {
  if (!valid_dense_cloud_settings(settings)) return {false, "Invalid dense point cloud settings"};
  const auto* tracker = editor_.session_.document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Select a Motion Tracker"};
  if (editor_.session_.document.effective_lock(tracker_id, LockScope::full_branch)) {
    return {false, "Motion Tracker is locked"};
  }
  if (tracker->dense == settings) return {true, {}};
  auto value = *tracker;
  value.dense = settings;
  // A job setting (also edited by the Min Angle scrub field): one undo step, or the open edit transaction's.
  auto candidate = editor_.session_.document;
  if (!candidate.motion_tracking.set(std::move(value))) return {false, "Invalid dense point cloud settings"};
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history("Edit Dense Point Cloud Settings", before);
  return {true, {}};
}
}  // namespace vecto::core
