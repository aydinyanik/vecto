#pragma once

#include "vecto/core/canonical_path.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/image_trace_intent.hpp"

#include <functional>
#include <memory>
#include <string>

namespace vecto::geometry {
struct ImageTraceRegion final {
  std::shared_ptr<const core::CanonicalPath> path;
  core::Color color;
};
struct ImageTraceResult final {
  std::vector<ImageTraceRegion> regions;
  std::uint64_t pixels{}, boundary_edges{}, elements{}, bytes{};
  std::string error;
};
// The caller supplies its existing CPU budget. Each range writes disjoint data;
// absence of a scheduler gives the same deterministic result on one thread.
using ImageTraceParallel = std::function<void(std::size_t,
    const std::function<void(std::size_t, std::size_t)>&)>;
// Paths are in native pixel coordinates: [0,width] x [0,height]. Object size and
// viewport scale never participate in quantization, topology, or curve fitting.
[[nodiscard]] ImageTraceResult trace_image(const core::ImagePixels&,
    const core::ImageTraceIntent&, const ImageTraceParallel& = {});
} // namespace vecto::geometry
