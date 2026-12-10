#pragma once
#include "vecto/core/document_value_types.hpp"

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace vecto::core {
// Keyed world transforms of a replay stream's source owners, per integral frame from
// the replay start. Ink Bleed stains persist wherever the source has been, so its
// evaluated bounds follow the source's path through the evaluated frame. Recipes are
// interned per document intent, so these transforms are fixed for a recipe: they are
// probed lazily and never depend on how far the renderer has replayed.
class DatamoshSweep final {
 public:
  // An owner's world transform from its own and its ancestors' keys at a frame.
  using Probe = std::function<std::optional<AffineTransform>(const Uuid&, double)>;
  explicit DatamoshSweep(double start) : start_(start) {}
  // Each owner's motion from every integral frame through `frame` to `frame`, as
  // world-space transforms; consecutive repeats (a resting owner) are collapsed.
  [[nodiscard]] std::shared_ptr<const std::vector<AffineTransform>> path(
      std::span<const Uuid> owners, double frame, const Probe& probe);

 private:
  std::mutex mutex_;
  double start_{};
  std::unordered_map<Uuid, std::vector<std::optional<AffineTransform>>> worlds_;
};
}  // namespace vecto::core
