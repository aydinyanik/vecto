#include "lens_calibration_job.hpp"
#include "tracking_lane.hpp"
#include "tracking_prefetch.hpp"
#include "vecto/core/motion_analysis.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/video_intent.hpp"
#include "vecto/core/work_pool.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <utility>
#include <stdexcept>
#include <vector>

namespace vecto::core {
namespace { std::mutex calibrator_mutex; LensCalibratorFactory calibrator_factory; }
void install_lens_calibrator(LensCalibratorFactory value) { std::lock_guard lock(calibrator_mutex); calibrator_factory = std::move(value); }
bool lens_calibrator_available() { std::lock_guard lock(calibrator_mutex); return bool(calibrator_factory); }
std::unique_ptr<LensCalibrator> make_lens_calibrator() {
  LensCalibratorFactory copy;
  { std::lock_guard lock(calibrator_mutex); copy = calibrator_factory; }
  return copy ? copy() : nullptr;
}

namespace {
constexpr const char* kUnavailable = "Lens calibration is unavailable: provision the optional OpenCV and Ceres SDKs and rebuild";
}

struct LensCalibrationScanJob::State final {
  std::stop_source stop;
  mutable std::mutex mutex;
  LensCalibrationScanSnapshot snapshot;
};

LensCalibrationScanJob::LensCalibrationScanJob(LensCalibrationScanRequest request) : state_(std::make_shared<State>()) {
  if (!lens_calibrator_available()) throw std::runtime_error(kUnavailable);
  if (!valid_calibration_target(request.target)) throw std::runtime_error("Set the target's columns, rows and spacing");
  if (!request.clip.source && !request.open) throw std::runtime_error("Choose a calibration clip");
  submit_tracking_analysis(state_->stop, [state = state_, request = std::move(request)]() mutable {
    const auto began = std::chrono::steady_clock::now();
    const auto stop = state->stop.get_token();
    const auto update = [&](const auto& edit) { std::lock_guard lock(state->mutex); edit(state->snapshot); };
    const auto elapsed = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); };
    try {
      auto clip = request.clip;
      if (!clip.source) clip = request.open(stop);
      if (!clip.source || !(clip.fps > 0) || !(clip.end > clip.begin)) throw std::runtime_error("The calibration clip has no frames");
      const auto count = std::size_t(std::max(0., std::floor((clip.end - clip.begin) * clip.fps + 1e-6)));
      if (count < 1) throw std::runtime_error("The calibration clip has no frames");
      // Evenly spread frame indices (every frame of a short clip).
      const std::size_t examined = std::min(count, std::max<std::size_t>(1, request.max_examined));
      std::vector<std::uint32_t> indices(examined);
      for (std::size_t j = 0; j < examined; ++j)
        indices[j] = std::uint32_t(examined == 1 ? 0 : std::llround(double(j) * double(count - 1) / double(examined - 1)));
      update([&](LensCalibrationScanSnapshot& s) { s.total = examined; });
      // The sampled frames are known up front. They are split into up to kCalibrationDecodeLanes contiguous
      // parts, each decoded ahead of the detection by its own reader and worker: a part's first request is a
      // jump (the decoder seeks to the keyframe before it), the following ones decode forward or seek by the
      // reader's own rule. The parts are interleaved, so every reader keeps decoding.
      std::vector<std::shared_ptr<VideoFrameReader>> readers;
      std::size_t wanted = std::clamp<std::size_t>(examined / kCalibrationPartFrames, 1, kCalibrationDecodeLanes);
      auto lanes = std::clamp<std::size_t>(WorkPool::shared().lanes(), 1, kCalibrationFramesInFlight);
      // The decoded frames share the process's decoded-frame budget with playback and other analysis: the
      // scan keeps within kCalibrationDecodedBytes of it (each reader holds its last three frames, each lane
      // one frame being detected), trading parts and lanes for large frames.
      if (const auto domain = clip.source->analysis_domain(); domain && domain->width && domain->height) {
        const std::size_t bytes = std::size_t(domain->width) * domain->height * sizeof(HalfPixel);
        const std::size_t frames = std::max<std::size_t>(5, kCalibrationDecodedBytes / bytes);
        while (wanted > 1 && 3 * wanted + 2 > frames) --wanted;
        lanes = std::min(lanes, std::max<std::size_t>(1, frames - 3 * wanted));
      }
      while (readers.size() < wanted) {
        auto reader = clip.source->make_job_reader(stop);
        if (!reader) break; // the decoders' memory budget: fewer parts
        readers.push_back(std::move(reader));
      }
      if (readers.empty()) throw std::runtime_error("The calibration clip cannot be decoded for analysis");
      std::vector<std::unique_ptr<ScheduledFrames>> parts;
      std::vector<std::pair<std::size_t, std::size_t>> order; // (part, sample) in examination order
      for (std::size_t k = 0; k < readers.size(); ++k) {
        const std::size_t first = k * examined / readers.size(), last = (k + 1) * examined / readers.size();
        std::vector<double> times;
        for (std::size_t j = first; j < last; ++j) times.push_back(clip.begin + (double(indices[j]) + .5) / clip.fps);
        parts.push_back(schedule_analysis_frames(std::move(readers[k]), std::move(times), stop, kCalibrationAheadBytes / readers.size(),
                                                 kCalibrationAheadFrames));
      }
      for (std::size_t step = 0; order.size() < examined; ++step)
        for (std::size_t k = 0; k < parts.size(); ++k)
          if (const std::size_t j = k * examined / parts.size() + step; j < (k + 1) * examined / parts.size()) order.emplace_back(k, j);
      std::vector<std::unique_ptr<LensCalibrator>> calibrators;
      for (std::size_t i = 0; i < lanes; ++i) {
        calibrators.push_back(make_lens_calibrator());
        if (!calibrators.back()) throw std::runtime_error(kUnavailable);
      }
      auto scan = std::make_shared<CalibrationScan>();
      scan->target = request.target;
      // Per sampled frame: its detection and source time, once examined.
      std::vector<std::optional<CalibrationFrameDetection>> found(examined);
      std::vector<double> begins(examined);
      std::shared_ptr<void> reservation;
      std::size_t frame_bytes = 0, working_bytes = 0, peak = 0, done = 0, detected = 0, in_flight = 0, most = 0;
      std::vector<std::size_t> free_lanes(lanes);
      for (std::size_t i = 0; i < lanes; ++i) free_lanes[i] = i;
      std::mutex mutex;
      std::condition_variable idle;
      // Peak resident memory: frames being detected and their detectors' working memory, the frames decoded
      // ahead, the detections so far.
      const auto account = [&] {
        std::uint64_t ahead = 0;
        for (const auto& part : parts) ahead += part->ring_bytes();
        peak = std::max(peak, in_flight * (frame_bytes + working_bytes) + std::size_t(ahead) + scan->bytes());
      };
      {
        WorkGroup group;
        // Detection runs on the pool's lanes, at most `lanes` frames at once, without waiting for a whole batch
        // (a pool without workers runs the queued detections on this thread when the limit is reached).
        try {
        for (const auto& entry : order) {
          if (stop.stop_requested()) break;
          const std::size_t part = entry.first, j = entry.second;
          auto pixels = parts[part]->next();
          if (!pixels) break; // stopped
          if (!pixels->width || !pixels->height) throw std::runtime_error("The calibration clip stopped decoding");
          std::size_t lane = 0;
          {
            std::unique_lock lock(mutex);
            if (!scan->width) {
              scan->width = pixels->width; scan->height = pixels->height;
              frame_bytes = image_pixel_bytes(*pixels);
              working_bytes = calibrators.front()->detection_bytes(pixels->width, pixels->height, bool(analysis_luma(*pixels)));
              // The frames being detected and their working memory are charged to the shared RAM budget.
              reservation = PlaybackCache::instance().reserve(std::uint64_t(lanes) * (frame_bytes + working_bytes));
              if (!reservation) throw std::runtime_error("No memory available for the calibration scan");
            } else if (pixels->width != scan->width || pixels->height != scan->height) {
              throw std::runtime_error("The calibration clip changes its frame size");
            }
            if (in_flight >= lanes && WorkPool::shared().lanes() < 2) { lock.unlock(); group.wait(); lock.lock(); }
            idle.wait(lock, [&] { return in_flight < lanes; });
            lane = free_lanes.back(); free_lanes.pop_back();
            ++in_flight;
            most = std::max(most, in_flight);
            account();
          }
          begins[j] = pixels->frame_end > pixels->frame_begin ? pixels->frame_begin : clip.begin + double(indices[j]) / clip.fps;
          const auto detect = [&, j, lane, pixels = std::move(pixels)] {
            auto result = stop.stop_requested() ? std::optional<CalibrationFrameDetection>{}
                                                : std::optional{calibrators[lane]->detect(*pixels, request.target)};
            std::size_t examined_now{}, found_now{}, peak_now{};
            {
              const std::lock_guard lock(mutex);
              if (result) { ++done; detected += result->rejection == CalibrationRejection::none ? 1 : 0; found[j] = std::move(result); }
              free_lanes.push_back(lane);
              --in_flight;
              examined_now = done; found_now = detected; peak_now = peak;
            }
            idle.notify_all();
            update([&](LensCalibrationScanSnapshot& s) {
              s.examined = examined_now; s.found = found_now; s.fraction = double(examined_now) / double(examined); s.peak_bytes = peak_now;
              s.seconds = elapsed();
            });
          };
          group.run(detect);
        }
        } catch (...) {
          // A stop interrupts the decoder with an exception: the frames detected so far are kept.
          if (!stop.stop_requested()) throw;
        }
        group.wait();
      }
      // Detections in frame order; a stopped scan keeps the frames it examined (spec 11.4: Stop never discards work).
      for (std::size_t j = 0; j < examined; ++j) {
        if (!found[j]) continue;
        ++scan->examined;
        switch (found[j]->rejection) {
          case CalibrationRejection::none: scan->detections.push_back({indices[j], begins[j], std::move(found[j]->points), found[j]->sharpness}); break;
          case CalibrationRejection::blurred: ++scan->blurred; break;
          case CalibrationRejection::inconsistent: ++scan->inconsistent; break;
          case CalibrationRejection::not_found: ++scan->not_found; break;
        }
      }
      account();
      const bool stopped = stop.stop_requested();
      update([&](LensCalibrationScanSnapshot& s) {
        s.scan = scan; s.finished = true; s.stopped = stopped; s.examined = scan->examined; s.found = scan->detections.size();
        s.fraction = stopped ? double(scan->examined) / double(examined) : 1; s.peak_bytes = peak; s.seconds = elapsed();
        s.frames_in_flight = most;
      });
    } catch (const std::exception& error) {
      const bool stopped = stop.stop_requested();
      update([&](LensCalibrationScanSnapshot& s) {
        s.finished = true; s.stopped = stopped; s.seconds = elapsed();
        if (!stopped) s.error = error.what();
      });
    }
  });
}
LensCalibrationScanJob::~LensCalibrationScanJob() { stop(); }
void LensCalibrationScanJob::stop() noexcept { state_->stop.request_stop(); }
LensCalibrationScanSnapshot LensCalibrationScanJob::snapshot() const { std::lock_guard lock(state_->mutex); return state_->snapshot; }

struct LensCalibrationFitJob::State final {
  std::stop_source stop;
  mutable std::mutex mutex;
  LensCalibrationFitSnapshot snapshot;
};
LensCalibrationFitJob::LensCalibrationFitJob(CalibrationProblem problem) : state_(std::make_shared<State>()) {
  auto calibrator = make_lens_calibrator();
  if (!calibrator) throw std::runtime_error(kUnavailable);
  submit_tracking_analysis(state_->stop, [state = state_, problem = std::move(problem), calibrator = std::shared_ptr<LensCalibrator>(std::move(calibrator))] {
    const auto stop = state->stop.get_token();
    LensCalibrationFitSnapshot result;
    try {
      result.result = std::make_shared<const CalibrationResult>(calibrator->calibrate(problem, stop));
    } catch (const std::exception& error) {
      result.stopped = stop.stop_requested();
      if (!result.stopped) result.error = error.what();
    }
    result.finished = true;
    std::lock_guard lock(state->mutex);
    state->snapshot = std::move(result);
  });
}
LensCalibrationFitJob::~LensCalibrationFitJob() { stop(); }
void LensCalibrationFitJob::stop() noexcept { state_->stop.request_stop(); }
LensCalibrationFitSnapshot LensCalibrationFitJob::snapshot() const { std::lock_guard lock(state_->mutex); return state_->snapshot; }

CalibrationProblem lens_calibration_problem(const CalibrationScan& scan, std::span<const CalibrationFrameRole> roles, LensModelKind model,
                                            const CalibrationLocks& locks) {
  CalibrationProblem problem;
  problem.width = scan.width; problem.height = scan.height;
  problem.target = scan.target; problem.model = model; problem.locks = locks;
  for (std::size_t i = 0; i < scan.detections.size() && i < roles.size(); ++i) {
    if (roles[i] == CalibrationFrameRole::calibrate) problem.calibrate.push_back(scan.detections[i]);
    else if (roles[i] == CalibrationFrameRole::held_out) problem.held_out.push_back(scan.detections[i]);
  }
  return problem;
}
} // namespace vecto::core
