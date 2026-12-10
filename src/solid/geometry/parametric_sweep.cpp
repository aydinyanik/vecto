#include "parametric_surface.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::solid::parametric {
namespace {
constexpr double tau = 2 * std::numbers::pi;

Vector curve_tangent(const Curve& curve, double t, bool closed) {
  constexpr double delta = 1e-5;
  const auto sample = [&](double at) {
    if (closed) at -= std::floor(at);
    return curve(std::clamp(at, 0., 1.));
  };
  return unit(sample(t + delta) - sample(t - delta));
}
}

void tube(Builder& builder, const Curve& curve, double radius, unsigned along, unsigned around,
    bool closed, double bevel, unsigned edge_segments, core::Parametric3DEdge mode) {
  struct Station final {
    double t{}, radius{}, radial_normal{1}, axial_normal{};
  };
  std::vector<Station> stations;
  double curve_length{};
  std::vector<double> distances{0};
  auto previous = curve(0);
  for (unsigned i = 1; i <= along; ++i) {
    const auto next = curve(double(i) / along);
    curve_length += length(next - previous);
    distances.push_back(curve_length);
    previous = next;
  }
  // Cap profiles are distances along the centre line, even on tapered spirals.
  const Curve arc_curve = [&, curve_length](double fraction) {
    if (closed) fraction -= std::floor(fraction);
    const double distance = std::clamp(fraction, 0., 1.) * curve_length;
    const auto at = std::upper_bound(distances.begin(), distances.end(), distance);
    const auto index = std::min<std::size_t>(along - 1, std::size_t(at - distances.begin() - 1));
    const double blend = (distance - distances[index]) /
        std::max(1e-12, distances[index + 1] - distances[index]);
    return curve((index + blend) / along);
  };
  const double edge = mode == core::Parametric3DEdge::none ? 0 : std::min({bevel, radius * .99, curve_length * .1});
  const double fraction = edge / std::max(curve_length, .001);
  if (closed) {
    for (unsigned i = 0; i <= along; ++i) stations.push_back({double(i) / along, radius});
  } else {
    const unsigned cap_segments = mode == core::Parametric3DEdge::bevel ? 1 : std::max(1u, edge_segments);
    if (edge > 0) {
      for (unsigned i = 0; i <= cap_segments; ++i) {
        const double a = std::numbers::pi / 2 * i / cap_segments;
        const double normal_angle = mode == core::Parametric3DEdge::bevel ? std::numbers::pi / 4 : a;
        stations.push_back({fraction * (1 - std::cos(a)), radius - edge + edge * std::sin(a),
                            std::sin(normal_angle), -std::cos(normal_angle)});
      }
    }
    for (unsigned i = 0; i <= along; ++i)
      stations.push_back({fraction + (1 - 2 * fraction) * i / along, radius});
    if (edge > 0) {
      for (unsigned i = 0; i <= cap_segments; ++i) {
        const double a = std::numbers::pi / 2 * i / cap_segments;
        const double normal_angle = mode == core::Parametric3DEdge::bevel ? std::numbers::pi / 4 : a;
        stations.push_back({1 - fraction + fraction * std::sin(a), radius - edge + edge * std::cos(a),
                            std::cos(normal_angle), std::sin(normal_angle)});
      }
    }
  }

  std::vector<Vector> tangents, frames;
  for (const auto& station : stations) tangents.push_back(curve_tangent(arc_curve, station.t, closed));
  const auto first = tangents.front();
  const auto reference = std::abs(first.y) < .9 ? Vector{0, 1, 0} : Vector{1, 0, 0};
  frames.push_back(unit(cross(first, reference)));
  for (std::size_t i = 1; i < stations.size(); ++i) {
    const auto axis = cross(tangents[i - 1], tangents[i]);
    const double sine = length(axis);
    const double cosine = std::clamp(dot(tangents[i - 1], tangents[i]), -1., 1.);
    auto frame = sine > 1e-12
        ? rotate(frames.back(), axis / sine, std::atan2(sine, cosine)) : frames.back();
    frames.push_back(unit(frame - tangents[i] * dot(frame, tangents[i])));
  }
  if (closed) {
    // Remove parallel-transport holonomy gradually, then reuse the first ring.
    // This avoids both a duplicate seam and a sudden twist at a knot's closure.
    const double correction = std::atan2(dot(first, cross(frames.back(), frames.front())),
                                         dot(frames.back(), frames.front()));
    for (std::size_t i = 0; i < stations.size(); ++i)
      frames[i] = rotate(frames[i], tangents[i], correction * stations[i].t);
    stations.pop_back();
    tangents.pop_back();
    frames.pop_back();
  }

  std::vector<Corner> rings;
  for (std::size_t i = 0; i < stations.size(); ++i) {
    const auto& station = stations[i];
    const auto tangent = tangents[i], u = frames[i], v = cross(tangent, u);
    const auto center = arc_curve(station.t);
    const double before = std::max(0., station.t - 1e-4), after = std::min(1., station.t + 1e-4);
    const auto curvature = (curve_tangent(arc_curve, after, closed) -
                            curve_tangent(arc_curve, before, closed)) /
        std::max(1e-12, (after - before) * curve_length);
    for (unsigned j = 0; j < around; ++j) {
      const double angle = tau * j / around;
      const auto radial = u * std::cos(angle) + v * std::sin(angle);
      rings.push_back(builder.vertex(center + radial * station.radius,
          radial * (station.radial_normal * std::max(.001, 1 - station.radius * dot(curvature, radial))) +
          tangent * station.axial_normal));
    }
  }
  // Texture coordinates: U along the centre line, V around the cross-section.
  const auto repeats = uv_repeats(curve_length, tau * radius);
  const auto station_u = [&](std::size_t i) {
    return repeats[0] * (i == stations.size() ? 1. : stations[i].t);
  };
  const auto ring_v = [&](unsigned j) { return repeats[1] * double(j) / around; };
  const auto links = closed ? stations.size() : stations.size() - 1;
  for (std::size_t i = 0; i < links; ++i) {
    const auto next = (i + 1) % stations.size();
    for (unsigned j = 0; j < around; ++j) {
      const auto k = (j + 1) % around;
      builder.quad(mapped(rings[i * around + j], station_u(i), ring_v(j)),
                   mapped(rings[i * around + k], station_u(i), ring_v(j + 1)),
                   mapped(rings[next * around + k], station_u(i + 1), ring_v(j + 1)),
                   mapped(rings[next * around + j], station_u(i + 1), ring_v(j)));
    }
  }
  if (!closed) {
    for (const auto end : {false, true}) {
      const std::size_t index = end ? stations.size() - 1 : 0;
      const auto normal = tangents[index] * (end ? 1 : -1);
      const auto center = arc_curve(stations[index].t);
      std::vector<Corner> cap{builder.vertex(center, normal)};
      for (unsigned j = 0; j < around; ++j) {
        const double angle = tau * j / around;
        const auto radial = frames[index] * std::cos(angle) + cross(tangents[index], frames[index]) * std::sin(angle);
        cap.push_back(builder.vertex(center + radial * stations[index].radius, normal));
      }
      builder.map_face(cap, normal);
      // One flat disc: the spokes from its centre are triangulation, hidden by Wireframe.
      for (unsigned j = 0; j < around; ++j) {
        builder.triangle(cap[0], cap[1 + j], cap[1 + (j + 1) % around]);
        builder.hide_edge(cap[0], cap[1 + j]);
      }
    }
  }
}

}  // namespace vecto::solid::parametric
