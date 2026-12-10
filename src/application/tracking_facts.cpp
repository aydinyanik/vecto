#include "tracking_facts.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/document_change_log.hpp"
#include <algorithm>

namespace vecto::core {
namespace {
// FNV-1a over the keys and provenance the older classification reads.
std::uint64_t shape_of(const PointTrackIntent& point) noexcept {
  std::uint64_t hash = 1469598103934665603ULL;
  const auto mix = [&](std::uint64_t value) { hash = (hash ^ value) * 1099511628211ULL; };
  mix(point.input_revision); mix(point.anchors.size()); mix(point.provenance.size());
  for (const auto& anchor : point.anchors) { mix(std::uint64_t(anchor.frame.pts)); mix(anchor.stamp); }
  for (const auto& p : point.provenance) {
    mix(std::uint64_t(p.begin_pts)); mix(std::uint64_t(p.end_pts)); mix(std::uint64_t(p.reference_pts));
    mix(std::uint64_t(p.reacquired_pts)); mix(p.keys); mix(p.reacquired); mix(p.masks); mix(p.lens);
  }
  return hash;
}
const std::shared_ptr<const TrackingExclusion>& no_exclusion() {
  static const auto none = std::make_shared<const TrackingExclusion>();
  return none;
}
} // namespace
std::shared_ptr<const TrackingExclusion> TrackingCommands::exclusion(Uuid tracker_id) const {
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  const auto* image = tracker ? document.raster.find_image(document.motion_tracking.footage(tracker_id)) : nullptr;
  if (!tracker || !image || !image->video) { facts_->exclusions.erase(tracker_id); return no_exclusion(); }
  const std::array<std::uint64_t, 3> state{editor_.session.document_session_generation(),
      editor_.session.document_restore_generation(), document.mutation_revision()};
  const auto fps = editor_.timeline.active_timeline().fps;
  auto cadence = image->video_source ? image->video_source->cadence(false) : nullptr;
  auto& memo = facts_->exclusions[tracker_id];
  if (memo.value && memo.document == document.id() && memo.state == state && memo.fps == fps && memo.cadence == cadence) return memo.value;
  // Without Enabled keys nothing is sampled; otherwise an unchanged result keeps its identity.
  auto value = tracking_enabled_animation(document, tracker_id).empty() ? TrackingExclusion{} :
      tracking_exclusion(document, *image, tracker_id, fps, cadence.get());
  if (value.keyed.empty()) memo.value = no_exclusion();
  else if (!memo.value || !memo.value->same(value)) memo.value = std::make_shared<const TrackingExclusion>(std::move(value));
  memo.document = document.id(); memo.state = state; memo.fps = fps; memo.cadence = std::move(cadence);
  return memo.value;
}
TrackingAnalysisInputs TrackingCommands::analysis_inputs(Uuid tracker_id) const {
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) { facts_->inputs.erase(tracker_id); return {}; }
  const std::array<std::uint64_t, 3> state{editor_.session.document_session_generation(),
      editor_.session.document_restore_generation(), document.mutation_revision()};
  auto& memo = facts_->inputs[tracker_id];
  if (memo.document == document.id() && memo.state[0] == state[0] && memo.state[1] == state[1]) {
    if (memo.state[2] == state[2]) return memo.value;
    // Edits since then that name none of the inputs' nodes keep the digest (off the hot UI path:
    // only an edit of a mask, its closure, the footage or the tracker recomputes it).
    if (const auto changes = document.changes_since(memo.state[2]); changes && !changes->unattributed &&
        std::ranges::none_of(changes->nodes, [&](const Uuid& id) { return memo.nodes.contains(id); })) {
      memo.state = state;
      return memo.value;
    }
  }
  std::vector<Uuid> nodes;
  memo.value = tracking_analysis_inputs(document, *tracker, &nodes);
  memo.nodes = std::unordered_set<Uuid>(nodes.begin(), nodes.end());
  memo.document = document.id(); memo.state = state;
  return memo.value;
}
const TrackingTrackFacts& TrackingCommands::track_facts(const MotionTrackerIntent& tracker, const PointTrackIntent& point) const {
  const auto exclusion = this->exclusion(tracker.owner);
  const auto inputs = analysis_inputs(tracker.owner);
  std::shared_ptr<const TrackingEnabledTimes> times;
  if (!exclusion->keyed.empty())
    if (const auto at = exclusion->keyed.find(point.id); at != exclusion->keyed.end()) times = at->second;
  auto& tracks = facts_->facts[tracker.owner];
  // Bounded: entries of deleted tracks go once they outnumber the live ones.
  if (tracks.size() > 2 * tracker.points.size() + 64) tracks.clear();
  auto& memo = tracks[point.id];
  const auto shape = shape_of(point);
  if (memo.samples != point.samples || memo.frames != tracker.frames || memo.times != times || memo.enabled != point.enabled ||
      memo.shape != shape || memo.inputs != inputs) {
    memo.value = tracking_track_facts(tracker, point, times.get(), &inputs);
    memo.samples = point.samples; memo.frames = tracker.frames; memo.times = times; memo.enabled = point.enabled; memo.shape = shape;
    memo.inputs = inputs;
  }
  return memo.value;
}
} // namespace vecto::core
