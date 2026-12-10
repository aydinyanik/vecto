std::optional<Point> material_mesh_point(const MaterialParameterMesh& mesh, Point point, bool inverse) noexcept {
  if (!mesh.coverage_valid || (inverse && mesh.folded) || mesh.indices.size() % 3U != 0U) return {};
  const auto cross = [](Point a, Point b) { return a.x * b.y - a.y * b.x; };
  const auto difference = [](Point a, Point b) { return Point{a.x - b.x, a.y - b.y}; };
  for (std::size_t i = 0; i < mesh.indices.size(); i += 3U) {
    const auto ai = mesh.indices[i], bi = mesh.indices[i + 1U], ci = mesh.indices[i + 2U];
    if (ai >= mesh.vertices.size() || bi >= mesh.vertices.size() || ci >= mesh.vertices.size()) return {};
    const auto& a = mesh.vertices[ai]; const auto& b = mesh.vertices[bi]; const auto& c = mesh.vertices[ci];
    const auto source = [inverse](const auto& vertex) { return inverse ? vertex.position : vertex.rest_position; };
    const Point ab = difference(source(b), source(a)), ac = difference(source(c), source(a));
    const double determinant = cross(ab, ac);
    if (std::abs(determinant) <= 1.0e-14 * std::max(1.0, std::hypot(ab.x, ab.y) * std::hypot(ac.x, ac.y))) continue;
    const Point ap = difference(point, source(a));
    const double v = cross(ap, ac) / determinant, w = cross(ab, ap) / determinant, u = 1.0 - v - w;
    if (std::min({u, v, w}) < -1.0e-9) continue;
    const auto target = [inverse](const auto& vertex) { return inverse ? vertex.rest_position : vertex.position; };
    const auto x = target(a), y = target(b), z = target(c);
    return Point{u * x.x + v * y.x + w * z.x, u * x.y + v * y.y + w * z.y};
  }
  return {};
}
