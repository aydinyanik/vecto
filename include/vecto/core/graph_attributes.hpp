#pragma once

#include "vecto/core/color.hpp"
#include "vecto/core/document_value_types.hpp"
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace vecto::core {
enum class GraphAttributeDomain : std::uint8_t { point, curve };
using GraphAttributeValue = std::variant<double, std::int64_t, bool, Point, Color>;
// Disposable columns indexed by canonical path element. Curve values live at
// their contour's Move element; closing duplicates never introduce another point.
struct GraphAttribute final {
  std::string name;
  GraphAttributeDomain domain{GraphAttributeDomain::point};
  std::vector<GraphAttributeValue> values;
};
struct GraphAttributeTable final {
  std::vector<GraphAttribute> columns;
};
inline constexpr std::size_t kGraphAttributeColumns = 64;
inline constexpr std::size_t kGraphAttributeCells = 1'000'000;
} // namespace vecto::core
