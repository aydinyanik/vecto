#pragma once
#include <memory>
namespace vecto::core {
struct FieldHeatMap;
struct FieldHeatMapRequest;
// Called for one prepared Curvature Field with an identity remap.
[[nodiscard]] std::shared_ptr<const FieldHeatMap> curvature_heat_map(const FieldHeatMapRequest&);
}
