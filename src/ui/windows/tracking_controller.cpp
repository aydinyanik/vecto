#include "vecto/platform/environment.hpp"
#include "tracking_controller.hpp"
#include "image_link_job.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_progress.hpp"
#ifdef VECTO_MOTION_ANALYSIS
#include "../../motion_analysis/opencv_analyzer.hpp"
#include "../../motion_analysis/opencv_optical_flow.hpp"
#endif
#include <QtCore/QTimer>
#include "../tablet_input.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <optional>
#include <utility>
namespace vecto::ui::windows {
// The written capture of a finished Dense Point Cloud, on its way into the document.
struct TrackingController::DenseCloudLink final {
  ImageLinkJob job;
  std::filesystem::path file;            // the capture being read (empty: none)
  std::optional<ImageJobResult> result;  // read, waiting for an open edit to end

  // Whether the tracking state changed (the capture was placed or failed).
  bool poll(core::EditorServices& editor) {
    const auto wanted = editor.tracking.dense_cloud_file();
    if (!wanted || *wanted != file) {
      // Stopped, discarded or replaced: a read in flight belongs to nothing any more.
      if (!file.empty()) {
        job.cancel();
        file.clear();
        result.reset();
      }
      if (!wanted) return false;
      file = *wanted;
      core::ImageIntent request;
      request.locator = core::reference_utf8_path(std::filesystem::absolute(file).lexically_normal());
      request.name = "Point Cloud";
      job.start({std::move(request)}, true);
      return false;
    }
    if (!result) result = job.take();
    if (!result) return false;

    if (result->cancelled || !result->error.empty() || result->images.size() != 1) {
      editor.tracking.fail_dense_cloud(result->error.empty() ? "the written point cloud could not be read" : result->error);
      file.clear();
      result.reset();
      return true;
    }
    const auto& prepared = result->images.front();
    const auto placed = editor.tracking.place_dense_cloud(prepared.intent, prepared.pixels);
    // An open edit: the capture keeps waiting and is placed on a later tick.
    if (!placed.ok && editor.tracking.dense_cloud_file() == wanted) return false;
    file.clear();
    result.reset();
    return true;
  }
};

TrackingController::~TrackingController() = default;

TrackingController::TrackingController(core::EditorServices& editor, std::function<void()> changed,
    std::function<void(const std::vector<core::Uuid>&)> footage_changed, QObject* parent)
    : QObject(parent), dense_(std::make_unique<DenseCloudLink>()) {
#ifdef VECTO_MOTION_ANALYSIS
  static std::once_flag registration;
  std::call_once(registration, [] { motion_analysis::install_opencv_analyzer(); motion_analysis::install_opencv_optical_flow(); });
#endif
  auto* timer = new QTimer(this); timer->setObjectName("trackingPollTimer"); timer->setInterval(33);
  using Footage = std::vector<std::pair<core::Uuid, const void*>>;
  connect(timer, &QTimer::timeout, this, [this, &editor, changed = std::move(changed), footage_changed = std::move(footage_changed),
      sources = Footage{}, next = Footage{}, refreshed = std::vector<core::Uuid>{}]() mutable {
    static const bool profile = vecto::platform::environment_set("VECTO_TRACKING_PROFILE");
    const auto began = std::chrono::steady_clock::now();
    bool updated = editor.tracking.poll(TabletInput::buttons() == Qt::NoButton);
    if (dense_->poll(editor)) updated = true;
    if (profile && editor.tracking.progress().running)
      std::fprintf(stderr, "tracking poll: %zu tracks, %.3f ms\n", editor.tracking.progress().tracks.size(),
          std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
    // Identity of each tracker's footage source (null while it is still opening).
    const auto& document = editor.session.document();
    next.clear(); refreshed.clear();
    for (const auto& tracker : document.motion_tracking.all()) {
      const auto* image = document.raster.find_image(document.motion_tracking.footage(tracker.owner));
      next.emplace_back(tracker.owner, image ? static_cast<const void*>(image->video_source.get()) : nullptr);
    }
    if (next != sources) {
      for (const auto& entry : next) if (std::ranges::find(sources, entry) == sources.end()) refreshed.push_back(entry.first);
      std::swap(sources, next);
      if (!refreshed.empty()) { if (footage_changed) footage_changed(refreshed); updated = true; }
    }
    if (updated) changed();
  });
  timer->start();
}
}
