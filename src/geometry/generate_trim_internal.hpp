#pragma once

#include "generate_trim.hpp"
#include "../modifiers/curl_network.hpp"
#include "point_math.hpp"

namespace vecto::geometry::trim_detail {

inline constexpr double kEpsilon = 1.0e-9;
struct Cubic final {
  core::Point start, control1, control2, end;
  double length{};
  std::optional<core::CubicSourceSpan> source{};
};
struct Contour final {
  core::Point start;
  std::vector<Cubic> edges;
  bool closed{};
  core::FillRule fill_rule{core::FillRule::non_zero};
  core::Uuid source_contour{};
};
struct IndexedContour final {
  Contour contour;
  std::uint32_t index{};
  std::size_t source_index{};
  double length{}, preceding_length{};
  std::uint32_t field_index{};
  std::shared_ptr<const core::curl_detail::CurlNetwork> network;
  // Original contour order, restricted to one connected component.
  std::vector<std::pair<std::size_t, std::size_t>> network_contours;
  std::shared_ptr<const std::vector<const core::CubicSourceSpan*>> network_sources;
};

double cubic_parameter_at_length(const Cubic& edge, double target) noexcept;
std::optional<Cubic> subcurve(const Cubic& edge, double from, double to) noexcept;
using point_math::update_bounds;

void append_trim_networks(const core::CanonicalPath& input, std::size_t source_index,
    std::uint32_t field_offset, double& total_length,
    std::vector<IndexedContour>& domains, GenerateResult& result);
std::optional<core::CanonicalPath> retained_network(const IndexedContour& domain,
    const core::CanonicalPath& input, double from, double to, std::size_t& work, bool& overflow);

}  // namespace vecto::geometry::trim_detail
