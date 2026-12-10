#pragma once

#include "vecto/core/document_intents.hpp"

#include <optional>
#include <span>

namespace vecto::geometry {

enum class FittedPrimitiveKind { ellipse, line, rectangle, polygon, capsule };

// A transient fit in source-path local coordinates, never evaluated document state.
struct PrimitiveFit final {
  FittedPrimitiveKind kind{FittedPrimitiveKind::ellipse};
  core::Point center{};
  double rotation{};  // degrees
  double width{}, height{}, radius{};
  std::uint32_t sides{3};
  double error{};  // RMS boundary distance / source extent
};

// Uniform arc-length samples, capped at 128. Both boundary directions contribute
// to the score so a small arc cannot masquerade as a complete ellipse.
[[nodiscard]] std::optional<PrimitiveFit> fit_primitive(
    std::span<const core::Point> samples, bool closed);

}  // namespace vecto::geometry
