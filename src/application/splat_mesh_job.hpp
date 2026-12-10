#pragma once
// Point Cloud > Mesh job (gaussian-splats.md section 12): one background job on the analysis lane
// that reconstructs a surface from points of a decoded Gaussian Splat capture (screened Poisson,
// surface_reconstruction.hpp) and writes it as a binary glTF file. The worker reads an immutable
// request; the commands accept the result only while the object still shows the same capture.
#include "vecto/core/gaussian_splat_source.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace vecto::core {

struct SplatMeshRequest final {
  // The capture as the object shows it (without its deleted points).
  std::shared_ptr<const GaussianSplatSource> capture;
  // The points to mesh, ascending indices into `capture`.
  std::vector<std::uint32_t> points;
  // Whether `points` is a selected part of the capture. A part is trimmed to a narrow rim, so it
  // does not reach over its neighbours; a whole capture closes wider gaps between its points.
  bool part{};
  // Whether the capture's colours are sRGB-encoded (splat_capture_srgb).
  bool srgb{true};
  // The saved document's Bakes folder: the mesh is written into it.
  std::filesystem::path folder;
};

struct SplatMeshSnapshot final {
  bool finished{};
  bool stopped{};
  std::string stage;      // "Reading points", "Building the surface", "Writing the mesh"
  double fraction{};      // 0..1 of the whole job
  std::string error;
  // Results of a finished job without an error.
  std::filesystem::path file;
  std::size_t points{};
  std::size_t triangles{};
  double seconds{};
};

class SplatMeshJob final {
 public:
  explicit SplatMeshJob(SplatMeshRequest);
  ~SplatMeshJob();
  SplatMeshJob(const SplatMeshJob&) = delete;
  SplatMeshJob& operator=(const SplatMeshJob&) = delete;

  void stop() noexcept;
  [[nodiscard]] SplatMeshSnapshot snapshot() const;

 private:
  struct State;
  std::shared_ptr<State> state_;
};

}  // namespace vecto::core
