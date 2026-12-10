#pragma once
#include "vecto/core/canonical_path.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace vecto::core {
enum class EvaluationQuality : std::uint8_t;
enum class PunchExit : std::uint8_t;
enum class PunchOutput : std::uint8_t;
}  // namespace vecto::core

namespace vecto::geometry {

struct PunchCutter final {
  std::shared_ptr<const core::CanonicalPath> path;
  // Travel in the operands' space; any nonzero length.
  core::Point direction{1.0, 0.0};
};

struct PunchSettings final {
  core::PunchExit exit{};
  core::PunchOutput output{};
  core::EvaluationQuality quality{};
  double tolerance{0.25};
};

struct PunchResult final {
  std::shared_ptr<const core::CanonicalPath> path;
  std::optional<std::string> warning;
  std::size_t path_operations{};
};

// Removes each cutter from the base in order, like Difference, and moves the
// removed region along the cutter's travel until it leaves the base: every
// ray parallel to the travel shifts its removed span to the exit boundary, or
// ahead of the cutter once the cutter has passed it. The shift varies only
// across the travel, so the moved region keeps the removed area exactly.
// Curved input is flattened within the tolerance for the moved region only.
[[nodiscard]] PunchResult evaluate_punch_paths(
    const std::shared_ptr<const core::CanonicalPath>& base,
    std::span<const PunchCutter> cutters, const PunchSettings& settings);

}  // namespace vecto::geometry
