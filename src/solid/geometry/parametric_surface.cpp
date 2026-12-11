#include "parametric_surface.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace vecto::solid::parametric {

Vector Vector::operator+(Vector b) const noexcept { return {x + b.x, y + b.y, z + b.z}; }
Vector Vector::operator-(Vector b) const noexcept { return {x - b.x, y - b.y, z - b.z}; }
Vector Vector::operator*(double b) const noexcept { return {x * b, y * b, z * b}; }
Vector Vector::operator/(double b) const noexcept { return {x / b, y / b, z / b}; }
double dot(Vector a, Vector b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vector cross(Vector a, Vector b) noexcept {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double length(Vector a) noexcept { return std::sqrt(dot(a, a)); }
Vector unit(Vector a) noexcept {
  const auto magnitude = length(a);
  return magnitude > 1e-15 ? a / magnitude : Vector{0, 1, 0};
}
Vector rotate(Vector value, Vector axis, double angle) noexcept {
  const double c = std::cos(angle), s = std::sin(angle);
  return value * c + cross(axis, value) * s + axis * (dot(axis, value) * (1 - c));
}

Vector orient_normal(Vector normal, std::span<const Vector> faces) {
  for (unsigned iteration = 0; iteration < 128; ++iteration) {
    bool changed{};
    for (const auto face : faces) {
      const double cosine = dot(normal, face);
      if (cosine >= .001) {
        continue;
      }
      normal = unit(normal + face * (.001 - cosine));
      changed = true;
    }
    if (!changed) {
      return normal;
    }
  }
  const auto margin = [&](Vector candidate) {
    double minimum = 1;
    for (const auto face : faces) {
      minimum = std::min(minimum, dot(candidate, face));
    }
    return minimum;
  };
  double best = margin(normal);
  if (best > 0) {
    return normal;
  }
  // Nearly opposing faces make alternating projections converge arbitrarily
  // slowly. The centre of their smallest spherical cap is supported by one,
  // two or three faces. Enumerate those candidates to find the shared normal
  // with the largest outward margin, without splitting the smooth vertex fan.
  const auto consider = [&](Vector candidate) {
    const double magnitude = length(candidate);
    if (magnitude <= 1e-12) {
      return;
    }
    candidate = candidate / magnitude;
    const double value = margin(candidate);
    if (value > best) {
      best = value;
      normal = candidate;
    }
  };
  for (std::size_t i = 0; i < faces.size(); ++i) {
    consider(faces[i]);
    for (std::size_t j = i + 1; j < faces.size(); ++j) {
      consider(faces[i] + faces[j]);
      for (std::size_t k = j + 1; k < faces.size(); ++k) {
        const auto axis = cross(faces[i] - faces[j], faces[i] - faces[k]);
        consider(axis);
        consider(axis * -1);
      }
    }
  }
  if (best <= 0) {
    throw std::runtime_error("Parametric 3D vertex fan has no shared outward shading normal");
  }
  return normal;
}

Corner mapped(Corner corner, double u, double v) noexcept {
  corner.u = float(u);
  corner.v = float(v);
  corner.mapped = true;
  return corner;
}

std::array<double, 2> uv_repeats(double u_length, double v_length) noexcept {
  if (!(u_length > 1e-12) || !(v_length > 1e-12)) return {1, 1};
  const auto whole = [](double ratio) { return std::max(1., std::round(ratio)); };
  if (u_length >= v_length) return {whole(u_length / v_length), 1};
  return {1, whole(v_length / u_length)};
}

PlaneFrame plane_frame(Vector normal) noexcept {
  normal = unit(normal);
  // Image V follows +Y (down the page) unless the face looks along Y.
  const Vector reference = std::abs(normal.y) < .9 ? Vector{0, 1, 0} : Vector{0, 0, 1};
  const auto v = unit(reference - normal * dot(reference, normal));
  // cross(u, v) = -normal: the image is not mirrored when seen from outside.
  return {cross(normal, v), v};
}

namespace {
constexpr std::uint32_t no_variant = ~std::uint32_t{0};

// The world axis closest to a face normal, with its sign.
Vector dominant_axis(Vector normal) {
  const double x = std::abs(normal.x), y = std::abs(normal.y), z = std::abs(normal.z);
  if (x >= y && x >= z) return {std::copysign(1., normal.x), 0, 0};
  if (y >= z) return {0, std::copysign(1., normal.y), 0};
  return {0, 0, std::copysign(1., normal.z)};
}

Vector vector_of(Vec3 p) { return {p.x, p.y, p.z}; }

// glTF tangents from the finished UVs: XYZ follows +U, and W makes
// cross(normal, tangent) * W point up the image (towards -V).
void surface_tangents(Mesh& mesh) {
  const auto count = mesh.vertices.size();
  std::vector<Vector> along_u(count), along_v(count), normals(count);
  for (std::size_t face = 0; face < mesh.triangles.size(); ++face) {
    const auto t = mesh.triangles[face];
    const auto n = mesh.normal_triangles[face];
    const std::array indices{t.a, t.b, t.c};
    const std::array shading{n.a, n.b, n.c};
    const auto& a = mesh.surface[t.a].uv[0];
    const auto& b = mesh.surface[t.b].uv[0];
    const auto& c = mesh.surface[t.c].uv[0];
    const double u1 = b[0] - a[0], v1 = b[1] - a[1];
    const double u2 = c[0] - a[0], v2 = c[1] - a[1];
    const auto e1 = vector_of(mesh.vertices[t.b]) - vector_of(mesh.vertices[t.a]);
    const auto e2 = vector_of(mesh.vertices[t.c]) - vector_of(mesh.vertices[t.a]);
    const double determinant = u1 * v2 - u2 * v1;
    for (unsigned corner = 0; corner < 3; ++corner)
      normals[indices[corner]] = normals[indices[corner]] + vector_of(mesh.normals[shading[corner]]);
    if (!(std::abs(determinant) > 1e-20)) continue;
    const auto du = (e1 * v2 - e2 * v1) / determinant;
    const auto dv = (e2 * u1 - e1 * u2) / determinant;
    for (const auto index : indices) {
      along_u[index] = along_u[index] + du;
      along_v[index] = along_v[index] + dv;
    }
  }
  for (std::size_t i = 0; i < count; ++i) {
    const auto normal = unit(normals[i]);
    auto tangent = along_u[i] - normal * dot(normal, along_u[i]);
    if (length(tangent) < 1e-12) {
      // No usable UV gradient (a pole, or an unreferenced position).
      tangent = cross(std::abs(normal.x) < .9 ? Vector{1, 0, 0} : Vector{0, 1, 0}, normal);
    }
    tangent = unit(tangent);
    auto& surface = mesh.surface[i];
    surface.tangent[0] = float(tangent.x);
    surface.tangent[1] = float(tangent.y);
    surface.tangent[2] = float(tangent.z);
    surface.tangent[3] = dot(cross(normal, tangent), along_v[i]) > 0 ? -1.f : 1.f;
  }
}
}  // namespace

Builder::Builder(double extent, bool textured)
    : textured_(textured), extent_(std::max(1e-9, extent)), quantum_(std::max(1e-9, extent * 1e-8)) {}

Corner Builder::vertex(Vector position, Vector normal) {
  if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z) ||
      !std::isfinite(normal.x) || !std::isfinite(normal.y) || !std::isfinite(normal.z) || length(normal) < 1e-12)
    throw std::runtime_error("Parametric 3D surface produced an invalid position or normal");
  const std::array<std::int64_t, 3> key{std::llround(position.x / quantum_), std::llround(position.y / quantum_),
                                      std::llround(position.z / quantum_)};
  const auto [at, added] = positions_.try_emplace(key, static_cast<std::uint32_t>(points_.size()));
  if (added) {
    points_.push_back({float(position.x), float(position.y), float(position.z)});
    first_variant_.push_back(no_variant);
  }
  normal = unit(normal);
  const auto index = static_cast<std::uint32_t>(mesh_.normals.size());
  mesh_.normals.push_back({float(normal.x), float(normal.y), float(normal.z)});
  return {at->second, index};
}

Vector Builder::position(Corner corner) const { return vector_of(points_[corner.position]); }

std::uint32_t Builder::variant(const Corner& corner) {
  auto* link = &first_variant_[corner.position];
  while (*link != no_variant) {
    auto& existing = variants_[*link];
    if (existing.u == corner.u && existing.v == corner.v) return *link;
    link = &existing.next;
  }
  // push_back can move variants_, which link may point into.
  const auto index = static_cast<std::uint32_t>(variants_.size());
  *link = index;
  variants_.push_back({corner.position, no_variant, corner.u, corner.v});
  return index;
}

bool Builder::triangle(Corner a, Corner b, Corner c, bool orient_from_normals) {
  if (a.position == b.position || b.position == c.position || c.position == a.position) return false;
  const auto pa = position(a);
  const auto pb = position(b);
  const auto pc = position(c);
  const auto geometric = cross(pb - pa, pc - pa);
  if (length(geometric) < quantum_ * quantum_) return false;
  const auto normal = vector_of(mesh_.normals[a.normal]) + vector_of(mesh_.normals[b.normal]) +
                      vector_of(mesh_.normals[c.normal]);
  if (orient_from_normals && dot(geometric, normal) < 0) std::swap(b, c);
  if (mesh_.triangles.size() >= 1000000)
    throw std::runtime_error("3D shape exceeds one million triangles; reduce Surface Segments or Count");
  if (!textured_) {
    // One variant per welded position: the geometry keeps its welded topology.
    a = mapped(a, 0, 0);
    b = mapped(b, 0, 0);
    c = mapped(c, 0, 0);
  } else if (!a.mapped || !b.mapped || !c.mapped) {
    // Box projection by the face's dominant axis: one repeat over the shape's
    // largest extent, the same projection for all three corners.
    const auto frame = plane_frame(dominant_axis(geometric * (dot(geometric, normal) < 0 ? -1 : 1)));
    for (auto* corner : {&a, &b, &c}) {
      const auto point = position(*corner);
      *corner = mapped(*corner, dot(point, frame.u) / (2 * extent_) + .5,
                       dot(point, frame.v) / (2 * extent_) + .5);
    }
  }
  mesh_.triangles.push_back({variant(a), variant(b), variant(c)});
  mesh_.normal_triangles.push_back({a.normal, b.normal, c.normal});
  return true;
}

void Builder::quad(Corner a, Corner b, Corner c, Corner d) {
  const bool first = triangle(a, b, c);
  const bool second = triangle(a, c, d);
  // With one triangle dropped (a pole), (a, c) is a real edge of the remaining one.
  if (first && second) hide_edge(a, c);
}

void Builder::polygon(std::span<const Corner> corners) {
  bool previous = false;
  for (std::size_t i = 1; i + 1 < corners.size(); ++i) {
    const bool added = triangle(corners[0], corners[i], corners[i + 1]);
    if (added && previous) hide_edge(corners[0], corners[i]);
    previous = added;
  }
}

void Builder::hide_edge(Corner a, Corner b) {
  hidden_.insert(std::minmax(a.position, b.position));
}

Corner Builder::with_normal(Corner corner, Vector normal) {
  normal = unit(normal);
  corner.normal = static_cast<std::uint32_t>(mesh_.normals.size());
  mesh_.normals.push_back({float(normal.x), float(normal.y), float(normal.z)});
  return corner;
}

void Builder::map_face(std::span<Corner> corners, Vector normal) const {
  if (corners.empty()) return;
  const auto frame = plane_frame(normal);
  double low_u = std::numeric_limits<double>::max(), high_u = -low_u;
  double low_v = low_u, high_v = high_u;
  for (const auto& corner : corners) {
    const auto point = position(corner);
    low_u = std::min(low_u, dot(point, frame.u));
    high_u = std::max(high_u, dot(point, frame.u));
    low_v = std::min(low_v, dot(point, frame.v));
    high_v = std::max(high_v, dot(point, frame.v));
  }
  const double width = high_u - low_u, height = high_v - low_v;
  const auto repeats = uv_repeats(width, height);
  for (auto& corner : corners) {
    const auto point = position(corner);
    corner = mapped(corner, (dot(point, frame.u) - low_u) / std::max(width, 1e-12) * repeats[0],
                    (dot(point, frame.v) - low_v) / std::max(height, 1e-12) * repeats[1]);
  }
}

Mesh Builder::finish() {
  if (mesh_.triangles.empty()) throw std::runtime_error("Parametric 3D shape has no surface");
  // A builder that drew polygons knows them: its unmarked edges are real ones. A builder of
  // plain triangles leaves the diagonals to mesh_wire_edges.hpp.
  if (!hidden_.empty()) mesh_.hidden_edges.assign(mesh_.triangles.size(), 0);
  for (std::size_t face = 0; face < mesh_.hidden_edges.size(); ++face) {
    const auto t = mesh_.triangles[face];
    const std::array points{variants_[t.a].point, variants_[t.b].point, variants_[t.c].point};
    for (unsigned edge = 0; edge < 3; ++edge) {
      if (hidden_.contains(std::minmax(points[edge], points[(edge + 1) % 3]))) {
        mesh_.hidden_edges[face] |= std::uint8_t(1u << edge);
      }
    }
  }
  if (!textured_) {
    for (auto& t : mesh_.triangles) {
      t = {variants_[t.a].point, variants_[t.b].point, variants_[t.c].point};
    }
    mesh_.vertices = std::move(points_);
    return std::move(mesh_);
  }
  // The first variant of every welded position keeps that position's index;
  // texture seams append copies after them.
  std::vector<std::uint32_t> remap(variants_.size());
  mesh_.vertices = std::move(points_);
  mesh_.surface.assign(mesh_.vertices.size(), SurfaceVertex{});
  for (std::uint32_t k = 0; k < variants_.size(); ++k) {
    const auto& entry = variants_[k];
    auto index = entry.point;
    if (first_variant_[entry.point] != k) {
      index = static_cast<std::uint32_t>(mesh_.vertices.size());
      const auto copy = mesh_.vertices[entry.point];
      mesh_.vertices.push_back(copy);
      mesh_.surface.emplace_back();
    }
    remap[k] = index;
    auto& surface = mesh_.surface[index];
    // UV set 1 repeats set 0, so a texture assigned to either set lands sensibly.
    for (auto& set : surface.uv) {
      set[0] = entry.u;
      set[1] = entry.v;
    }
  }
  for (auto& t : mesh_.triangles) t = {remap[t.a], remap[t.b], remap[t.c]};
  surface_tangents(mesh_);
  return std::move(mesh_);
}

std::vector<ProfilePoint> rounded_profile(std::span<const Point2> polygon, double radius,
    unsigned segments, core::Parametric3DEdge mode, bool preserve_axis) {
  std::vector<ProfilePoint> result;
  for (std::size_t i = 0; i < polygon.size(); ++i) {
    const auto a = polygon[(i + polygon.size() - 1) % polygon.size()];
    const auto b = polygon[i];
    const auto c = polygon[(i + 1) % polygon.size()];
    const Vector incoming{b.x - a.x, b.y - a.y, 0};
    const Vector outgoing{c.x - b.x, c.y - b.y, 0};
    const auto in = unit(incoming), out = unit(outgoing);
    const double turn = std::atan2(cross(in, out).z, dot(in, out));
    const double tangent = std::abs(std::tan(turn / 2));
    const double trim = std::min({radius * tangent, length(incoming) * .49, length(outgoing) * .49});
    const Vector before{in.y, -in.x, 0}, after{out.y, -out.x, 0};
    if (mode == core::Parametric3DEdge::none || trim <= 1e-9 || tangent < 1e-9 ||
        (preserve_axis && b.x <= 1e-9)) {
      result.push_back({b.x, b.y, before.x, before.y});
      result.push_back({b.x, b.y, after.x, after.y});
      continue;
    }
    const Vector start = Vector{b.x, b.y, 0} - in * trim;
    const Vector end = Vector{b.x, b.y, 0} + out * trim;
    if (mode == core::Parametric3DEdge::bevel) {
      const auto normal = unit(before + after);
      result.push_back({start.x, start.y, before.x, before.y});
      result.push_back({start.x, start.y, normal.x, normal.y});
      result.push_back({end.x, end.y, normal.x, normal.y});
      result.push_back({end.x, end.y, after.x, after.y});
      continue;
    }
    const double actual = trim / tangent;
    const double sign = turn > 0 ? 1 : -1;
    const auto center = start - before * (sign * actual);
    for (unsigned j = 0; j <= segments; ++j) {
      const auto normal = rotate(before, {0, 0, 1}, turn * double(j) / segments);
      const auto point = center + normal * (sign * actual);
      result.push_back({point.x, point.y, normal.x, normal.y});
    }
  }
  return result;
}

namespace {
double area(Point2 a, Point2 b, Point2 c) {
  return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

// Ear clipping is confined to one bounded meridian cap, never the full mesh.
void cap(Builder& builder, std::span<const ProfilePoint> profile, double angle,
         Vector scale, Vector offset, bool axis_z, bool end) {
  std::vector<Point2> points;
  std::vector<Corner> corners;
  const double cosine = std::cos(angle), sine = std::sin(angle);
  auto normal = Vector{-sine / scale.x, 0, cosine / scale.z} * (end ? 1 : -1);
  if (axis_z) normal = {normal.x, normal.z, -normal.y};
  for (const auto& p : profile) {
    if (!points.empty() && std::hypot(points.back().x - p.radius, points.back().y - p.height) < 1e-9) continue;
    points.push_back({p.radius, p.height});
    Vector position{p.radius * cosine * scale.x, p.height * scale.y, p.radius * sine * scale.z};
    if (axis_z) position = {position.x, position.z, -position.y};
    corners.push_back(builder.vertex(position + offset, normal));
  }
  if (points.size() < 3) return;
  builder.map_face(corners, normal);
  std::vector<std::size_t> order;
  for (std::size_t i = 0; i < points.size(); ++i) order.push_back(i);
  while (order.size() > 2) {
    bool clipped = false;
    for (std::size_t i = 0; i < order.size(); ++i) {
      const auto a = order[(i + order.size() - 1) % order.size()];
      const auto b = order[i], c = order[(i + 1) % order.size()];
      if (area(points[a], points[b], points[c]) <= 1e-10) continue;
      bool inside = false;
      for (const auto other : order) {
        if (other == a || other == b || other == c) continue;
        if (area(points[a], points[b], points[other]) > 1e-10 &&
            area(points[b], points[c], points[other]) > 1e-10 &&
            area(points[c], points[a], points[other]) > 1e-10) { inside = true; break; }
      }
      if (inside) continue;
      // Each ear but the last cuts the cap along a diagonal (a, c): one planar polygon.
      if (builder.triangle(corners[a], corners[b], corners[c]) && order.size() > 3) {
        builder.hide_edge(corners[a], corners[c]);
      }
      order.erase(order.begin() + static_cast<std::ptrdiff_t>(i));
      clipped = true;
      break;
    }
    if (!clipped) break; // Remaining collinear points enclose no area.
  }
}
}  // namespace

void revolve(Builder& builder, std::span<const ProfilePoint> profile, unsigned segments,
    double start, double sweep, Vector scale, Vector offset, bool axis_z) {
  const bool closed = sweep >= 360;
  const unsigned count = std::max(3u, unsigned(std::ceil(segments * sweep / 360)));
  const unsigned columns = closed ? count : count + 1;
  const double radians = std::numbers::pi / 180;
  std::vector<Corner> grid;
  grid.reserve(profile.size() * columns);
  for (const auto& p : profile) {
    for (unsigned i = 0; i < columns; ++i) {
      const double angle = (start + sweep * i / count) * radians;
      const double cosine = std::cos(angle), sine = std::sin(angle);
      Vector point{p.radius * cosine * scale.x, p.height * scale.y, p.radius * sine * scale.z};
      Vector normal{p.normal_radius * cosine / scale.x, p.normal_height / scale.y,
                    p.normal_radius * sine / scale.z};
      if (axis_z) {
        point = {point.x, point.z, -point.y};
        normal = {normal.x, normal.z, -normal.y};
      }
      grid.push_back(builder.vertex(point + offset, normal));
    }
  }
  // Texture coordinates: U around the axis, V down the profile's side
  // segments; flat segments across the axis are planar caps.
  const auto flat = [&](std::size_t j) {
    const auto& a = profile[j];
    const auto& b = profile[(j + 1) % profile.size()];
    return std::abs(a.normal_radius) < 1e-9 && std::abs(b.normal_radius) < 1e-9 &&
           std::abs(a.height - b.height) <= 1e-9 * std::max(1., std::abs(a.height));
  };
  const double radial_scale = (scale.x + scale.z) / 2;
  std::vector<double> side_v{0};
  for (std::size_t j = 0; j < profile.size(); ++j) {
    const auto& a = profile[j];
    const auto& b = profile[(j + 1) % profile.size()];
    const bool counted = !flat(j) && (a.radius > 1e-9 || b.radius > 1e-9);
    const double span = counted
        ? std::hypot((b.radius - a.radius) * radial_scale, (b.height - a.height) * scale.y) : 0;
    side_v.push_back(side_v.back() + span);
  }
  const double side_length = side_v.back();
  // Revolved shapes wrap one image exactly once around and once along the profile, so a
  // world map or label image lands as authored; the material tag's scale tiles it.
  const std::array<double, 2> repeats{1, 1};
  const auto column_u = [&](unsigned i) { return repeats[0] * double(i) / count; };
  const auto profile_v = [&](std::size_t j) {
    return side_length > 0 ? repeats[1] * side_v[j] / side_length : 0.;
  };
  for (std::size_t j = 0; j < profile.size(); ++j) {
    const auto next = (j + 1) % profile.size();
    const bool cap_segment = flat(j);
    const double cap_radius = std::max({profile[j].radius, profile[next].radius, 1e-12}) *
                              std::max(scale.x, scale.z);
    const auto frame = plane_frame({0, profile[j].normal_height, 0});
    const auto corner = [&](std::size_t row, unsigned i, std::size_t v_index) {
      const auto& point = profile[row];
      if (!cap_segment) {
        return mapped(grid[row * columns + i % columns], column_u(i), profile_v(v_index));
      }
      // Planar cap: the revolve's own (pre-axis-swap) plane, 0..1 over its diameter.
      const double angle = (start + sweep * i / count) * radians;
      const Vector local{point.radius * std::cos(angle) * scale.x, 0, point.radius * std::sin(angle) * scale.z};
      return mapped(grid[row * columns + i % columns], dot(local, frame.u) / (2 * cap_radius) + .5,
                    dot(local, frame.v) / (2 * cap_radius) + .5);
    };
    for (unsigned i = 0; i < count; ++i) {
      builder.quad(corner(j, i, j), corner(j, i + 1, j),
                   corner(next, i + 1, j + 1), corner(next, i, j + 1));
    }
  }
  if (!closed) {
    cap(builder, profile, start * radians, scale, offset, axis_z, false);
    cap(builder, profile, (start + sweep) * radians, scale, offset, axis_z, true);
  }
}

void append(Builder& builder, const Mesh& mesh, const std::function<Vector(Vector)>& position,
            const std::function<Vector(Vector, Vector)>& normal) {
  for (std::size_t i = 0; i < mesh.triangles.size(); ++i) {
    const auto t = mesh.triangles[i];
    const auto n = mesh.normal_triangles.empty() ? t : mesh.normal_triangles[i];
    const std::array indices{t.a, t.b, t.c}, normals{n.a, n.b, n.c};
    std::array<Corner, 3> face;
    for (unsigned k = 0; k < 3; ++k) {
      const auto p = mesh.vertices[indices[k]], v = mesh.normals[normals[k]];
      const Vector point{p.x, p.y, p.z};
      face[k] = builder.vertex(position(point), normal(point, {v.x, v.y, v.z}));
    }
    builder.triangle(face[0], face[1], face[2]);
    const auto hidden = mesh.hidden_edges.size() == mesh.triangles.size() ? mesh.hidden_edges[i] : 0u;
    for (unsigned edge = 0; edge < 3; ++edge) {
      if (hidden & (1u << edge)) builder.hide_edge(face[edge], face[(edge + 1) % 3]);
    }
  }
}

}  // namespace vecto::solid::parametric
