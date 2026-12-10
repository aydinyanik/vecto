#include "tracking_job.hpp"
#include "tracking_lane.hpp"
#include "tracking_lanes.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include "tracking_prefetch.hpp"
#include "tracking_job_masks.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_analysis.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/video_time_map.hpp"
#include "vecto/core/video_retime_draw.hpp"
#include "vecto/core/work_pool.hpp"
#include <array>
#include <limits>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <ranges>
#include <mutex>
#include <stdexcept>
#include <stop_token>
#include <thread>
#include <unordered_map>

namespace vecto::core {
namespace {
constexpr double kDisplayTolerance = 1e-6;
std::string seconds_text(double seconds) {
  char text[32]; std::snprintf(text, sizeof text, "%.3f s", seconds); return text;
}
} // namespace
struct TrackingJob::State final {
  std::stop_source stop;
  mutable std::mutex mutex;
  TrackingJobSnapshot snapshot;
};
TrackingJob::TrackingJob(TrackingJobRequest request) : state_(std::make_shared<State>()) {
  if (request.tracks.empty()) throw std::runtime_error("No tracks to analyse");
  submit_tracking_analysis(state_->stop, [state = state_, request = std::move(request)] {
    try {
      const auto stop = state->stop.get_token();
      bool range_end{};
      // Lanes run in two passes (forward, then backward), each decoding once per frame for
      // all of its lanes; a lane starts when its pass reaches its start frame.
      std::vector<TrackingLane> lanes(request.tracks.size());
      std::vector<std::vector<SourceFrameId>> decoded; // consecutive frames per decode group
      std::string algorithm;
      std::shared_ptr<TrackingMaskFrames> masks; // the run's analysis masks (null: none)
      std::vector<std::shared_ptr<void>> observation_memory;
      std::size_t observation_capacity{}, observations{};
      try {
        auto scratch = PlaybackCache::instance().reserve(16ULL << 20);
        if (!scratch) throw std::runtime_error("No tracking workspace memory available");
        // Build the inverse display correspondence off the UI thread. Sorted source
        // times retain repeated/reversed timeline occurrences and exact cadence mapping.
        // A timeline frame at source time t displays the decoded frame whose PTS
        // satisfies begin <= t + kDisplayTolerance < end (the decoder's rule).
        // Containers with coarse time bases (WebM: 1 ms) round PTS, so a source
        // frame can fall between two timeline frames: tracking never requires
        // every source frame to be displayed.
        std::vector<std::pair<double, int>> display, by_frame;
        // Tracks with Enabled keys: the source frames they are excluded on (others cost nothing).
        TrackingExclusion enabled;
        if (request.document) {
          const auto* image = request.document->raster.find_image(request.footage);
          if (!image || !image->video) throw std::runtime_error("Footage timing disappeared");
          const auto count = std::int64_t(request.timeline_end) - request.timeline_begin + 1;
          if (count < 0 || count > 1000000) throw std::runtime_error("Tracking playback range exceeds its correspondence budget");
          display.reserve(static_cast<std::size_t>(count));
          const auto table = VideoTimeTable::compile(*request.document, *image);
          const auto cadence = request.reader_source->cadence(false);
          for (std::int64_t f = request.timeline_begin; f <= request.timeline_end && !stop.stop_requested(); ++f)
            if (const auto source = table->source(double(f) / request.timeline_fps)) {
              const auto mapped = video_cadence_correspondence(*source, image->video->retime.remove_duplicates, cadence.get());
              display.emplace_back(mapped.pending ? *source : mapped.source, static_cast<int>(f));
            }
          if (request.single_step) by_frame = display; // timeline order, for the next displayed frame
          std::ranges::sort(display);
          if (!request.tracker.empty())
            enabled = tracking_exclusion(*request.document, *image, request.tracker, request.timeline_fps, cadence.get(), stop);
        }
        int display_cursor = request.timeline_current;
        // OpenCV is single-threaded; several tracks of one frame (and the frame tiles a
        // relocalisation detects, also for a single track) run on the shared pool's already
        // admitted lanes (no nested thread pools). Each track's result does not depend on
        // the others (bit-identical alone or in a batch).
        auto analyzer = make_motion_analyzer();
        analyzer->set_extra_lanes(static_cast<unsigned>(WorkPool::shared().lanes() - 1));
        // Analysis inputs: the lens maps every position; masks are rasterised per analysed frame here.
        analyzer->set_lens(request.lens);
        if (request.masks || request.auto_masks) {
          masks = std::make_shared<TrackingMaskFrames>(request.masks, display, request.auto_masks);
          analyzer->set_masks([masks](const ImagePixels& image) { return (*masks)(image); });
        }
        algorithm = analyzer->provenance();
        // Live samples address a track by its slot: its first lane's index.
        std::unordered_map<Uuid, std::uint32_t> slots;
        for (std::size_t i = 0; i < request.tracks.size(); ++i) {
          const auto& track = request.tracks[i];
          auto& lane = lanes[i];
          lane.track = &track; lane.slot = slots.emplace(track.point.id, static_cast<std::uint32_t>(slots.size())).first->second;
          lane.lens = request.lens;
          lane.direction = (track.direction ? track.direction : request.direction) < 0 ? -1 : 1;
          lane.start = track.start.value_or(request.start); lane.last_pts = track.last_pts;
          if (const auto times = enabled.keyed.find(track.point.id); times != enabled.keyed.end()) lane.enabled = times->second; // shared: outlives the map
        }
        // One tracking lane (Key Smooth lanes aside): the single-track rules (stop and show the loss).
        const bool single_lane = std::ranges::count_if(lanes, [](const TrackingLane& lane) { return !lane.track->blend; }) == 1;
        const bool surfaces = std::ranges::any_of(lanes, [](const TrackingLane& lane) { return lane.track->point.is_surface(); });
        const auto observation_bytes = sizeof(TrackObservation) + (surfaces ? sizeof(TrackCorners) : 0);
        const auto admit_observations = [&](std::size_t count) {
          observations += count;
          if (observations <= observation_capacity) return;
          const auto capacity = std::max(observations * 2, lanes.size() * 64);
          // A surface lane also keeps its corners beside each observation.
          auto memory = PlaybackCache::instance().reserve((capacity - observation_capacity) * observation_bytes, false);
          if (!memory) throw std::runtime_error("Tracking observation memory budget exhausted");
          observation_memory.push_back(std::move(memory)); observation_capacity = capacity;
        };
        std::optional<int> timeline_frame;
        const auto publish = [&](const std::shared_ptr<const ImagePixels>& pixels) {
          const auto& frame = *pixels->source_frame;
          timeline_frame.reset();
          const auto first = std::lower_bound(display.begin(), display.end(), frame.seconds() - kDisplayTolerance,
              [](const auto& entry, double t) { return entry.first < t; });
          auto distance = std::numeric_limits<double>::infinity();
          for (auto at = first; at != display.end() && at->first + kDisplayTolerance < frame.end_seconds(); ++at) {
            const auto d = std::abs(double(at->second) - display_cursor);
            if (d < distance) { distance = d; timeline_frame = at->second; }
          }
          // A source frame between two timeline frames: follow its nearest displayed neighbour.
          if (!timeline_frame && !display.empty()) {
            const auto after = first == display.end() ? std::prev(first) : first;
            const auto before = first == display.begin() ? first : std::prev(first);
            timeline_frame = std::abs(after->first - frame.seconds()) < std::abs(frame.seconds() - before->first) ? after->second : before->second;
          }
          if (timeline_frame) display_cursor = *timeline_frame;
          auto live = std::make_shared<TrackingLiveFrame>(); live->frame = frame;
          // Key Smooth lanes only blend into accepted samples: they never show live.
          for (const auto& lane : lanes)
            if (lane.state != TrackingLane::State::pending && !lane.track->blend && !lane.result.empty() && lane.result.back().frame == frame)
              live->samples.push_back({lane.slot, lane.result.back().position, lane.result.back().valid, lane.result.back().excluded});
          // A track lost earlier in a batch keeps showing its loss at its last valid
          // position, never its previously accepted samples, for the rest of the run
          // (unless another of its lanes sampled this frame).
          for (const auto& lane : lanes)
            if ((lane.lost || lane.state == TrackingLane::State::recovering) && !(lane.result.back().frame == frame) &&
                std::ranges::find(live->samples, lane.slot, &TrackingLiveSample::lane) == live->samples.end())
              live->samples.push_back({lane.slot, lane.position, false});
          std::ranges::stable_sort(live->samples, {}, &TrackingLiveSample::lane);
          live->samples.erase(std::unique(live->samples.begin(), live->samples.end(),
              [](const auto& a, const auto& b) { return a.lane == b.lane; }), live->samples.end());
          // Surface corners: a lane that sampled this frame first, then a held loss's last corners.
          for (const bool sampled : {true, false})
            for (const auto& lane : lanes)
              if (lane.track->point.is_surface() && !lane.track->blend && !lane.result.empty() && (lane.result.back().frame == frame) == sampled &&
                  std::ranges::binary_search(live->samples, lane.slot, {}, &TrackingLiveSample::lane))
                live->corners.push_back({lane.slot, sampled && !lane.result_corners.empty() ? lane.result_corners.back() : lane.corners});
          std::ranges::stable_sort(live->corners, {}, &TrackingLiveCorners::lane);
          live->corners.erase(std::unique(live->corners.begin(), live->corners.end(),
              [](const auto& a, const auto& b) { return a.lane == b.lane; }), live->corners.end());
          std::lock_guard lock(state->mutex);
          state->snapshot.timeline_frame = timeline_frame;
          auto& recent = state->snapshot.recent;
          if (recent.size() >= kTrackingRecentSamples) recent.erase(recent.begin());
          recent.push_back(std::move(live)); state->snapshot.pixels = pixels;
          std::size_t completed{};
          for (const auto& group : decoded) completed += group.size();
          state->snapshot.completed = completed;
        };
        bool started{};
        // Retrack runs forward lanes first (backward lanes end where they re-produced validly). A
        // Track run first re-tracks its Key Smooth lead-in (the opposite direction), so the run
        // itself ends where the playhead should stay.
        const std::array<int, 2> order = request.bounded || request.direction < 0 ? std::array{1, -1} : std::array{-1, 1};
        for (const int direction : order) {
          // Retrack: backward lanes end where a forward lane of their track already re-produced validly.
          if (direction < 0) narrow_tracking_lanes(lanes);
          std::vector<TrackingLane*> pass;
          for (auto& lane : lanes) if (lane.direction == direction && lane.state == TrackingLane::State::pending) pass.push_back(&lane);
          if (pass.empty() || stop.stop_requested()) continue;
          const bool backward = direction < 0;
          // A pass of Key Smooth lanes only never decides how the run ended.
          const bool blend_pass = std::ranges::all_of(pass, [](const TrackingLane* lane) { return lane->track->blend > 0; });
          const bool range_before = range_end;
          // The pass starts at its earliest start in its direction; later starts are reached in order.
          std::ranges::sort(pass, [&](const TrackingLane* a, const TrackingLane* b) { return backward ? a->start > b->start : a->start < b->start; });
          // Decode-ahead overlaps decoding the next frames with analysing this one.
          // Backward runs decode each span before the current frame forward once
          // instead of seeking to its keyframe for every frame (a step needs few).
          // Decoding stops with the run, so a span decoded ahead never delays its end.
          std::stop_source decoding;
          const std::stop_callback cancel(stop, [&decoding] { decoding.request_stop(); });
          auto source_reader = backward ?
              request.reader_source->make_job_reader(decoding.get_token(), std::size_t(request.single_step ? 4 : 0)) : nullptr;
          if (!source_reader) source_reader = request.reader_source->make_job_reader(decoding.get_token());
          auto reader = prefetch_analysis_frames(std::move(source_reader), decoding.get_token());
          struct StopDecoding final { std::stop_source& source; ~StopDecoding() { source.request_stop(); } } stop_decoding{decoding};
          if (!reader) throw std::runtime_error("This footage has no admitted exact CPU analysis reader");
          // A start the pass went beyond can no longer be reached in decode order.
          const auto retire_passed = [&](const SourceFrameId& reached) {
            for (auto* lane : pass)
              if (lane->state == TrackingLane::State::pending &&
                  (backward ? lane->start >= reached.end_seconds() - 1e-7 : lane->start < reached.seconds() - 1e-7))
                lane->state = TrackingLane::State::done;
          };
          const auto open = [&](double time) {
            auto pixels = reader->frame(time);
            if (!pixels || !pixels->source_frame) throw std::runtime_error("Exact source-frame identity is unavailable");
            if (pixels->width != request.source.width || pixels->height != request.source.height ||
                pixels->orientation != request.source.orientation || pixels->pixel_aspect_num != request.source.aspect_num ||
                pixels->pixel_aspect_den != request.source.aspect_den || tracking_image_domain(*pixels).window != request.source.window)
              throw std::runtime_error("Tracking source domain changed");
            if (pixels->source_frame->stream != request.source.stream || pixels->source_frame->time_base_num != request.source.time_base_num ||
                pixels->source_frame->time_base_den != request.source.time_base_den) throw std::runtime_error("Tracking source stream or time base changed");
            decoded.emplace_back().push_back(*pixels->source_frame);
            // A lane starting on its seed must decode exactly that frame.
            for (const auto* lane : pass)
              if (lane->state == TrackingLane::State::pending && lane->start == time && *pixels->source_frame != lane->track->point.seed_frame &&
                  time >= lane->track->point.seed_frame.seconds() - 1e-7 && time < lane->track->point.seed_frame.end_seconds() - 1e-7)
                throw std::runtime_error("Decoded seed frame does not match its source identity");
            activate_tracking_lanes(pass, request, *analyzer, *pixels, stop);
            retire_passed(*pixels->source_frame);
            admit_observations(pass.size());
            publish(pixels);
            return pixels;
          };
          auto previous = open(pass.front()->start);
          if (std::ranges::none_of(pass, &TrackingLane::running) && std::ranges::none_of(pass, [](const TrackingLane* lane) {
                return lane->state == TrackingLane::State::pending; }) && !started)
            throw std::runtime_error("Place a manual anchor on the current frame before tracking");
          started = true;
          // One step reaches the source frame shown by the next timeline frame that
          // displays a different source frame, tracking every source frame between.
          std::optional<double> step_target;
          if (request.single_step) {
            const auto& shown = *previous->source_frame;
            const auto current = std::ranges::find(by_frame, request.timeline_current, &std::pair<double, int>::second);
            const auto displays_other = [&](const auto& entry) {
              return entry.first + kDisplayTolerance < shown.seconds() || entry.first + kDisplayTolerance >= shown.end_seconds();
            };
            if (current != by_frame.end() && request.direction > 0) {
              if (const auto at = std::find_if(std::next(current), by_frame.end(), displays_other); at != by_frame.end()) step_target = at->first;
            } else if (current != by_frame.end()) {
              const auto earlier = std::ranges::subrange(by_frame.begin(), current) | std::views::reverse;
              if (const auto at = std::ranges::find_if(earlier, displays_other); at != earlier.end()) step_target = at->first;
            }
          }
          while (!stop.stop_requested()) {
            if (std::ranges::none_of(pass, &TrackingLane::running)) {
              // Nothing to track until the next lane's start: decode from there.
              const auto pending = std::ranges::find_if(pass, [](const TrackingLane* lane) { return lane->state == TrackingLane::State::pending; });
              if (pending == pass.end()) {
                if (std::ranges::none_of(pass, &TrackingLane::lost)) range_end = true;
                break;
              }
              previous = open((*pending)->start);
              continue;
            }
            const auto& frame = *previous->source_frame;
            const auto epsilon = .5 * double(frame.time_base_num) / frame.time_base_den;
            const double next_time = direction > 0 ? frame.end_seconds() : frame.seconds() - epsilon;
            if (next_time < request.begin || next_time >= request.end) { range_end = true; break; }
            std::size_t total{};
            for (const auto& group : decoded) total += group.size();
            if (total >= kTrackingObservationLimit) throw std::runtime_error("Tracking observation limit reached");
            std::shared_ptr<const ImagePixels> next;
            try { next = reader->frame(next_time); } catch (const std::exception& e) {
              if (stop.stop_requested()) break;
              throw std::runtime_error("Footage frame at " + seconds_text(next_time) + " could not be decoded: " + e.what());
            }
            if (!next || !next->source_frame) throw std::runtime_error("Footage frame at " + seconds_text(next_time) + " could not be decoded");
            // The decoder holds its last frame past the end of the stream.
            if (next->source_frame->pts == frame.pts) { range_end = true; break; }
            if (next->width != previous->width || next->height != previous->height || next->orientation != previous->orientation ||
                next->pixel_aspect_num != previous->pixel_aspect_num || next->pixel_aspect_den != previous->pixel_aspect_den ||
                tracking_image_domain(*next).window != tracking_image_domain(*previous).window)
              throw std::runtime_error("Footage changes source domain during the tracked range");
            if (request.document && !request.single_step && !request.bounded) {
              // The playback range covers the source span its timeline frames display;
              // PTS rounded to a coarse container time base (half a tick, at most an
              // eighth of the frame) still belong to that span.
              const auto& n = *next->source_frame;
              const auto rounding = std::min(.5 * double(n.time_base_num) / n.time_base_den, .125 * (n.end_seconds() - n.seconds())) + kDisplayTolerance;
              if (display.empty() || next->source_frame->end_seconds() <= display.front().first - rounding ||
                  next->source_frame->seconds() > display.back().first + rounding) { range_end = true; break; }
            }
            const bool sampled = step_tracking_lanes(pass, *analyzer, *previous, next, stop, single_lane);
            if (stop.stop_requested()) break;
            if (!sampled) {
              if (std::ranges::any_of(pass, [](const TrackingLane* lane) { return lane->state == TrackingLane::State::pending; })) continue;
              range_end = true; break;
            }
            admit_observations(pass.size() + 1);
            decoded.back().push_back(*next->source_frame);
            activate_tracking_lanes(pass, request, *analyzer, *next, stop);
            retire_passed(*next->source_frame);
            publish(next); previous = std::move(next);
            for (auto* lane : pass) if (lane->fresh_loss) { lane->lost_frame = timeline_frame; lane->fresh_loss = false; }
            if (std::ranges::none_of(pass, &TrackingLane::running) &&
                std::ranges::none_of(pass, [](const TrackingLane* lane) { return lane->state == TrackingLane::State::pending; })) {
              if (std::ranges::none_of(pass, &TrackingLane::lost)) range_end = true;
              break;
            }
            if (request.single_step) {
              const auto& reached = *previous->source_frame;
              if (!step_target || (request.direction > 0 ? reached.end_seconds() > *step_target + kDisplayTolerance :
                                                           reached.seconds() <= *step_target + kDisplayTolerance)) break;
            }
          }
          // Losses still being relocalised when the pass ends stay lost at their first frame.
          for (auto* lane : pass) {
            if (stop.stop_requested() && lane->running()) lane->interrupted = true;
            give_up_tracking_lane(*lane);
            if (lane->fresh_loss) { lane->lost_frame = timeline_frame; lane->fresh_loss = false; }
          }
          if (blend_pass) range_end = range_before;
        }
        // A single track left lost is shown on the frame of its loss, not the window's end.
        if (single_lane && lanes.front().lost && lanes.front().loss_pixels && !stop.stop_requested()) {
          if (lanes.front().lost_frame) display_cursor = *lanes.front().lost_frame; // the timeline frame it was lost on
          publish(lanes.front().loss_pixels);
        }
      } catch (const std::exception& e) {
        if (!stop.stop_requested()) { std::lock_guard lock(state->mutex); state->snapshot.error = e.what(); }
      } catch (...) {
        std::lock_guard lock(state->mutex); state->snapshot.error = "Unknown motion-analysis failure";
      }
      for (auto& lane : lanes) {
        if (lane.running()) lane.interrupted = true; // a failure cut its pass short
        give_up_tracking_lane(lane);
      }
      // Completed, stopped and lost runs accept every track's valid prefix in one result.
      std::vector<TrackingJobResult> results;
      std::shared_ptr<const TrackingFrameTable> frames;
      try {
        // A lane that produced nothing after its start frame keeps its track's accepted
        // record: it is not re-packed or re-encoded, and a run without progress adds no
        // history. A bounded repair lane also re-produces its start (anchor) sample.
        const auto progressed = [](const TrackingLane& lane) {
          return lane.result.size() > 1 || (lane.track->last_pts && !lane.result.empty() && !lane.track->blend);
        };
        if (std::ranges::any_of(lanes, progressed)) {
          frames = request.frames;
          for (const auto& group : decoded) if (!group.empty()) frames = merge_tracking_frames(frames, group.front(), group);
          std::unordered_map<Uuid, std::size_t> result_of;
          std::unordered_map<Uuid, std::int64_t> lost_at; // a lost track's loss frame
          const auto lane_covers = [](const TrackingLane& lane, std::int64_t pts) {
            return std::ranges::any_of(lane.result, [&](const TrackObservation& o) { return o.valid && o.frame.pts == pts; });
          };
          std::vector<PointTrackIntent> points; // each result's track after its merged lanes
          const auto result_for = [&](const TrackingLane& lane) -> std::size_t {
            const auto id = lane.track->point.id;
            auto [at, inserted] = result_of.emplace(id, results.size());
            if (inserted) {
              auto& added = results.emplace_back();
              added.id = id; added.input_revision = lane.track->point.input_revision;
              points.push_back(lane.track->point);
            }
            return at->second;
          };
          // Tracking lanes first; Key Smooth lanes then blend into the merged result.
          for (auto& lane : lanes) {
            if (lane.track->blend || !progressed(lane)) continue;
            const auto id = lane.track->point.id;
            const auto index = result_for(lane);
            auto& result = results[index];
            auto& point = points[index];
            const auto* old_frames = point.samples == lane.track->point.samples ? request.frames.get() : frames.get();
            auto provenance = tracking_lane_provenance(lane);
            for (auto& span : provenance) { span.masks = request.inputs.masks; span.lens = request.inputs.lens; }
            // A loss another lane of the track later re-produced validly (Retrack) is no loss.
            if (const auto loss = lost_at.find(id); loss != lost_at.end() && lane_covers(lane, loss->second)) {
              result.lost = false; result.lost_frame.reset(); lost_at.erase(loss);
            }
            if (lane.lost) {
              result.lost = true; result.loss = lane.loss; if (!result.lost_frame) result.lost_frame = lane.lost_frame;
              lost_at.insert_or_assign(id, lane.result.back().frame.pts);
            }
            point.samples = finish_tracking_lane(point, old_frames, *frames, std::move(lane.result), std::move(lane.result_corners));
            result.samples = point.samples;
            for (const auto& span : provenance) { result.provenance.push_back(span); add_tracking_provenance(point.provenance, span); }
            if (lane.region) result.region = lane.region;
            result.tracked = std::max(result.tracked, lane.tracked); result.reacquired += lane.reacquired;
          }
          // A lead-in Stop interrupted is not blended at all (all or nothing per track).
          for (const auto& lane : lanes) {
            if (!lane.track->blend || !progressed(lane) || lane.interrupted) continue;
            const auto index = result_for(lane);
            auto& point = points[index];
            auto blended = blend_tracking_lane(point, *frames, lane.result, lane.result_corners, lane.track->blend, request.lens);
            if (!blended.samples) continue;
            for (auto& span : blended.provenance) { span.masks = request.inputs.masks; span.lens = request.inputs.lens; }
            point.samples = blended.samples; results[index].samples = std::move(blended.samples);
            for (const auto& span : blended.provenance) { results[index].provenance.push_back(span); add_tracking_provenance(point.provenance, span); }
          }
          // A blend that changed nothing leaves its track's record untouched.
          std::erase_if(results, [](const TrackingJobResult& result) { return !result.samples; });
        }
      } catch (const std::exception& e) {
        results.clear(); frames.reset();
        std::lock_guard lock(state->mutex); state->snapshot.error = e.what();
      }
      std::lock_guard lock(state->mutex);
      auto& snapshot = state->snapshot;
      snapshot.stopped = stop.stop_requested(); snapshot.range_end = range_end;
      snapshot.lost_tracks = static_cast<std::size_t>(std::ranges::count_if(results, &TrackingJobResult::lost));
      snapshot.budget_tracks = static_cast<std::size_t>(std::ranges::count_if(results, [](const TrackingJobResult& result) {
        return result.lost && result.loss == AnalysisLoss::budget; }));
      for (const auto& result : results) { snapshot.tracked = std::max(snapshot.tracked, result.tracked); snapshot.reacquired += result.reacquired; }
      if (results.size() == 1) { snapshot.lost = results.front().lost; snapshot.loss = results.front().loss; snapshot.region = results.front().region; }
      snapshot.frames = std::move(frames); snapshot.results = std::move(results); snapshot.algorithm = std::move(algorithm);
      if (masks) { snapshot.mask_frames = masks->frames(); snapshot.mask_seconds = masks->seconds(); }
      snapshot.finished = true;
    } catch (const std::exception& e) {
      std::lock_guard lock(state->mutex); state->snapshot.error = e.what(); state->snapshot.finished = true;
    } catch (...) {
      std::lock_guard lock(state->mutex); state->snapshot.error = "Unknown tracking job failure"; state->snapshot.finished = true;
    }
  });
}
TrackingJob::~TrackingJob() { stop(); }
void TrackingJob::stop() noexcept { state_->stop.request_stop(); }
TrackingJobSnapshot TrackingJob::snapshot() const { std::lock_guard lock(state_->mutex); return state_->snapshot; }
} // namespace vecto::core
