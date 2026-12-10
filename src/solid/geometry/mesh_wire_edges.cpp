#include "solid/geometry/mesh_wire_edges.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <tuple>

namespace vecto::solid {
namespace {

struct Corner3 final {
  double x{}, y{}, z{};
};

Corner3 point(Vec3 value) {
  return {value.x, value.y, value.z};
}

Corner3 subtract(Corner3 a, Corner3 b) {
  return {a.x - b.x, a.y - b.y, a.z - b.z};
}

Corner3 cross(Corner3 a, Corner3 b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

double dot(Corner3 a, Corner3 b) {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

// The unit normal of a triangle; zero when it is degenerate.
Corner3 face_normal(std::span<const Vec3> positions, Triangle t) {
  const auto a = point(positions[t.a]);
  const auto normal = cross(subtract(point(positions[t.b]), a), subtract(point(positions[t.c]), a));
  const double length = std::sqrt(dot(normal, normal));
  if (!(length > 0)) return {};
  return {normal.x / length, normal.y / length, normal.z / length};
}

std::array<std::uint32_t, 3> corners(Triangle t) {
  return {t.a, t.b, t.c};
}

// One triangle side: the welded end points (sorted), its triangle and its edge number.
struct Side final {
  std::uint32_t low{}, high{};
  std::uint32_t face{};
  std::uint8_t edge{};
};

}  // namespace

std::vector<std::uint8_t> wire_hidden_edges(const Mesh& mesh) {
  if (mesh.hidden_edges.size() == mesh.triangles.size()) return mesh.hidden_edges;
  return derive_hidden_edges(mesh.vertices, mesh.triangles);
}

std::vector<std::uint8_t> derive_hidden_edges(std::span<const Vec3> positions, std::span<const Triangle> triangles) {
  std::vector<std::uint8_t> hidden(triangles.size(), 0);
  // Texture and normal seams split vertices; edges are matched by position.
  std::map<std::tuple<float, float, float>, std::uint32_t> welded;
  std::vector<std::uint32_t> weld(positions.size());
  for (std::size_t i = 0; i < positions.size(); ++i) {
    const auto p = positions[i];
    weld[i] = welded.emplace(std::tuple{p.x, p.y, p.z}, std::uint32_t(welded.size())).first->second;
  }
  std::vector<Side> sides;
  sides.reserve(triangles.size() * 3);
  for (std::uint32_t face = 0; face < triangles.size(); ++face) {
    const auto ids = corners(triangles[face]);
    for (std::uint8_t edge = 0; edge < 3; ++edge) {
      const auto a = weld[ids[edge]], b = weld[ids[(edge + 1) % 3]];
      if (a == b) continue;
      sides.push_back({std::min(a, b), std::max(a, b), face, edge});
    }
  }
  std::ranges::sort(sides, {}, [](const Side& s) { return std::pair{s.low, s.high}; });
  // A quad's diagonal is the longest side of both its triangles.
  const auto longest = [&](std::uint32_t face, std::uint8_t edge) {
    const auto ids = corners(triangles[face]);
    const auto length = [&](unsigned k) {
      const auto d = subtract(point(positions[ids[(k + 1) % 3]]), point(positions[ids[k]]));
      return dot(d, d);
    };
    const double own = length(edge);
    return own > length((edge + 1) % 3) * (1 + 1e-4) && own > length((edge + 2) % 3) * (1 + 1e-4);
  };
  constexpr double kFacing = 0.9;
  for (std::size_t i = 0; i < sides.size();) {
    std::size_t end = i + 1;
    while (end < sides.size() && sides[end].low == sides[i].low && sides[end].high == sides[i].high) ++end;
    if (end - i == 2 && sides[i].face != sides[i + 1].face) {
      const auto& first = sides[i];
      const auto& second = sides[i + 1];
      const double facing = dot(face_normal(positions, triangles[first.face]), face_normal(positions, triangles[second.face]));
      if (facing >= kFacing && longest(first.face, first.edge) && longest(second.face, second.edge)) {
        hidden[first.face] |= std::uint8_t(1u << first.edge);
        hidden[second.face] |= std::uint8_t(1u << second.edge);
      }
    }
    i = end;
  }
  return hidden;
}

void hide_slab_edges(Mesh& mesh, std::size_t caps) {
  if (mesh.triangles.size() < 2 * caps) return;
  mesh.hidden_edges.assign(mesh.triangles.size(), 0);
  // Cap edges shared by two coplanar cap triangles are inside the flat cap.
  std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<std::pair<std::uint32_t, std::uint8_t>>> edges;
  for (std::uint32_t face = 0; face < caps; ++face) {
    const auto ids = corners(mesh.triangles[face]);
    for (std::uint8_t edge = 0; edge < 3; ++edge) {
      const auto a = ids[edge], b = ids[(edge + 1) % 3];
      edges[std::minmax(a, b)].emplace_back(face, edge);
    }
  }
  constexpr double kCoplanar = 1 - 1e-6;
  for (const auto& [key, uses] : edges) {
    (void)key;
    if (uses.size() != 2) continue;
    const auto first = face_normal(mesh.vertices, mesh.triangles[uses[0].first]);
    const auto second = face_normal(mesh.vertices, mesh.triangles[uses[1].first]);
    if (dot(first, second) < kCoplanar) continue;
    for (const auto& [face, edge] : uses) mesh.hidden_edges[face] |= std::uint8_t(1u << edge);
  }
  // The back cap reverses each front triangle: {c, b, a} has the front's edges 1, 0, 2.
  for (std::size_t face = 0; face < caps; ++face) {
    const auto front = mesh.hidden_edges[face];
    mesh.hidden_edges[caps + face] =
        std::uint8_t(((front >> 1) & 1u) | ((front & 1u) << 1) | (front & 4u));
  }
  // Rim quads {b, a, a'} and {b, a', b'}: their diagonal is b to a'.
  for (std::size_t face = 2 * caps; face + 1 < mesh.triangles.size(); face += 2) {
    mesh.hidden_edges[face] |= std::uint8_t(1u << 2);
    mesh.hidden_edges[face + 1] |= std::uint8_t(1u << 0);
  }
}

}  // namespace vecto::solid
