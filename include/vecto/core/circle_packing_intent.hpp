#pragma once
#include "vecto/core/document_primitives.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <type_traits>

namespace vecto::core {
enum class CirclePackingPattern : std::uint8_t { packing, apollonian };
enum class CirclePackingLayout : std::uint8_t { dense, stable };
enum class CirclePackingSizes : std::uint8_t { uniform, mixed };
enum class CirclePackingSource : std::uint8_t { iterate, random, size_bands };
enum class CirclePackingFit : std::uint8_t { diameter, contain };
enum class CirclePackingOrientation : std::uint8_t { unchanged, boundary_tangent };
enum class CirclePackingOrder : std::uint8_t { large_first, center_out, edge_in, left_right, random };
inline constexpr std::array<std::string_view, 2> kCirclePackingPatterns{"packing", "nested-apollonian"};
inline constexpr std::array<std::string_view, 2> kCirclePackingLayouts{"dense", "stable"};
inline constexpr std::array<std::string_view, 2> kCirclePackingSizes{"uniform", "mixed"};
inline constexpr std::array<std::string_view, 3> kCirclePackingSources{"iterate", "random", "size-bands"};
inline constexpr std::array<std::string_view, 2> kCirclePackingFits{"diameter", "contain"};
inline constexpr std::array<std::string_view, 2> kCirclePackingOrientations{"unchanged", "boundary-tangent"};
inline constexpr std::array<std::string_view, 5> kCirclePackingOrders{
    "large-first", "center-out", "edge-in", "left-right", "random"};

struct CirclePackingIntent final {
  // Structural reference. All distances and placement coordinates are generator-local.
  std::optional<Uuid> target;
#define VECTO_CIRCLE_NUMBER(M, L, LOW, HIGH, D, I) std::conditional_t<I, std::uint32_t, double> M{D};
#include "vecto/core/circle_packing_numbers.inc"
#undef VECTO_CIRCLE_NUMBER
#define VECTO_CIRCLE_CHOICE(M, L, T, D, N) T M{T::D};
#include "vecto/core/circle_packing_choices.inc"
#undef VECTO_CIRCLE_CHOICE
  friend bool operator==(const CirclePackingIntent&, const CirclePackingIntent&) = default;
};
template<class Intent, class Visitor>
bool visit_circle_packing_number(Intent& value, std::string_view property, Visitor&& visit) {
#define VECTO_CIRCLE_NUMBER(M, L, LOW, HIGH, D, I) \
  if (property == "circle_packing." #M) { visit(value.M, double(LOW), double(HIGH)); return true; }
#include "vecto/core/circle_packing_numbers.inc"
#undef VECTO_CIRCLE_NUMBER
  return false;
}
template<class Intent, class Visitor>
bool visit_circle_packing_choice(Intent& value, std::string_view property, Visitor&& visit) {
#define VECTO_CIRCLE_CHOICE(M, L, T, D, N) \
  if (property == "circle_packing." #M) { visit(value.M, N); return true; }
#include "vecto/core/circle_packing_choices.inc"
#undef VECTO_CIRCLE_CHOICE
  return false;
}
inline bool valid_circle_packing_intent(const CirclePackingIntent& value) {
  if (value.target && !is_uuid_v7(value.target->text())) return false;
#define VECTO_CIRCLE_NUMBER(M, L, LOW, HIGH, D, I) \
  if (!std::isfinite(double(value.M)) || double(value.M) < LOW || double(value.M) > HIGH) return false;
#include "vecto/core/circle_packing_numbers.inc"
#undef VECTO_CIRCLE_NUMBER
#define VECTO_CIRCLE_CHOICE(M, L, T, D, N) if (static_cast<unsigned>(value.M) >= N.size()) return false;
#include "vecto/core/circle_packing_choices.inc"
#undef VECTO_CIRCLE_CHOICE
  return true;
}
} // namespace vecto::core
