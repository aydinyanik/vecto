#include "dimension_evaluation.hpp"
#include "object_constraint_kinds.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/point_identity.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include <unordered_map>

namespace vecto::core {
namespace {
Point add(Point p, Point d, double scale) { return {p.x + d.x * scale, p.y + d.y * scale}; }
// Attach's point-selection and pin paths share this exact pose mapping. The
// references retain authored control identity even when coordinates animate.
std::vector<AttachmentPoint> controls(const Document& doc, const Uuid& id, const DrawItem* evaluated = nullptr) {
  if (evaluated) for (auto at = evaluated->modifier_mappings.rbegin(); at != evaluated->modifier_mappings.rend(); ++at)
    if (at->attachment_points) {
      auto result = *at->attachment_points;
      for (auto& point : result) point.position = transform_point(at->host_world, point.position);
      return result;
    }
  std::vector<AttachmentPoint> result;
  const auto world = doc.world_matrix(id);
  if (!world) return result;
  const RigBindingPose pose(doc, id);
  std::size_t ordinal{};
  const auto append = [&](const Uuid& anchor, std::uint32_t semantic, Point point) {
    ++ordinal;
    const Point mapped = evaluated ? transform_point(*world, point) : pinned_frame(pose, point, *world).point;
    result.push_back({{id, anchor, semantic}, mapped, ordinal});
  };
  if (const auto* path = doc.find_path(id)) {
    for (const auto& contour : path->contours)
      for (const auto& anchor : contour.anchors) append(anchor.id, 0, anchor.position);
  } else if (const auto* primitive = doc.find_primitive(id)) {
    for (const auto& point : primitive_semantic_points(*primitive)) append({}, point.point_id, point.position);
  }
  return result;
}
bool stable_target(const Document& doc, const Uuid& id, const DrawItem* evaluated) {
  if (evaluated && (evaluated->stale || evaluated->generated_instance)) return false;
  // A generator's hidden sources are not points of its output.
  for (std::optional<Uuid> at{id}; at; at = doc.parent_of(*at)) {
    if (const auto* g = doc.find_generate_modifier(*at); g && g->enabled) return false;
    if (const auto* b = doc.find_boolean(*at); b && b->enabled) return false;
    if (!evaluated && doc.find_bend(*at)) return false;
    if (!evaluated) if (const auto* children = doc.children_of(*at))
      for (const auto& child : *children)
        if (const auto* bend = doc.find_bend(child); bend && bend->enabled && bend->kind != DeformerKind::rig_binding)
          return false;
  }
  if (!evaluated) if (const auto* board = doc.owning_artboard(id)) for (const auto& child : board->children)
    if (const auto* bend = doc.find_bend(child); bend && bend->children.empty() && bend->enabled && bend->visibility != Visibility::off)
      return false;
  return true;
}
Uuid source_root(const Document& doc, const Uuid& source) {
  Uuid root = source;
  for (auto at = doc.parent_of(source); at; at = doc.parent_of(*at)) {
    if (doc.find_bend(*at)) root = *at;
    if (const auto* group = doc.find_group(*at); group && group->perspective) root = *at;
    if (const auto* children = doc.children_of(*at)) for (const auto& child : *children)
      if (const auto* bend = doc.find_bend(child); bend && bend->children.empty()) root = *at;
  }
  return root;
}
void polygon(CanonicalPath& path, std::initializer_list<Point> points) {
  double area = 0;
  for (auto at = points.begin(); at != points.end(); ++at) {
    const auto next = at + 1 == points.end() ? points.begin() : at + 1;
    area += at->x * next->y - next->x * at->y;
  }
  bool first = true;
  const auto append = [&](Point p) {
    path.elements.push_back({first ? PathVerb::move : PathVerb::line, {{p, {}, {}}}});
    first = false;
  };
  if (area < 0) for (auto at = points.end(); at != points.begin();) append(*--at);
  else for (const auto p : points) append(p);
  path.elements.push_back({PathVerb::close, {}});
}
void line(CanonicalPath& path, Point a, Point b, double width) {
  const double length = std::hypot(b.x - a.x, b.y - a.y);
  if (length < 1e-9) return;
  const Point normal{-(b.y - a.y) / length, (b.x - a.x) / length};
  polygon(path, {add(a, normal, -width / 2), add(b, normal, -width / 2),
                 add(b, normal, width / 2), add(a, normal, width / 2)});
}
void bounds(CanonicalPath& path) {
  std::optional<Rect> result;
  for (const auto& element : path.elements) {
    const int count = element.verb == PathVerb::close ? 0 : element.verb == PathVerb::cubic ? 3 :
        element.verb == PathVerb::quadratic ? 2 : 1;
    for (int i = 0; i < count; ++i) {
      const auto p = element.points[std::size_t(i)];
      if (!result) result = Rect{p.x, p.y, 0, 0};
      else {
        const double x = std::min(result->x, p.x), y = std::min(result->y, p.y);
        *result = {x, y, std::max(result->x + result->width, p.x) - x,
                         std::max(result->y + result->height, p.y) - y};
      }
    }
  }
  path.bounds = result.value_or(Rect{});
}
}

AttachmentGeometry attachment_geometry(std::span<const DrawItem> items) {
  return [items](const Uuid& source) -> const DrawItem* {
    const auto at = std::ranges::find_if(items, [&](const DrawItem& item) {
      return !item.generated_instance && (item.source.empty() ? item.owner : item.source) == source;
    });
    return at == items.end() ? nullptr : &*at;
  };
}
std::vector<AttachmentPoint> attachment_points(const Document& doc, const Uuid& id, const DrawItem* evaluated) {
  return stable_target(doc, id, evaluated) ? controls(doc, id, evaluated) : std::vector<AttachmentPoint>{};
}
std::optional<Point> resolve_point_attachment(const Document& doc, const PointAttachment& attachment, std::string& problem,
    const DrawItem* evaluated) {
  problem.clear();
  if (!doc.contains_node(attachment.object)) { problem = "Target deleted — pick another point"; return std::nullopt; }
  if (!stable_target(doc, attachment.object, evaluated)) {
    problem = "Target topology cannot provide a stable attached point — pick another point"; return std::nullopt;
  }
  const auto points = controls(doc, attachment.object, evaluated);
  const auto at = std::ranges::find(points, attachment, &AttachmentPoint::reference);
  if (at == points.end()) { problem = "Point is missing or its modifier has no stable point mapping — pick another point"; return std::nullopt; }
  return at->position;
}
std::string attachment_label(const Document& doc, const PointAttachment& attachment) {
  const auto points = controls(doc, attachment.object);
  const auto at = std::ranges::find(points, attachment, &AttachmentPoint::reference);
  const auto name = doc.contains_node(attachment.object) ? std::string(doc.name_of(attachment.object)) : "Missing object";
  return name + (at == points.end() ? " · Unresolved" : " · Point " + std::to_string(at->ordinal));
}
std::optional<DimensionMeasurement> measure_dimension(const Document& doc, const DimensionIntent& dimension, std::string& problem,
    const AttachmentGeometry& geometry) {
  const auto a = resolve_point_attachment(doc, dimension.start, problem, geometry ? geometry(dimension.start.object) : nullptr);
  if (!a) { problem = "Start: " + problem; return std::nullopt; }
  const auto b = resolve_point_attachment(doc, dimension.end, problem, geometry ? geometry(dimension.end.object) : nullptr);
  if (!b) { problem = "End: " + problem; return std::nullopt; }
  const auto* first_board = doc.owning_artboard(dimension.start.object);
  const auto* last_board = doc.owning_artboard(dimension.end.object);
  if (!first_board || !last_board || first_board->id != last_board->id) {
    problem = "Endpoints must belong to the same artboard"; return std::nullopt;
  }
  DimensionMeasurement result;
  result.start = *a; result.end = *b;
  const double dx = b->x - a->x, dy = b->y - a->y, length = std::hypot(dx, dy);
  result.direction = dimension.mode == DimensionMode::horizontal ? Point{1, 0} :
      dimension.mode == DimensionMode::vertical ? Point{0, 1} : length > 1e-9 ? Point{dx / length, dy / length} : Point{1, 0};
  result.normal = {-result.direction.y, result.direction.x};
  const double projection = dx * result.direction.x + dy * result.direction.y;
  result.first = add(*a, result.normal, dimension.offset);
  result.last = add(result.first, result.direction, projection);
  const auto unit = dimension.unit == DimensionUnit::artboard ? length_unit_symbol(first_board->settings.unit) :
      kDimensionUnits[std::size_t(dimension.unit)];
  result.value = unit == "pt" ? std::abs(projection) * 72. / document_pixels_per_inch :
      length_from_pixels(std::abs(projection), parse_length_unit(unit).value_or(LengthUnit::pixels));
  std::ostringstream label;
  label.imbue(std::locale::classic());
  label << std::fixed << std::setprecision(int(dimension.precision)) << result.value << ' ' << unit;
  result.label = label.str();
  return result;
}
std::shared_ptr<CanonicalPath> dimension_lines(const DimensionIntent& dimension, const DimensionMeasurement& m) {
  auto path = std::make_shared<CanonicalPath>();
  const double half_width = dimension.line_width / 2;
  const double overrun = (half_width + 4) * (dimension.offset < 0 ? -1 : 1);
  line(*path, m.start, add(m.first, m.normal, overrun), dimension.line_width);
  line(*path, m.end, add(m.last, m.normal, overrun), dimension.line_width);
  const double sign = (m.last.x - m.first.x) * m.direction.x + (m.last.y - m.first.y) * m.direction.y < 0 ? -1 : 1;
  const double span = std::hypot(m.last.x - m.first.x, m.last.y - m.first.y);
  const double inset = std::min(half_width, span / 2);
  const auto first = add(m.first, m.direction, sign * inset);
  const auto last = add(m.last, m.direction, -sign * inset);
  const double length = std::min(dimension.arrow_size, std::max(0., span / 2 - inset));
  const double arrow_half_width = std::max(length * .4, half_width);
  // The tips touch the inner edges of the extension strokes. The shaft joins
  // the arrow bases, rather than filling the taper and blunting each tip.
  line(*path, add(first, m.direction, sign * length), add(last, m.direction, -sign * length), dimension.line_width);
  const auto arrow = [&](Point tip, double side) {
    const auto base = add(tip, m.direction, side * length);
    polygon(*path, {tip, add(base, m.normal, arrow_half_width), add(base, m.normal, -arrow_half_width)});
  };
  if (length > 0) { arrow(first, sign); arrow(last, -sign); }
  bounds(*path);
  return path;
}

std::vector<DrawItem> RectangleEvaluator::make_dimension_items(const Document& doc, const GroupIntent& group,
    const ArtboardIntent& artboard, const Uuid& owner, AffineTransform world,
    EvaluationMetrics& update, std::optional<EvaluationWarning>& warning,
    const GeometryReferenceResolver& resolve, bool& reference_scope) {
  if (!group.dimension || !group.enabled) return {};
  struct Scope { bool& flag; bool previous; ~Scope() { flag = previous; } } scope{reference_scope, reference_scope};
  reference_scope = true;
  std::unordered_map<Uuid, std::vector<DrawItem>> sources;
  const AttachmentGeometry geometry = [&](const Uuid& id) {
    const auto root = source_root(doc, id);
    auto found = sources.find(root);
    if (found == sources.end()) found = sources.emplace(root, resolve(root)).first;
    return attachment_geometry(found->second)(id);
  };
  std::string problem;
  const auto measured = measure_dimension(doc, *group.dimension, problem, geometry);
  const auto local = inverse(world);
  if (!measured || !local) {
    warning = EvaluationWarning{group.id, measured ? "Dimension transform is singular" : problem, false};
    return {};
  }
  auto path = dimension_lines(*group.dimension, *measured);
  TextIntent text;
  text.id = group.id; text.content = measured->label; text.size = group.dimension->text_size;
  text.font.family = group.dimension->font_family;
  text.font.style = kDimensionFontStyles[std::size_t(group.dimension->font_style)];
  text.font.weight = group.dimension->font_weight;
  if (auto shaped = make_text_item(doc, text, artboard, owner, {}, update, warning); shaped && shaped->path) {
    const auto& b = shaped->path->bounds;
    Point baseline = group.dimension->text_orientation == DimensionTextOrientation::aligned ? measured->direction : Point{1, 0};
    // Fold the baseline into the readable half-plane, including reversed endpoints.
    if (baseline.x < 0) baseline = {-baseline.x, -baseline.y};
    const Point up{-baseline.y, baseline.x};
    const auto projection = [&](Point axis) { return std::abs(measured->normal.x * axis.x + measured->normal.y * axis.y); };
    const auto middle = add(Point{(measured->first.x + measured->last.x) / 2, (measured->first.y + measured->last.y) / 2},
                            measured->normal, -(projection(baseline) * b.width / 2 +
                                                projection(up) * b.height / 2 + group.dimension->line_width / 2 + 4));
    AffineTransform placement{baseline.x, baseline.y, up.x, up.y, 0, 0};
    const auto center = transform_point(placement, {b.x + b.width / 2, b.y + b.height / 2});
    placement.tx = middle.x - center.x; placement.ty = middle.y - center.y;
    const auto label = transform_canonical_path(shaped->path, placement);
    path->elements.insert(path->elements.end(), label->elements.begin(), label->elements.end());
    bounds(*path);
  }
  const auto result = transform_canonical_path(path, *local);
  DrawItem item{owner, result, {}, decompose(world).value_or(TransformIntent{}), base_paint(doc, group.id).fill.color, artboard.id};
  item.source = group.id; item.world_matrix = world; item.local_bounds = result->bounds;
  item.transformed_bounds = transformed_bounds(result->bounds, world); item.visual_bounds = item.transformed_bounds;
  apply_appearance_program(doc, group.id, item, &warning);
  return {std::move(item)};
}

std::vector<DrawItem> capture_dimension_geometry(const Document& doc, const ArtboardIntent& board, const Uuid& source,
    const GeometryReferenceResolver& resolve, const DimensionDeformer& apply) {
  const auto root_modifier = [&](const Uuid& id) {
    const auto* bend = doc.find_bend(id);
    return bend && bend->children.empty() && bend->visibility != Visibility::off && bend->enabled;
  };
  if (!std::ranges::any_of(board.children, root_modifier)) return resolve(source);
  // Root modifiers can derive an automatic cage from every root source. Capture
  // the same population, not just the measured object, before preparing maps.
  std::vector<DrawItem> items;
  for (const auto& root : board.children) {
    if (const auto* bend = doc.find_bend(root); bend && bend->children.empty()) continue;
    auto branch = resolve(root);
    items.insert(items.end(), std::make_move_iterator(branch.begin()), std::make_move_iterator(branch.end()));
  }
  for (const auto& id : board.children) if (root_modifier(id)) {
    const auto& bend = *doc.find_bend(id);
    items = apply(bend, compose(affine_from(board.transform), affine_from(bend.transform)), std::move(items));
  }
  return items;
}

std::vector<DrawItem> dimension_geometry_only(const Document& doc, std::vector<DrawItem> items,
    const std::function<std::vector<DrawItem>(std::vector<DrawItem>)>& apply) {
  const auto dimension = [&](const DrawItem& item) { return dimension_of(doc, item.source.empty() ? item.owner : item.source); };
  if (std::ranges::none_of(items, dimension)) return apply(std::move(items));
  std::vector<std::pair<std::size_t, DrawItem>> annotations;
  std::vector<DrawItem> geometry;
  geometry.reserve(items.size());
  for (std::size_t i = 0; i < items.size(); ++i)
    if (dimension(items[i])) annotations.emplace_back(i, std::move(items[i]));
    else geometry.push_back(std::move(items[i]));
  auto result = geometry.empty() ? std::vector<DrawItem>{} : apply(std::move(geometry));
  for (auto& [index, item] : annotations)
    result.insert(result.begin() + std::min(index, result.size()), std::move(item));
  return result;
}
}
