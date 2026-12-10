// Dense Point Cloud job (TRACK-005; motion-tracking.md 4.12).
#include "dense_cloud_job.hpp"
#include "dense_cloud_frames.hpp"
#include "tracking_auto_masks.hpp"
#include "tracking_lane.hpp"
#include "tracking_prefetch.hpp"
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/dense_matcher.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/multi_view_depth.hpp"
#include "vecto/core/video_intent.hpp"
#include <algorithm>
#include <chrono>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>

namespace vecto::core {
namespace {
// The shares of the job's progress: decoding and following the frames, then measuring and merging
// the points, then writing the file.
constexpr double kFramesShare = .9;
constexpr double kMeasureShare = .95;

constexpr const char* kStopped = "stopped";

// Adds the time a scope takes to one stage's total.
class Timed final {
 public:
  explicit Timed(double& total) : total_(total), began_(std::chrono::steady_clock::now()) {}
  ~Timed() { total_ += std::chrono::duration<double>(std::chrono::steady_clock::now() - began_).count(); }
  Timed(const Timed&) = delete;
  Timed& operator=(const Timed&) = delete;

 private:
  double& total_;
  std::chrono::steady_clock::time_point began_;
};

// Every source frame of the solved range in order: the solved cameras and the frames between them
// that passed no registration gate.
std::vector<std::int64_t> solved_range(const CameraSolve& solve) {
  std::vector<std::int64_t> pts = solve.unsolved;
  pts.reserve(pts.size() + solve.cameras.size());
  for (const auto& camera : solve.cameras) {
    pts.push_back(camera.pts);
  }
  std::ranges::sort(pts);
  pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
  return pts;
}

// A decoded frame that still is the footage the solve was tracked on.
void check_source(const ImagePixels& pixels, const TrackingSourceIdentity& source) {
  if (!pixels.source_frame) {
    throw std::runtime_error("Exact source-frame identity is unavailable");
  }
  const bool same_domain = pixels.width == source.width && pixels.height == source.height &&
      pixels.orientation == source.orientation && pixels.pixel_aspect_num == source.aspect_num &&
      pixels.pixel_aspect_den == source.aspect_den && tracking_image_domain(pixels).window == source.window;
  if (!same_domain) {
    throw std::runtime_error("Tracking source domain changed");
  }
  const auto& frame = *pixels.source_frame;
  if (frame.stream != source.stream || frame.time_base_num != source.time_base_num ||
      frame.time_base_den != source.time_base_den) {
    throw std::runtime_error("Tracking source stream or time base changed");
  }
}
}  // namespace

struct DenseCloudJob::State final {
  std::stop_source stop;
  mutable std::mutex mutex;
  DenseCloudSnapshot snapshot;
};

DenseCloudJob::DenseCloudJob(DenseCloudRequest request)
    : request_(std::move(request)), state_(std::make_shared<State>()) {
  if (!request_.solve || !request_.reader_source) {
    throw std::runtime_error("Dense Point Cloud needs a solved camera and its footage");
  }
  submit_tracking_analysis(state_->stop, [state = state_, request = request_] {
    const auto stop = state->stop.get_token();
    const auto update = [&](const auto& edit) {
      std::lock_guard lock(state->mutex);
      edit(state->snapshot);
    };
    std::string error;
    std::filesystem::path file;
    DenseCloudStats stats;
    DenseCloudTiming timing;
    try {
      const auto pts = solved_range(*request.solve);
      if (pts.size() < 2) {
        throw std::runtime_error("The camera solve holds too few frames");
      }
      const auto& source = request.source;
      DenseCloudBuilder builder(request.solve, pts, source.width, source.height, request.settings);
      const auto size = builder.analysis_size();
      // The learned dense matcher measures the keyframes when it is installed; otherwise the
      // multi-view depth model; otherwise pixels are followed and matched. The model's process starts
      // now, so it loads while the frames decode.
      std::shared_ptr<DenseMatcher> matcher = start_dense_matcher();
      std::shared_ptr<MultiViewDepthEstimator> model = matcher ? nullptr : start_multi_view_depth();
      if (matcher) builder.use_dense_matcher(matcher);
      else if (model) builder.use_learned_depth(model);
      const std::stop_callback cancel_model(stop, [model, matcher] {
        if (model) model->cancel();
        if (matcher) matcher->cancel();
      });
      update([&](DenseCloudSnapshot& s) {
        s.stage = "Reconstructing points";
        s.total = pts.size();
      });

      // The decode-ahead worker ends with the job, also when an error leaves this scope.
      std::stop_source decoding;
      const std::stop_callback cancel(stop, [&decoding] { decoding.request_stop(); });
      struct StopDecoding final {
        std::stop_source& source;
        ~StopDecoding() { source.request_stop(); }
      } stop_decoding{decoding};
      auto reader = prefetch_analysis_frames(request.reader_source->make_job_reader(decoding.get_token()),
          decoding.get_token());
      if (!reader) {
        throw std::runtime_error("This footage has no admitted exact CPU analysis reader");
      }
      const auto open = [&](double seconds) {
        const Timed timed(timing.decode);
        auto pixels = reader->frame(seconds);
        if (stop.stop_requested()) {
          throw std::runtime_error(kStopped);
        }
        if (!pixels) {
          throw std::runtime_error("The footage could not be decoded");
        }
        check_source(*pixels, source);
        return pixels;
      };

      // The first solved frame lies at its PTS. A time on a frame's first tick may still show the
      // frame before it; the frames after it follow one another.
      const double tick = double(source.time_base_num) / double(source.time_base_den);
      auto pixels = open((double(pts.front()) - double(request.origin_pts)) * tick);
      for (int probe = 0; probe < 4 && pixels->source_frame->pts < pts.front(); ++probe) {
        pixels = open(pixels->source_frame->end_seconds());
      }
      for (std::size_t index = 0; index < pts.size(); ++index) {
        if (index > 0) {
          pixels = open(pixels->source_frame->end_seconds());
        }
        if (pixels->source_frame->pts != pts[index]) {
          throw std::runtime_error("The footage no longer decodes the solved frames in order: run Camera Track again");
        }
        DenseCloudFrame frame;
        {
          const Timed timed(timing.reduce);
          frame = dense_cloud_frame(*pixels, size[0], size[1], builder.wants_color(index));
          if (request.auto_masks && builder.keyframe(index)) frame.masked = request.auto_masks->mask_at(*pixels, size[0], size[1]);
        }
        {
          const Timed timed(timing.follow);
          builder.add(std::move(frame), stop);
        }
        if (stop.stop_requested()) {
          throw std::runtime_error(kStopped);
        }
        update([&](DenseCloudSnapshot& s) {
          s.frames = index + 1;
          s.fraction = kFramesShare * double(index + 1) / double(pts.size());
        });
      }

      update([&model, &matcher](DenseCloudSnapshot& s) {
        s.stage = matcher ? "Matching with the AI matcher" : model ? "Measuring depth with the AI model" : "Measuring points";
        s.fraction = kFramesShare;
      });
      DenseCloud cloud;
      {
        const Timed timed(timing.measure);
        cloud = builder.finish(stop);
      }
      if (stop.stop_requested()) {
        throw std::runtime_error(kStopped);
      }
      if (cloud.points.empty()) {
        throw std::runtime_error(
            "No points could be measured: the camera needs more sideways movement, or lower Min Angle");
      }

      update([](DenseCloudSnapshot& s) {
        s.stage = "Writing the point cloud";
        s.fraction = kMeasureShare;
      });
      {
        const Timed timed(timing.write);
        file = write_dense_cloud_ply(request.folder, cloud, request.scene);
      }
      stats = cloud.stats;
    } catch (const std::exception& e) {
      if (!stop.stop_requested()) {
        error = e.what();
      }
    } catch (...) {
      error = "Unknown dense point cloud failure";
    }
    std::lock_guard lock(state->mutex);
    auto& s = state->snapshot;
    s.finished = true;
    s.stopped = stop.stop_requested();
    s.error = std::move(error);
    s.file = std::move(file);
    s.stats = stats;
    s.timing = timing;
    s.fraction = 1;
  });
}

DenseCloudJob::~DenseCloudJob() { stop(); }

void DenseCloudJob::stop() noexcept { state_->stop.request_stop(); }

DenseCloudSnapshot DenseCloudJob::snapshot() const {
  std::lock_guard lock(state_->mutex);
  return state_->snapshot;
}
}  // namespace vecto::core
