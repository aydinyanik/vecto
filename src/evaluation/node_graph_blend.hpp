#pragma once
#include "../document/node_graph_blend_values.hpp"
#include "vecto/core/blend_evaluation.hpp"
#include <algorithm>

namespace vecto::core {
inline std::optional<GraphValue> evaluate_graph_blend(const BlendIntent& intent,
    const std::vector<SplineProfilePoint>& profile, const GraphGeometry& left,
    const GraphGeometry& right, std::string& error) {
  const auto fail = [&](std::string message) -> std::optional<GraphValue> { error = std::move(message); return {}; };
  if (left.members.empty() || right.members.empty()) return fail("Blend requires two non-empty source groups.");
  if (!valid_trim_profile(profile, 1.)) return fail("Blend Shape profile is invalid.");
  const std::size_t samples = std::size_t(intent.intermediate_count) + 2;
  const auto count = std::max(left.members.size(), right.members.size());
  if (samples > 1000 || count > 100'000 / samples) return fail("Blend output exceeds its native member budget.");
  const auto bounds_of = [](const GraphGeometry& geometry) {
    std::optional<Rect> bounds;
    for (const auto& member : geometry.members) {
      const auto local = transformed_bounds(member.path->bounds, member.local_matrix);
      bounds = bounds ? united(*bounds, local) : local;
    }
    return *bounds;
  };
  const auto a_bounds = bounds_of(left), b_bounds = bounds_of(right);
  const auto collapsed = [](GraphGeometry::Member member, Rect bounds) {
    member.local_matrix = {0, 0, 0, 0, bounds.x + bounds.width * .5, bounds.y + bounds.height * .5};
    return member;
  };
  struct Pair { GraphGeometry::Member a, b; BlendContourCorrespondence correspondence; };
  std::vector<Pair> pairs; pairs.reserve(count);
  std::size_t source_segments{};
  for (std::size_t i = 0; i < count; ++i) {
    auto a = i < left.members.size() ? left.members[i] : collapsed(right.members[i], a_bounds);
    auto b = i < right.members.size() ? right.members[i] : collapsed(left.members[i], b_bounds);
    for (const auto& path : {a.path, b.path}) {
      source_segments += std::ranges::count_if(path->elements, [](const auto& e) { return e.verb != PathVerb::move && e.verb != PathVerb::close; });
      if (source_segments > 100'000) return fail("Blend exceeds the geometry work budget.");
    }
    const auto correspondence = infer_blend_correspondence(*a.path, *b.path, &error);
    if (!correspondence) return {};
    pairs.push_back({std::move(a), std::move(b), *correspondence});
  }
  auto output = std::make_shared<GraphGeometry>(); output->members.reserve(count * samples);
  std::size_t segments{};
  // Sample-major ordering matches native grouped Blend. Reversing the stack
  // reverses samples, never the ordered members inside each source group.
  for (std::size_t order = 0; order < samples; ++order) {
    const auto sample = intent.reverse_stacking ? samples - order - 1 : order;
    const double t = blend_profile_progress(profile, double(sample) / double(samples - 1));
    for (std::size_t i = 0; i < count; ++i) {
      if ((!sample && i >= left.members.size()) || (sample + 1 == samples && i >= right.members.size())) continue;
      const auto& pair = pairs[i];
      auto member = !sample ? pair.a : pair.b;
      if (sample && sample + 1 != samples) {
        const auto& correspondence = pair.correspondence;
        member.path = interpolate_blend_paths(*pair.a.path, *pair.b.path, t,
            correspondence.source_a_start, correspondence.source_b_start,
            correspondence.source_a_reversed != intent.reverse_a,
            correspondence.source_b_reversed != intent.reverse_b, &error);
        if (!member.path) return {};
        member.local_matrix = interpolate_blend_transform(pair.a.local_matrix, pair.b.local_matrix, t);
        member.filled_region = pair.a.filled_region && pair.b.filled_region;
      }
      segments += std::ranges::count_if(member.path->elements, [](const auto& e) { return e.verb != PathVerb::move && e.verb != PathVerb::close; });
      if (segments > 100'000) return fail("Blend exceeds the geometry output budget.");
      member.index = std::uint32_t(sample); member.count = std::uint32_t(samples);
      output->members.push_back(std::move(member));
    }
  }
  return GraphValue{GraphGeometryPtr{output}};
}
} // namespace vecto::core
