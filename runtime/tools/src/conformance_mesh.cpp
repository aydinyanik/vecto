// GAME-010: the optional mesh members of a conformance reference.

#include "conformance_mesh.hpp"

#include "vecto_runtime_tools/number_text.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <system_error>

namespace vecto_runtime::tools::mesh_reference {

namespace {

std::string where(const json::Value& value) {
  return "line " + std::to_string(value.line) + ", column " + std::to_string(value.column);
}

std::string quoted(std::string_view text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') {
      out += '\\';
    }
    out += c;
  }
  return out + "\"";
}

std::string number_text(double value) {
  if (value == 0) {
    return "0";
  }
  char buffer[32];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

bool number_of(const json::Value& value, double& out, std::string& error) {
  if (value.type != json::Type::number) {
    error = where(value) + ": a number is expected";
    return false;
  }
  const char* begin = value.text.data();
  const char* end = begin + value.text.size();
  const auto result = parse_decimal(begin, end, out);
  if (result.ec != std::errc() || result.ptr != end) {
    error = where(value) + ": the number is out of range";
    return false;
  }
  return true;
}

}  // namespace

bool read_mesh_slots(const json::Value* value, std::vector<std::string>& out, std::string& error) {
  if (value == nullptr) {
    return true;
  }
  if (value->type != json::Type::array) {
    error = where(*value) + ": \"mesh_slots\" must be an array of ids";
    return false;
  }
  for (const auto& item : value->items) {
    if (item.type != json::Type::string) {
      error = where(item) + ": an id string is expected";
      return false;
    }
    out.push_back(item.text);
  }
  return true;
}

bool read_vertices(const json::Value* value, ReferencePose& pose, std::string& error) {
  if (value == nullptr) {
    return true;
  }
  if (value->type != json::Type::array) {
    error = where(*value) + ": \"vertices\" must be an array";
    return false;
  }
  for (const auto& item : value->items) {
    if (item.type == json::Type::null) {
      pose.vertices.emplace_back();
      continue;
    }
    if (item.type != json::Type::array || item.items.empty() || item.items.size() % 2 != 0) {
      error = where(item) + ": a vertex row holds x and y of each vertex";
      return false;
    }
    std::vector<double> row(item.items.size());
    for (std::size_t index = 0; index < row.size(); ++index) {
      if (!number_of(item.items[index], row[index], error)) {
        return false;
      }
    }
    pose.vertices.emplace_back(std::move(row));
  }
  return true;
}

std::string mesh_slots_text(const Reference& reference) {
  if (reference.mesh_slots.empty()) {
    return {};
  }
  std::string out = "  \"mesh_slots\": [";
  for (std::size_t index = 0; index < reference.mesh_slots.size(); ++index) {
    out += (index > 0 ? ", " : "") + quoted(reference.mesh_slots[index]);
  }
  return out + "],\n";
}

std::string vertices_text(const Reference& reference, const ReferencePose& pose) {
  if (reference.mesh_slots.empty()) {
    return {};
  }
  std::string out = ",\n     \"vertices\": [";
  for (std::size_t row = 0; row < pose.vertices.size(); ++row) {
    out += row > 0 ? ", " : "";
    if (!pose.vertices[row]) {
      out += "null";
      continue;
    }
    out += "[";
    const std::vector<double>& values = *pose.vertices[row];
    for (std::size_t index = 0; index < values.size(); ++index) {
      out += (index > 0 ? ", " : "") + number_text(values[index]);
    }
    out += "]";
  }
  return out + "]";
}

double vertices_extent(const ReferencePose& pose) {
  double extent = 0;
  for (const auto& row : pose.vertices) {
    if (row) {
      for (const double value : *row) {
        extent = std::max(extent, std::abs(value));
      }
    }
  }
  return extent;
}

namespace {

bool read_contours(const json::Value& value, Contours& out, std::string& error) {
  if (value.type != json::Type::array) {
    error = where(value) + ": an outline is an array of contours";
    return false;
  }
  for (const auto& contour : value.items) {
    if (contour.type != json::Type::array || contour.items.size() < 4 || contour.items.size() % 2 != 0) {
      error = where(contour) + ": a contour holds x and y of at least two points";
      return false;
    }
    std::vector<double> row(contour.items.size());
    for (std::size_t index = 0; index < row.size(); ++index) {
      if (!number_of(contour.items[index], row[index], error)) {
        return false;
      }
    }
    out.push_back(std::move(row));
  }
  return true;
}

std::string contours_text(const Contours& contours) {
  std::string out = "[";
  for (std::size_t contour = 0; contour < contours.size(); ++contour) {
    out += contour > 0 ? ", [" : "[";
    for (std::size_t index = 0; index < contours[contour].size(); ++index) {
      out += (index > 0 ? ", " : "") + number_text(contours[contour][index]);
    }
    out += "]";
  }
  return out + "]";
}

struct Planar {
  double x;
  double y;
};

// Distance from `point` to the closed polylines of `contours`.
double distance_to(const Planar& point, const std::vector<std::vector<Planar>>& contours) {
  double best = std::numeric_limits<double>::infinity();
  for (const auto& contour : contours) {
    for (std::size_t index = 0; index < contour.size(); ++index) {
      const Planar& a = contour[index];
      const Planar& b = contour[(index + 1) % contour.size()];
      const double dx = b.x - a.x;
      const double dy = b.y - a.y;
      const double length = dx * dx + dy * dy;
      double t = length > 0 ? ((point.x - a.x) * dx + (point.y - a.y) * dy) / length : 0.0;
      t = std::clamp(t, 0.0, 1.0);
      best = std::min(best, std::hypot(point.x - (a.x + dx * t), point.y - (a.y + dy * t)));
    }
  }
  return best;
}

}  // namespace

bool read_mesh_outlines(const json::Value* value, std::vector<Contours>& out, std::string& error) {
  if (value == nullptr) {
    return true;
  }
  if (value->type != json::Type::array) {
    error = where(*value) + ": \"mesh_outlines\" must be an array";
    return false;
  }
  for (const auto& item : value->items) {
    Contours contours;
    if (!read_contours(item, contours, error)) {
      return false;
    }
    out.push_back(std::move(contours));
  }
  return true;
}

bool read_outlines(const json::Value* value, ReferencePose& pose, std::string& error) {
  if (value == nullptr) {
    return true;
  }
  if (value->type != json::Type::array) {
    error = where(*value) + ": \"outlines\" must be an array";
    return false;
  }
  for (const auto& item : value->items) {
    if (item.type == json::Type::null) {
      pose.outlines.emplace_back();
      continue;
    }
    Contours contours;
    if (!read_contours(item, contours, error)) {
      return false;
    }
    pose.outlines.emplace_back(std::move(contours));
  }
  return true;
}

std::string mesh_outlines_text(const Reference& reference) {
  if (reference.mesh_outlines.empty()) {
    return {};
  }
  std::string out = "  \"mesh_outlines\": [";
  for (std::size_t index = 0; index < reference.mesh_outlines.size(); ++index) {
    out += (index > 0 ? ", " : "") + contours_text(reference.mesh_outlines[index]);
  }
  return out + "],\n";
}

std::string outlines_text(const Reference& reference, const ReferencePose& pose) {
  if (reference.mesh_outlines.empty()) {
    return {};
  }
  std::string out = ",\n     \"outlines\": [";
  for (std::size_t row = 0; row < pose.outlines.size(); ++row) {
    out += row > 0 ? ", " : "";
    out += pose.outlines[row] ? contours_text(*pose.outlines[row]) : std::string("null");
  }
  return out + "]";
}

double outline_difference(const Character& character, const MeshRecord& mesh, std::span<const Vertex> posed,
                          const Contours& rest, const Contours& drawn) {
  // The game's outline: each rest point through the rest triangle holding it.
  std::vector<std::vector<Planar>> game;
  for (const auto& contour : rest) {
    std::vector<Planar> points;
    for (std::size_t index = 0; index + 1 < contour.size(); index += 2) {
      const double x = contour[index];
      const double y = contour[index + 1];
      // GAME-013C: a point on the mesh border can round to just outside every triangle (the
      // vertices are 32-bit floats). It is then mapped through its nearest triangle with clamped
      // barycentrics instead of being dropped, which left gaps in the game's outline.
      bool placed = false;
      double nearest_inside = -std::numeric_limits<double>::infinity();
      std::uint32_t nearest = 0;
      std::array<double, 3> nearest_weights{};
      for (std::uint32_t triangle = 0; triangle < mesh.triangle_count; ++triangle) {
        const MeshTriangleRecord record = character.mesh_triangle(mesh.first_triangle + triangle);
        const MeshVertexRecord a = character.mesh_vertex(mesh.first_vertex + record.a);
        const MeshVertexRecord b = character.mesh_vertex(mesh.first_vertex + record.b);
        const MeshVertexRecord c = character.mesh_vertex(mesh.first_vertex + record.c);
        const double det = (static_cast<double>(b.y) - c.y) * (static_cast<double>(a.x) - c.x) +
                           (static_cast<double>(c.x) - b.x) * (static_cast<double>(a.y) - c.y);
        if (std::abs(det) < 1e-12) {
          continue;
        }
        const double l0 = ((static_cast<double>(b.y) - c.y) * (x - c.x) + (static_cast<double>(c.x) - b.x) * (y - c.y)) / det;
        const double l1 = ((static_cast<double>(c.y) - a.y) * (x - c.x) + (static_cast<double>(a.x) - c.x) * (y - c.y)) / det;
        const double l2 = 1.0 - l0 - l1;
        if (l0 < -1e-9 || l1 < -1e-9 || l2 < -1e-9) {
          const double inside = std::min({l0, l1, l2});
          if (inside > nearest_inside) {
            nearest_inside = inside;
            nearest = triangle;
            nearest_weights = {std::max(l0, 0.0), std::max(l1, 0.0), std::max(l2, 0.0)};
          }
          continue;
        }
        const Vertex& pa = posed[record.a];
        const Vertex& pb = posed[record.b];
        const Vertex& pc = posed[record.c];
        points.push_back({l0 * pa.x + l1 * pb.x + l2 * pc.x, l0 * pa.y + l1 * pb.y + l2 * pc.y});
        placed = true;
        break;
      }
      if (!placed && std::isfinite(nearest_inside)) {
        const MeshTriangleRecord record = character.mesh_triangle(mesh.first_triangle + nearest);
        const double total = nearest_weights[0] + nearest_weights[1] + nearest_weights[2];
        const double l0 = nearest_weights[0] / total;
        const double l1 = nearest_weights[1] / total;
        const double l2 = nearest_weights[2] / total;
        const Vertex& pa = posed[record.a];
        const Vertex& pb = posed[record.b];
        const Vertex& pc = posed[record.c];
        points.push_back({l0 * pa.x + l1 * pb.x + l2 * pc.x, l0 * pa.y + l1 * pb.y + l2 * pc.y});
      }
    }
    if (points.size() >= 2) {
      game.push_back(std::move(points));
    }
  }
  std::vector<std::vector<Planar>> vecto;
  for (const auto& contour : drawn) {
    std::vector<Planar> points;
    for (std::size_t index = 0; index + 1 < contour.size(); index += 2) {
      points.push_back({contour[index], contour[index + 1]});
    }
    vecto.push_back(std::move(points));
  }
  if (game.empty() || vecto.empty()) {
    return std::numeric_limits<double>::infinity();
  }
  double largest = 0;
  for (const auto& contour : game) {
    for (const Planar& point : contour) {
      largest = std::max(largest, distance_to(point, vecto));
    }
  }
  for (const auto& contour : vecto) {
    for (const Planar& point : contour) {
      largest = std::max(largest, distance_to(point, game));
    }
  }
  return largest;
}

}  // namespace vecto_runtime::tools::mesh_reference
