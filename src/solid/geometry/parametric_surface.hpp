#pragma once

#include "parametric_mesh.hpp"

#include <array>
#include <functional>
#include <map>
#include <set>
#include <span>
#include <utility>

namespace vecto::solid::parametric {

struct Vector final {
  double x{}, y{}, z{};
  [[nodiscard]] Vector operator+(Vector) const noexcept;
  [[nodiscard]] Vector operator-(Vector) const noexcept;
  [[nodiscard]] Vector operator*(double) const noexcept;
  [[nodiscard]] Vector operator/(double) const noexcept;
};
[[nodiscard]] double dot(Vector, Vector) noexcept;
[[nodiscard]] Vector cross(Vector, Vector) noexcept;
[[nodiscard]] double length(Vector) noexcept;
[[nodiscard]] Vector unit(Vector) noexcept;
[[nodiscard]] Vector rotate(Vector value, Vector axis, double angle) noexcept;
// Preserve an outward shading normal shared by all faces of a smooth vertex fan.
[[nodiscard]] Vector orient_normal(Vector normal, std::span<const Vector> faces);

// A corner may carry a texture coordinate (glTF convention: U right, V down the
// image). A triangle with an unmapped corner takes a box projection instead.
struct Corner final {
  std::uint32_t position{}, normal{};
  float u{}, v{};
  bool mapped{};
};
[[nodiscard]] Corner mapped(Corner, double u, double v) noexcept;

// Texture repeats of a chart whose U and V directions measure these lengths: the
// shorter direction spans one repeat, the longer the nearest whole number of them.
[[nodiscard]] std::array<double, 2> uv_repeats(double u_length, double v_length) noexcept;

// Unmirrored image directions of a flat face with this outward normal.
struct PlaneFrame final { Vector u, v; };
[[nodiscard]] PlaneFrame plane_frame(Vector normal) noexcept;

// Position welding is independent of shading topology: smooth patch borders
// share geometry, and a deliberately sharp edge may retain two different normals.
// Texture seams split welded positions in the finished mesh: Mesh::surface is
// indexed like Mesh::vertices. The welded positions keep their order as a prefix.
class Builder final {
 public:
  // An untextured builder makes intermediate geometry: no seams, no surface data.
  explicit Builder(double extent, bool textured = true);
  Corner vertex(Vector position, Vector normal);
  Corner with_normal(Corner, Vector normal);
  [[nodiscard]] Vector position(Corner) const;
  // False when the triangle was dropped as degenerate.
  bool triangle(Corner, Corner, Corner, bool orient_from_normals = true);
  // Two triangles; their shared diagonal is a hidden edge (Mesh::hidden_edges) when both exist.
  void quad(Corner, Corner, Corner, Corner);
  // A planar convex polygon as a fan from its first corner; the fan's inner edges are hidden.
  void polygon(std::span<const Corner>);
  // Marks the edge between two welded positions as a triangulation diagonal (Mesh::hidden_edges).
  void hide_edge(Corner, Corner);
  // Map a flat face's corners by its own plane, at whole repeats over its extents.
  void map_face(std::span<Corner>, Vector normal) const;
  [[nodiscard]] Mesh finish();
 private:
  struct Variant final {
    std::uint32_t point{}, next{};
    float u{}, v{};
  };
  [[nodiscard]] std::uint32_t variant(const Corner&);
  Mesh mesh_;
  bool textured_;
  double extent_;
  double quantum_;
  std::map<std::array<std::int64_t, 3>, std::uint32_t> positions_;
  std::set<std::pair<std::uint32_t, std::uint32_t>> hidden_;
  std::vector<Vec3> points_;
  std::vector<std::uint32_t> first_variant_;
  std::vector<Variant> variants_;
};

struct ProfilePoint final {
  double radius{}, height{};
  double normal_radius{}, normal_height{};
};
struct Point2 final { double x{}, y{}; };
[[nodiscard]] std::vector<ProfilePoint> rounded_profile(std::span<const Point2>, double radius,
    unsigned segments, core::Parametric3DEdge mode, bool preserve_axis = false);
void revolve(Builder&, std::span<const ProfilePoint>, unsigned segments,
    double start = 0, double sweep = 360, Vector scale = {1, 1, 1}, Vector offset = {},
    bool axis_z = false);
using Curve = std::function<Vector(double)>;
void tube(Builder&, const Curve&, double radius, unsigned along, unsigned around,
    bool closed, double bevel, unsigned edge_segments, core::Parametric3DEdge);

struct Polyhedron final {
  std::vector<Vector> vertices;
  std::vector<std::vector<unsigned>> faces;
};
[[nodiscard]] Polyhedron platonic(unsigned variant, double radius);
void convex(Builder&, const Polyhedron&, double bevel, unsigned segments, core::Parametric3DEdge);
void append(Builder&, const Mesh&, const std::function<Vector(Vector)>& position,
            const std::function<Vector(Vector, Vector)>& normal);

}  // namespace vecto::solid::parametric
