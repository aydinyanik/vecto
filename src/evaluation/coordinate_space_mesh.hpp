#pragma once
#include "coordinate_space_mapping.hpp"
#include "vecto/core/evaluated_coordinate_space.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include <functional>
#include <optional>
#include <string>

namespace vecto::core {
using CoordinateSettingsSampler = std::function<CoordinateSpaceSettings(Point, std::uint32_t, std::uint32_t, std::uint32_t)>;
struct CoordinatePixelGrid final { std::uint32_t columns{}, rows{}; Rect bounds; };
[[nodiscard]] EvaluatedCoordinateSpace make_coordinate_mesh(const CoordinateSpaceSettings&,
    const CoordinateMapContext&, EvaluationQuality, CoordinatePixelGrid,
    const CoordinateSettingsSampler&, std::optional<std::string>& warning);
} // namespace vecto::core
