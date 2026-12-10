#pragma once
// Dense Point Cloud (TRACK-005): a decoded frame reduced to the reconstruction's analysis size, and
// the finished cloud written as a Gaussian Splat capture.
#include "vecto/core/camera_scene.hpp"
#include "vecto/core/dense_point_cloud.hpp"
#include <filesystem>
#include <cstdint>
#include <string>
#include <vector>

namespace vecto::core {
struct ImagePixels;

// The source pixels one reduced pixel averages along an axis, with their shares (area averaging).
struct AreaTaps final {
  std::uint32_t first{};
  std::vector<float> weights;
};
[[nodiscard]] std::vector<AreaTaps> area_taps(std::uint32_t source, std::uint32_t target);

// Area-averaged luma (the flow estimator's definition) and, with `color`, sRGB bytes. The luma comes
// from the decoder's own planes where the frame carries them, otherwise from its working pixels.
// Throws std::runtime_error for a frame without readable pixels.
[[nodiscard]] DenseCloudFrame dense_cloud_frame(const ImagePixels& pixels, std::uint32_t width,
    std::uint32_t height, bool color);

// Writes `cloud` as a binary 3D Gaussian Splatting .ply in the scene's artboard space
// (A = scale * R X + origin): one isotropic splat per point, 0.6 of the point's spacing in radius,
// its colour as the degree-0 term. The file is `folder`/point-cloud-<content digest>.ply (the folder
// is created; equal clouds share one file), written under another name first and moved into place.
// Returns its path.
[[nodiscard]] std::filesystem::path write_dense_cloud_ply(const std::filesystem::path& folder,
    const DenseCloud& cloud, const SceneFrame& frame);
}  // namespace vecto::core
