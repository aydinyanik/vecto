#include "puzzle_internal.hpp"

#include "point_math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <utility>

namespace vecto::geometry::puzzle_detail {
namespace {

constexpr int kMergeRounds = 16;

bool layout_cut(std::uint64_t origin) {
  const auto tag = origin_tag(origin);
  return tag != OriginTag::outline && tag != OriginTag::inner_contour &&
      tag != OriginTag::border_cut;
}

// One merge round: every small piece joins its best neighbor; pieces already
// involved in a merge wait for the next round. Returns false when nothing merged.
bool merge_round(Arrangement& arrangement, const Region& region, const Region* inner,
                 double snap, double fraction) {
  const auto& faces = arrangement.faces;
  double total = 0.0;
  std::size_t count = 0;
  for (const auto& face : faces) {
    if (face.piece) {
      total += face.area;
      ++count;
    }
  }
  if (count < 2) {
    return false;
  }
  const double threshold = fraction * total / static_cast<double>(count);
  std::vector<bool> border(faces.size(), false);
  if (inner) {
    for (std::size_t face = 0; face < faces.size(); ++face) {
      border[face] = faces[face].piece &&
          !region_contains(*inner, face_probe(arrangement, faces[face], snap));
    }
  }
  // Shared cut length between each pair of neighboring pieces.
  std::map<std::pair<std::int32_t, std::int32_t>, double> shared;
  for (std::size_t edge = 0; edge < arrangement.edges.size(); ++edge) {
    const auto& value = arrangement.edges[edge];
    const auto left = arrangement.face_of[edge * 2];
    const auto right = arrangement.face_of[edge * 2 + 1];
    if (value.kind != EdgeKind::cut || left < 0 || right < 0 || left == right ||
        !faces[static_cast<std::size_t>(left)].piece ||
        !faces[static_cast<std::size_t>(right)].piece) {
      continue;
    }
    const double span = point_math::length(
        point_math::sub(arrangement.vertices[value.b], arrangement.vertices[value.a]));
    shared[{left, right}] += span;
    shared[{right, left}] += span;
  }
  std::vector<std::int32_t> small;
  for (std::size_t face = 0; face < faces.size(); ++face) {
    if (faces[face].piece && faces[face].area < threshold) {
      small.push_back(static_cast<std::int32_t>(face));
    }
  }
  std::ranges::sort(small, [&](std::int32_t a, std::int32_t b) {
    const double area_a = faces[static_cast<std::size_t>(a)].area;
    const double area_b = faces[static_cast<std::size_t>(b)].area;
    return area_a != area_b ? area_a < area_b : a < b;
  });
  std::vector<bool> locked(faces.size(), false);
  std::vector<std::pair<std::int32_t, std::int32_t>> merges;
  for (const auto face : small) {
    if (locked[static_cast<std::size_t>(face)]) {
      continue;
    }
    std::int32_t best = -1;
    bool best_same = false;
    double best_length = 0.0;
    const auto first = shared.lower_bound({face, std::numeric_limits<std::int32_t>::min()});
    for (auto at = first; at != shared.end() && at->first.first == face; ++at) {
      const auto neighbor = at->first.second;
      if (locked[static_cast<std::size_t>(neighbor)]) {
        continue;
      }
      const bool same = border[static_cast<std::size_t>(neighbor)] ==
          border[static_cast<std::size_t>(face)];
      if (best < 0 || (same && !best_same) || (same == best_same && at->second > best_length)) {
        best = neighbor;
        best_same = same;
        best_length = at->second;
      }
    }
    if (best < 0) {
      continue;
    }
    locked[static_cast<std::size_t>(face)] = true;
    locked[static_cast<std::size_t>(best)] = true;
    merges.emplace_back(face, best);
  }
  if (merges.empty()) {
    return false;
  }
  std::vector<std::int32_t> partner(faces.size(), -1);
  for (const auto& [a, b] : merges) {
    partner[static_cast<std::size_t>(a)] = b;
    partner[static_cast<std::size_t>(b)] = a;
  }
  std::vector<bool> removed(arrangement.edges.size(), false);
  for (std::size_t edge = 0; edge < arrangement.edges.size(); ++edge) {
    const auto left = arrangement.face_of[edge * 2];
    const auto right = arrangement.face_of[edge * 2 + 1];
    if (arrangement.edges[edge].kind == EdgeKind::cut && left >= 0 && right >= 0 &&
        partner[static_cast<std::size_t>(left)] == right) {
      removed[edge] = true;
    }
  }
  remove_edges(arrangement, removed, region, snap);
  return true;
}

}  // namespace

void merge_small_pieces(Arrangement& arrangement, const Region& region, const Region* inner,
                        double snap, double fraction) {
  for (int round = 0; round < kMergeRounds; ++round) {
    if (!merge_round(arrangement, region, inner, snap, fraction)) {
      return;
    }
  }
}

std::vector<Point> inner_contour_hits(const Arrangement& arrangement) {
  std::vector<bool> on_contour(arrangement.vertices.size(), false);
  std::vector<bool> on_cut(arrangement.vertices.size(), false);
  for (const auto& edge : arrangement.edges) {
    if (origin_tag(edge.origin) == OriginTag::inner_contour) {
      on_contour[edge.a] = true;
      on_contour[edge.b] = true;
    } else if (edge.kind == EdgeKind::cut && layout_cut(edge.origin)) {
      on_cut[edge.a] = true;
      on_cut[edge.b] = true;
    }
  }
  std::vector<Point> hits;
  for (std::size_t vertex = 0; vertex < arrangement.vertices.size(); ++vertex) {
    if (on_contour[vertex] && on_cut[vertex]) {
      hits.push_back(arrangement.vertices[vertex]);
    }
  }
  return hits;
}

std::vector<Point> spaced_along(const Region& inner, std::span<const Point> points,
                                double spacing) {
  struct Located final {
    std::size_t ring{};
    double parameter{};
    Point point{};
  };
  std::vector<Located> located;
  for (const Point point : points) {
    const auto nearest = nearest_on_region(inner, point);
    if (nearest.distance >= 0.0) {
      located.push_back({nearest.ring, nearest.parameter, point});
    }
  }
  std::ranges::sort(located, [](const Located& a, const Located& b) {
    return a.ring != b.ring ? a.ring < b.ring : a.parameter < b.parameter;
  });
  std::vector<Point> kept;
  std::size_t begin = 0;
  while (begin < located.size()) {
    std::size_t end = begin;
    while (end < located.size() && located[end].ring == located[begin].ring) {
      ++end;
    }
    const double total = polyline_length(inner.rings[located[begin].ring], true);
    std::vector<Located> ring;
    for (std::size_t at = begin; at < end; ++at) {
      if (ring.empty() || located[at].parameter - ring.back().parameter >= spacing) {
        ring.push_back(located[at]);
      }
    }
    // The gap across the ring's start counts too.
    while (ring.size() > 1 && total - ring.back().parameter + ring.front().parameter < spacing) {
      ring.pop_back();
    }
    // A single cut would only slit the ring; it stays one ring piece instead.
    if (ring.size() > 1) {
      for (const auto& item : ring) {
        kept.push_back(item.point);
      }
    }
    begin = end;
  }
  return kept;
}

}  // namespace vecto::geometry::puzzle_detail
