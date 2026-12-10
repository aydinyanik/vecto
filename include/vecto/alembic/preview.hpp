#pragma once
#include <array>
#include <filesystem>
#include <memory>
#include <stop_token>
#include <vector>

namespace vecto::alembic {
// Disposable source-inspection geometry, in archive/world coordinates. Never document intent.
struct PreviewScene final {
  using Point = std::array<double, 3>;
  std::vector<Point> points;
  std::vector<unsigned> point_cloud;
  std::vector<std::array<unsigned, 2>> edges;
  std::vector<std::array<unsigned, 3>> triangles;
  Point minimum{}, maximum{};
};
// First sample, including mesh/subdivision cages, curves, points and camera frusta.
// Worker only; bounded to 200k vertices / 300k edges / 100k triangles / 100k objects.
[[nodiscard]] std::shared_ptr<const PreviewScene> read_preview(const std::filesystem::path&, std::stop_token = {});
}
