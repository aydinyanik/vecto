// Point Cloud > Mesh job (gaussian-splats.md section 12).
#include "splat_mesh_job.hpp"

#include "surface_mesh_glb.hpp"
#include "tracking_lane.hpp"
#include "vecto/core/surface_reconstruction.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <stop_token>
#include <utility>

namespace vecto::core {
namespace {

// The shares of the job's progress: reading the points, then the reconstruction, then the file.
constexpr double kReadShare = .05;
constexpr double kSurfaceShare = .95;
// SH degree 0 to colour: colour = 0.5 + kHarmonic * f_dc.
constexpr float kHarmonic = 0.28209479177387814f;
// A Dense Point Cloud draws each point as a splat of 0.6 of the point spacing.
constexpr float kSplatRadius = .6f;
// How far from its points a surface is kept, in point spacings (SurfaceReconstructionSettings::support).
constexpr float kPartSupport = 1;
constexpr float kWholeSupport = 2;

std::vector<SurfaceSample> samples_of(const SplatMeshRequest& request) {
  const auto& capture = *request.capture;
  const bool normals = capture.normals.size() == capture.count;
  std::vector<SurfaceSample> samples;
  samples.reserve(request.points.size());
  for (const auto index : request.points) {
    if (index >= capture.count) continue;
    const auto splat = splat_at(capture, index);
    SurfaceSample sample;
    sample.position = splat.centre;
    sample.normal = normals ? splat_normal_at(capture, index) : std::array<float, 3>{0, 0, 1};
    for (std::size_t channel = 0; channel < 3; ++channel) {
      sample.color[channel] = std::clamp(.5f + kHarmonic * splat.sh0[channel], 0.f, 1.f);
    }
    sample.spacing = std::max({splat.scale[0], splat.scale[1], splat.scale[2]}) / kSplatRadius;
    const bool finite = std::isfinite(sample.position[0]) && std::isfinite(sample.position[1]) &&
                        std::isfinite(sample.position[2]);
    if (finite) samples.push_back(sample);
  }
  return samples;
}

}  // namespace

struct SplatMeshJob::State final {
  mutable std::mutex mutex;
  SplatMeshSnapshot snapshot;
  std::stop_source stop;
};

SplatMeshJob::SplatMeshJob(SplatMeshRequest request) : state_(std::make_shared<State>()) {
  if (!request.capture || request.points.empty()) throw std::runtime_error("There are no points to mesh");
  if (!surface_reconstruction_available()) throw std::runtime_error("Meshing is unavailable in this build");
  state_->snapshot.stage = "Reading points";

  submit_tracking_analysis(state_->stop, [state = state_, request = std::move(request)] {
    const auto stop = state->stop.get_token();
    const auto update = [&](auto&& change) {
      std::lock_guard lock(state->mutex);
      change(state->snapshot);
    };
    const auto began = std::chrono::steady_clock::now();
    std::string error;
    std::filesystem::path file;
    std::size_t points{};
    std::size_t triangles{};
    try {
      const auto samples = samples_of(request);
      points = samples.size();
      update([](SplatMeshSnapshot& s) {
        s.stage = "Building the surface";
        s.fraction = kReadShare;
      });
      SurfaceReconstructionSettings settings;
      settings.support = request.part ? kPartSupport : kWholeSupport;
      const auto mesh = reconstruct_surface(samples, settings, stop, [&](float fraction) {
        update([&](SplatMeshSnapshot& s) { s.fraction = kReadShare + (kSurfaceShare - kReadShare) * double(fraction); });
      });
      if (stop.stop_requested()) throw SurfaceReconstructionStopped{};
      triangles = mesh.triangle_count();
      update([](SplatMeshSnapshot& s) {
        s.stage = "Writing the mesh";
        s.fraction = kSurfaceShare;
      });
      file = write_surface_glb(request.folder, mesh, request.srgb);
    } catch (const SurfaceReconstructionStopped&) {
      // Reported through `stopped` below.
    } catch (const std::exception& e) {
      if (!stop.stop_requested()) error = e.what();
    } catch (...) {
      error = "Unknown meshing failure";
    }
    std::lock_guard lock(state->mutex);
    auto& s = state->snapshot;
    s.finished = true;
    s.stopped = stop.stop_requested();
    s.error = std::move(error);
    s.file = std::move(file);
    s.points = points;
    s.triangles = triangles;
    s.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
    s.fraction = 1;
  });
}

SplatMeshJob::~SplatMeshJob() { stop(); }

void SplatMeshJob::stop() noexcept { state_->stop.request_stop(); }

SplatMeshSnapshot SplatMeshJob::snapshot() const {
  std::lock_guard lock(state_->mutex);
  return state_->snapshot;
}

}  // namespace vecto::core
