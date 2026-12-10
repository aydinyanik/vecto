#include "coordinate_space_mesh.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/pattern_grid.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto::core {
namespace {
constexpr std::size_t triangle_budget = 2 * 1024 * 1024;
struct Face { std::array<CoordinateMeshVertex, 3> vertices; double depth{}; };
struct Piece { std::vector<Point> polygon; Point center; std::uint32_t id{}; double area{}; };
double area_and_center(Piece& p) {
  double area{}, x{}, y{};
  for (std::size_t i = 0; i < p.polygon.size(); ++i) {
    const auto a = p.polygon[i], b = p.polygon[(i + 1) % p.polygon.size()];
    const double cross = a.x * b.y - b.x * a.y;
    area += cross; x += (a.x + b.x) * cross; y += (a.y + b.y) * cross;
  }
  if (std::abs(area) > 1e-12) p.center = {x / (3 * area), y / (3 * area)};
  p.area = std::abs(area) * .5;
  return p.area;
}
std::vector<Piece> pieces(const CoordinateSpaceSettings& s, Rect b, CoordinatePixelGrid pixels) {
  std::vector<Piece> result;
  if (s.pattern == CoordinatePattern::squares || s.pattern == CoordinatePattern::original_pixels) {
    const bool original = s.pattern == CoordinatePattern::original_pixels;
    if (original && (!pixels.columns || !pixels.rows))
      throw std::runtime_error("Original Pixels needs a single raster image source");
    if (original) b = pixels.bounds;
    const double columns = original ? pixels.columns : std::ceil(b.width / s.size);
    const double rows = original ? pixels.rows : std::ceil(b.height / s.size);
    if (columns * rows > triangle_budget / 2)
      throw std::runtime_error("Coordinate Space exceeds the 1,048,576-piece budget; increase Size or use Stretch Artwork");
    const double dx = original ? b.width / columns : s.size, dy = original ? b.height / rows : s.size;
    result.reserve(static_cast<std::size_t>(columns * rows));
    for (std::uint32_t y = 0; y < rows; ++y) for (std::uint32_t x = 0; x < columns; ++x) {
      const double x0 = b.x + x * dx, y0 = b.y + y * dy;
      const double x1 = std::min(x0 + dx, b.x + b.width), y1 = std::min(y0 + dy, b.y + b.height);
      result.push_back({{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}},
          {(x0 + x1) * .5, (y0 + y1) * .5}, static_cast<std::uint32_t>(result.size()), (x1-x0)*(y1-y0)});
    }
    return result;
  }
  // Reuse the application's authored Pattern Grid tessellations and stable IDs.
  PrimitiveIntent grid;
  grid.kind = PrimitiveKind::pattern_grid; grid.width = b.width; grid.height = b.height;
  grid.pattern_grid.size = s.size; grid.pattern_grid.output = PatternGridOutput::cells;
  grid.pattern_grid.mode = s.pattern == CoordinatePattern::triangles ? PatternGridMode::triangular :
      s.pattern == CoordinatePattern::diamonds ? PatternGridMode::diamond : PatternGridMode::hexagonal;
  std::vector<PatternGridCell> members;
  const auto path = make_pattern_grid_path(grid, &members);
  double covered{};
  for (const auto& member : members) {
    Piece p; p.id = member.id;
    for (auto i = member.first; i < member.end; ++i) {
      const auto& element = path.elements[i];
      if (element.verb == PathVerb::close) break;
      p.polygon.push_back({element.points[0].x + b.x + b.width * .5, element.points[0].y + b.y + b.height * .5});
    }
    if (p.polygon.size() >= 3) { covered += area_and_center(p); result.push_back(std::move(p)); }
  }
  if (covered < b.width * b.height * (1 - 1e-6))
    throw std::runtime_error("Coordinate Space pattern exceeds the Pattern Grid budget; increase Size");
  return result;
}
} // namespace

EvaluatedCoordinateSpace make_coordinate_mesh(const CoordinateSpaceSettings& settings,
    const CoordinateMapContext& context, EvaluationQuality quality, CoordinatePixelGrid pixels,
    const CoordinateSettingsSampler& sample, std::optional<std::string>& warning) {
  EvaluatedCoordinateSpace mesh;
  const auto b = context.frame;
  mesh.input_bounds = b; mesh.origin = {b.x + b.width * .5, b.y + b.height * .5};
  if (b.empty() || (!sample && (settings.progress <= 0 || settings.influence <= 0))) return mesh;
  if (settings.space == CoordinateSpace::path && context.guide.empty()) {
    warning = "Coordinate Space: choose a non-empty Path / Curve source"; return mesh;
  }
  std::vector<Face> faces;
  double left = b.x, top = b.y, right = b.x + b.width, bottom = b.y + b.height;
  bool changed{};
  const auto vertex = [&](Point original, CoordinateMappedPoint mapped, Point texture) {
    left = std::min(left, mapped.position.x); right = std::max(right, mapped.position.x);
    top = std::min(top, mapped.position.y); bottom = std::max(bottom, mapped.position.y);
    changed = changed || std::hypot(mapped.position.x-original.x, mapped.position.y-original.y) > 1e-9 || texture != original;
    return CoordinateMeshVertex{float(mapped.position.x - mesh.origin.x), float(mapped.position.y - mesh.origin.y),
        float(texture.x - mesh.origin.x), float(texture.y - mesh.origin.y)};
  };
  const auto append = [&](std::array<CoordinateMeshVertex, 3> vertices, double depth) {
    if (faces.size() >= triangle_budget) throw std::runtime_error("Coordinate Space exceeds the mesh triangle budget");
    faces.push_back({vertices, depth});
  };
  try {
    if (settings.artwork == CoordinateArtwork::stretch) {
      const int edge = quality == EvaluationQuality::interactive ? 48 : quality == EvaluationQuality::preview ? 128 : 256;
      const int columns = std::max(8, int(std::ceil(edge * b.width / std::max(b.width, b.height))));
      const int rows = std::max(8, int(std::ceil(edge * b.height / std::max(b.width, b.height))));
      struct Sample { CoordinateMeshVertex vertex; double depth; };
      std::vector<Sample> grid;
      grid.reserve(std::size_t(columns+1) * (rows+1)); faces.reserve(std::size_t(columns)*rows*2);
      for (int y = 0; y <= rows; ++y) for (int x = 0; x <= columns; ++x) {
        const Point original{b.x + b.width * x / columns, b.y + b.height * y / rows};
        const auto s = sample ? sample(original, 0, 0, 1) : settings;
        const auto mapped = map_coordinate_space(original, s, context);
        grid.push_back({vertex(original, mapped, original), mapped.depth});
      }
      for (int y = 0; y < rows; ++y) for (int x = 0; x < columns; ++x) {
        const auto a = grid[std::size_t(y)*(columns+1)+x], d = grid[std::size_t(y+1)*(columns+1)+x];
        const auto c = grid[std::size_t(y+1)*(columns+1)+x+1], e = grid[std::size_t(y)*(columns+1)+x+1];
        append({a.vertex, e.vertex, c.vertex}, (a.depth+e.depth+c.depth)/3);
        append({a.vertex, c.vertex, d.vertex}, (a.depth+c.depth+d.depth)/3);
      }
    } else {
      const auto cells = pieces(settings, b, pixels);
      mesh.piece_count = static_cast<std::uint32_t>(cells.size());
      faces.reserve(std::min(triangle_budget, cells.size()*4));
      for (std::uint32_t index = 0; index < cells.size(); ++index) {
        const auto& cell = cells[index];
        const auto s = sample ? sample(cell.center, cell.id, index, mesh.piece_count) : settings;
        const auto center = map_coordinate_space(cell.center, s, context);
        const double epsilon = std::max(1e-6, std::min(b.width, b.height)*1e-5);
        const auto mx = map_coordinate_space({cell.center.x+epsilon, cell.center.y}, s, context).position;
        const auto my = map_coordinate_space({cell.center.x, cell.center.y+epsilon}, s, context).position;
        double a=(mx.x-center.position.x)/epsilon, c=(my.x-center.position.x)/epsilon;
        double d=(my.y-center.position.y)/epsilon, e=(mx.y-center.position.y)/epsilon;
        const double angle=std::atan2(e,a), cosine=std::cos(angle), sine=std::sin(angle);
        if (s.keep_shape) { a=s.follow_rotation?cosine:1; e=s.follow_rotation?sine:0; c=-e; d=a; }
        else if (!s.follow_rotation) {
          const double na=cosine*a+sine*e, nc=cosine*c+sine*d;
          e=-sine*a+cosine*e; d=-sine*c+cosine*d; a=na; c=nc;
        }
        const double amount=s.progress*s.influence;
        const double gap=std::max(0.,1-s.spacing*amount/std::max(1e-9,std::sqrt(cell.area)));
        std::vector<CoordinateMeshVertex> vertices; vertices.reserve(cell.polygon.size());
        for (const auto original : cell.polygon) {
          const double x=(original.x-cell.center.x)*gap, y=(original.y-cell.center.y)*gap;
          Point texture=original;
          if (s.content==CoordinateContent::sampled_color)
            texture={std::lerp(original.x,cell.center.x,amount),std::lerp(original.y,cell.center.y,amount)};
          const Point output{center.position.x+a*x+c*y,center.position.y+e*x+d*y};
          vertices.push_back(vertex(original,{output,center.depth},texture));
        }
        for (std::size_t i=1;i+1<vertices.size();++i) append({vertices[0],vertices[i],vertices[i+1]},center.depth);
      }
    }
    if (!changed) return mesh; // Identity is the actual input, including its exact alpha.
    if (settings.space >= CoordinateSpace::spherical)
      std::stable_sort(faces.begin(),faces.end(),[](const auto& a,const auto& b) {return a.depth<b.depth;});
    auto& vertices = mesh.vertices.edit();
    vertices.reserve(faces.size()*3);
    for (const auto& face:faces) vertices.insert(vertices.end(),face.vertices.begin(),face.vertices.end());
    mesh.output_bounds={left,top,right-left,bottom-top};
  } catch (const std::runtime_error& error) {
    warning=error.what(); mesh.vertices.clear(); mesh.output_bounds={}; mesh.piece_count=0;
  }
  return mesh;
}
} // namespace vecto::core
