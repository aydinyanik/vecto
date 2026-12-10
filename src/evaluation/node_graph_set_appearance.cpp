#include "node_graph_set_appearance.hpp"

#include "graph_modeling_geometry.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/graph_elements.hpp"

#include <cmath>
#include <limits>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace vecto::core {
namespace {
constexpr std::size_t kDropped = std::numeric_limits<std::size_t>::max();

constexpr double kMaximumStrokeWidth = 100000.0;
using ValuesPtr = std::shared_ptr<const GraphAppearanceValues>;

// Marks `member` with the node's look. A marked half takes this node's values for it and
// lets go of the values an earlier Set Appearance gave that half.
void mark(GraphGeometry::Member& member, const Uuid& node, bool set_fill, bool set_stroke, const ValuesPtr& values) {
  if (set_fill) member.fill_appearance = node;
  if (set_stroke) member.stroke_appearance = node;
  if (!member.appearance_values || (set_fill && set_stroke)) {
    member.appearance_values = values;
    return;
  }
  auto merged = *member.appearance_values;
  if (set_fill) {
    merged.fill_color = values ? values->fill_color : std::nullopt;
    merged.fill_opacity = values ? values->fill_opacity : std::nullopt;
  }
  if (set_stroke) {
    merged.stroke_color = values ? values->stroke_color : std::nullopt;
    merged.stroke_width = values ? values->stroke_width : std::nullopt;
  }
  member.appearance_values =
      merged == GraphAppearanceValues{} ? nullptr : std::make_shared<const GraphAppearanceValues>(std::move(merged));
}

// One value socket of the node. Unwired (an empty expression) it gives no value.
struct ValueSocket final {
  const GraphValue* input{};
  std::string_view label;
  bool color{};

  [[nodiscard]] bool wired() const {
    const auto* expression = std::get_if<GraphElementFieldPtr>(input);
    return !expression || *expression;
  }
  [[nodiscard]] bool per_curve() const { return wired() && std::holds_alternative<GraphElementFieldPtr>(*input); }
  [[nodiscard]] std::string type_error() const {
    return std::string(label) + (color ? " needs a Color." : " needs a Number.");
  }
};

std::optional<Color> color_value(const ValueSocket& socket, const std::optional<GraphValue>& value, std::string& error) {
  if (const auto* color = value ? std::get_if<Color>(&*value) : nullptr) return *color;
  if (error.empty()) error = socket.type_error();
  return {};
}

std::optional<double> number_value(const ValueSocket& socket, const std::optional<GraphValue>& value, double high,
    std::string& error) {
  std::optional<double> number;
  if (const auto* real = value ? std::get_if<double>(&*value) : nullptr) number = *real;
  if (const auto* whole = value ? std::get_if<std::int64_t>(&*value) : nullptr) number = static_cast<double>(*whole);
  if (!number || !std::isfinite(*number)) {
    if (error.empty()) error = socket.type_error();
    return {};
  }
  return std::clamp(*number, 0.0, high);
}

// The four value sockets, in port order. A half the node does not set ignores its sockets.
struct ValueSockets final {
  ValueSocket fill_color, fill_opacity, stroke_color, stroke_width;

  [[nodiscard]] bool any_wired() const {
    return fill_color.wired() || fill_opacity.wired() || stroke_color.wired() || stroke_width.wired();
  }
  [[nodiscard]] bool any_per_curve() const {
    return fill_color.per_curve() || fill_opacity.per_curve() || stroke_color.per_curve() ||
        stroke_width.per_curve();
  }
  // The values of one curve; `context` is null when no socket carries an expression.
  [[nodiscard]] std::optional<GraphAppearanceValues> sample(const GraphElementContext* context,
      std::string& error) const {
    const auto read = [&](const ValueSocket& socket) -> std::optional<GraphValue> {
      if (!socket.per_curve()) return *socket.input;
      return sample_graph_element(*socket.input, *context, error);
    };
    GraphAppearanceValues values;
    if (fill_color.wired() && !(values.fill_color = color_value(fill_color, read(fill_color), error))) return {};
    if (fill_opacity.wired() &&
        !(values.fill_opacity = number_value(fill_opacity, read(fill_opacity), 1.0, error))) return {};
    if (stroke_color.wired() && !(values.stroke_color = color_value(stroke_color, read(stroke_color), error)))
      return {};
    if (stroke_width.wired() &&
        !(values.stroke_width = number_value(stroke_width, read(stroke_width), kMaximumStrokeWidth, error)))
      return {};
    return values;
  }
};

// Rewrites element ranges of the source path for a path that kept only some elements.
// `kept` maps a source element to its new index, or kDropped.
template <class Range>
std::vector<Range> kept_ranges(const std::vector<Range>& ranges, const std::vector<std::size_t>& kept) {
  std::vector<Range> result;
  for (const auto& range : ranges) {
    std::size_t first = kDropped;
    std::size_t end = 0;
    const auto flush = [&] {
      if (first == kDropped) return;
      auto piece = range;
      piece.first = first;
      piece.end = end;
      result.push_back(std::move(piece));
      first = kDropped;
    };
    for (auto element = range.first; element < std::min(range.end, kept.size()); ++element) {
      const auto target = kept[element];
      if (target == kDropped) {
        flush();
        continue;
      }
      if (first != kDropped && target != end) flush();
      if (first == kDropped) first = target;
      end = target + 1;
    }
    flush();
  }
  return result;
}

// The source elements of one part of a split member, in path order.
std::vector<std::size_t> part_elements(std::span<const GraphCurveRange> curves, const std::vector<std::uint32_t>& parts,
    std::uint32_t part) {
  std::vector<std::size_t> elements;
  for (std::size_t curve = 0; curve < curves.size(); ++curve) {
    if (parts[curve] != part) continue;
    for (auto element = curves[curve].first; element < curves[curve].end; ++element) elements.push_back(element);
  }
  return elements;
}

std::shared_ptr<const CanonicalPath> part_path(const CanonicalPath& source, const std::vector<std::size_t>& elements) {
  std::vector<std::size_t> kept(source.elements.size(), kDropped);
  auto path = std::make_shared<CanonicalPath>();
  path->fill_rule = source.fill_rule;
  path->elements.reserve(elements.size());
  for (const auto element : elements) {
    kept[element] = path->elements.size();
    path->elements.push_back(source.elements[element]);
  }
  for (auto span : source.cubic_sources) {
    if (span.element >= kept.size() || kept[span.element] == kDropped) continue;
    span.element = kept[span.element];
    path->cubic_sources.push_back(span);
  }
  path->selections = kept_ranges(source.selections, kept);
  path->point_anchors = kept_ranges(source.point_anchors, kept);
  path->contour_sources = kept_ranges(source.contour_sources, kept);
  graph_path_bounds(*path);
  return path;
}

// One part of a split member: the data stored per path element follows its elements.
GraphGeometry::Member part_member(const GraphGeometry::Member& source, std::shared_ptr<const CanonicalPath> path,
    const std::vector<std::size_t>& elements) {
  auto member = source;
  member.path = std::move(path);
  if (source.attributes) {
    auto table = std::make_shared<GraphAttributeTable>();
    for (const auto& column : source.attributes->columns) {
      GraphAttribute kept{column.name, column.domain, {}};
      if (!column.values.empty()) {
        kept.values.reserve(elements.size());
        for (const auto element : elements)
          kept.values.push_back(element < column.values.size() ? column.values[element]
                                                               : graph_attribute_zero(column.values.front()));
      }
      table->columns.push_back(std::move(kept));
    }
    member.attributes = std::move(table);
  }
  if (source.point_attributes) {
    auto points = std::make_shared<std::vector<PointCloudPoint>>();
    points->reserve(elements.size());
    for (const auto element : elements) {
      if (element < source.point_attributes->size()) {
        points->push_back((*source.point_attributes)[element]);
        continue;
      }
      PointCloudPoint point;
      const auto& path_element = source.path->elements[element];
      point.position = path_element.points[graph_endpoint(path_element)];
      points->push_back(point);
    }
    member.point_attributes = std::move(points);
  }
  if (source.point_ids) {
    auto ids = std::make_shared<std::vector<std::string>>();
    ids->reserve(elements.size());
    for (const auto element : elements)
      ids->push_back(element < source.point_ids->size() ? (*source.point_ids)[element]
                                                        : "element/" + std::to_string(element));
    member.point_ids = std::move(ids);
  }
  return member;
}

// The paths of the last split member. Instances share one path and usually one pattern of
// parts, so their parts share paths as well.
struct SplitPaths final {
  const CanonicalPath* source{};
  std::vector<std::uint32_t> parts;
  std::vector<std::shared_ptr<const CanonicalPath>> paths;
  std::vector<std::vector<std::size_t>> elements;
};

std::size_t values_hash(const GraphAppearanceValues& values) {
  std::size_t hash = 0;
  const auto add = [&](double number) { hash = hash * 1099511628211ull ^ std::hash<double>{}(number); };
  const auto add_color = [&](const std::optional<Color>& color) {
    add(color ? 1.0 : 0.0);
    if (!color) return;
    for (const auto channel : {color->red, color->green, color->blue, color->alpha, color->black}) add(channel);
  };
  add_color(values.fill_color);
  add_color(values.stroke_color);
  add(values.fill_opacity.value_or(-1.0));
  add(values.stroke_width.value_or(-1.0));
  return hash;
}

// The parts one member's curves fall into. Part 0 holds the unselected curves when there are
// any; the selected curves follow, one part per distinct set of values, in the order their
// first curve appears.
struct MemberParts final {
  std::vector<std::uint32_t> parts;  // Per curve.
  std::vector<ValuesPtr> values;     // Per part; the unselected part has none.
  bool rest{};

  std::unordered_multimap<std::size_t, std::uint32_t> known;  // Value hash to part.

  [[nodiscard]] std::size_t count() const { return values.size(); }
  [[nodiscard]] bool marked(std::size_t part) const { return !rest || part != 0; }

  // Opens the unselected part in front of the parts found among the first `curves` curves.
  void add_rest(std::size_t curves) {
    if (rest) return;
    rest = true;
    values.insert(values.begin(), ValuesPtr{});
    for (std::size_t earlier = 0; earlier < curves; ++earlier) ++parts[earlier];
    for (auto& [hash, part] : known) ++part;
  }

  // The part of a selected curve with these values; `publish` shares equal published sets.
  template <class Publish>
  [[nodiscard]] std::uint32_t part_of(GraphAppearanceValues&& sampled, Publish&& publish) {
    const auto matches = [&](std::uint32_t part) {
      const auto& published = values[part];
      return published ? *published == sampled : sampled == GraphAppearanceValues{};
    };
    const auto hash = values_hash(sampled);
    const auto [begin, end] = known.equal_range(hash);
    for (auto candidate = begin; candidate != end; ++candidate)
      if (matches(candidate->second)) return candidate->second;
    const auto part = static_cast<std::uint32_t>(values.size());
    values.push_back(publish(std::move(sampled)));
    known.emplace(hash, part);
    return part;
  }
};
}  // namespace

std::optional<GraphValue> evaluate_graph_set_appearance(const PropertyGraphNode& node,
    const NativeGraphNodeType& type, const std::vector<AnimationValue>& values, const GraphGeometryPtr& input,
    std::span<const GraphValue> sockets, std::string& error) {
  const auto enabled = [&](std::string_view id) {
    const auto found = std::ranges::find(type.properties, id, &NativeGraphProperty::id);
    return std::get<bool>(values[static_cast<std::size_t>(found - type.properties.begin())]);
  };
  const bool set_fill = enabled(kGraphSetAppearanceFill);
  const bool set_stroke = enabled(kGraphSetAppearanceStroke);
  if (!set_fill && !set_stroke) return GraphValue{input};

  // A half the node does not set takes no values: its sockets read as unwired.
  static const GraphValue unwired{GraphElementFieldPtr{}};
  const auto socket = [&](std::size_t port, bool used, bool color) {
    const auto& definition = *graph_set_appearance_socket(node.kind, port);
    return ValueSocket{used ? &sockets[port] : &unwired, definition.label, color};
  };
  const ValueSockets value_sockets{socket(kGraphSetAppearanceFillColorPort, set_fill, true),
      socket(kGraphSetAppearanceFillOpacityPort, set_fill, false),
      socket(kGraphSetAppearanceStrokeColorPort, set_stroke, true),
      socket(kGraphSetAppearanceStrokeWidthPort, set_stroke, false)};
  for (const auto* value_socket : {&value_sockets.fill_color, &value_sockets.fill_opacity,
           &value_sockets.stroke_color, &value_sockets.stroke_width}) {
    if (!value_socket->per_curve()) continue;
    const auto element = graph_element_type(*value_socket->input);
    const bool fits = value_socket->color ? element == GraphSocketType::color
                                          : element == GraphSocketType::number || element == GraphSocketType::integer;
    if (!fits) {
      error = value_socket->type_error();
      return {};
    }
  }

  const auto& selection = sockets[kGraphSetAppearanceSelectionPort];
  const auto* all = std::get_if<bool>(&selection);
  if (!all && (!std::holds_alternative<GraphElementFieldPtr>(selection) ||
                  graph_element_type(selection) != GraphSocketType::boolean)) {
    error = "Selection needs a Boolean.";
    return {};
  }
  if (all && !*all) return GraphValue{input};

  if (all && !value_sockets.any_per_curve()) {
    // One look and one set of values for every shape: no curve is sampled and no path is built.
    ValuesPtr shared;
    if (value_sockets.any_wired()) {
      auto plain = value_sockets.sample(nullptr, error);
      if (!plain) return {};
      shared = std::make_shared<const GraphAppearanceValues>(std::move(*plain));
    }
    auto output = std::make_shared<GraphGeometry>(*input);
    for (auto& member : output->members) mark(member, node.id, set_fill, set_stroke, shared);
    return GraphValue{GraphGeometryPtr{std::move(output)}};
  }

  const auto view = graph_element_view(input, error);
  if (!error.empty()) return {};
  std::vector<GraphValue> expressions;
  if (!all) expressions.push_back(selection);
  for (const auto* value_socket : {&value_sockets.fill_color, &value_sockets.fill_opacity,
           &value_sockets.stroke_color, &value_sockets.stroke_width})
    if (value_socket->per_curve()) expressions.push_back(*value_socket->input);
  if (!graph_element_budget(expressions, view.curves.size(), error)) return {};

  auto output = std::make_shared<GraphGeometry>();
  output->members.reserve(input->members.size());
  SplitPaths split;
  // Shapes with equal values share one published set.
  ValuesPtr last_values;
  const auto publish = [&](GraphAppearanceValues&& sampled) -> ValuesPtr {
    if (sampled == GraphAppearanceValues{}) return {};
    if (!last_values || *last_values != sampled)
      last_values = std::make_shared<const GraphAppearanceValues>(std::move(sampled));
    return last_values;
  };

  std::size_t curve = 0;
  for (std::size_t index = 0; index < input->members.size(); ++index) {
    const auto& member = input->members[index];
    const auto first = curve;
    while (curve < view.curves.size() && view.curves[curve].member == index) ++curve;
    const std::span<const GraphCurveRange> curves{view.curves.data() + first, curve - first};

    MemberParts parts;
    parts.parts.resize(curves.size());
    for (std::size_t offset = 0; offset < curves.size(); ++offset) {
      const GraphElementContext context{view, GraphAttributeDomain::curve, first + offset};
      bool picked = true;
      if (!all) {
        const auto value = sample_graph_element(selection, context, error);
        const auto* boolean = value ? std::get_if<bool>(&*value) : nullptr;
        if (!boolean) {
          if (error.empty()) error = "Selection needs a Boolean.";
          return {};
        }
        picked = *boolean;
      }
      if (!picked) {
        parts.add_rest(offset);
        parts.parts[offset] = 0;
        continue;
      }
      auto sampled = value_sockets.sample(&context, error);
      if (!sampled) return {};
      parts.parts[offset] = parts.part_of(std::move(*sampled), publish);
    }

    if (parts.count() <= 1) {
      output->members.push_back(member);
      if (parts.count() == 1 && parts.marked(0))
        mark(output->members.back(), node.id, set_fill, set_stroke, parts.values[0]);
      continue;
    }
    if (output->members.size() + parts.count() + (input->members.size() - index - 1) > kMaximumClonerCount) {
      error = "Set Appearance splits the geometry into more shapes than the member budget allows.";
      return {};
    }
    if (split.source != member.path.get() || split.parts != parts.parts) {
      split.source = member.path.get();
      split.parts = parts.parts;
      split.paths.clear();
      split.elements.clear();
      for (std::size_t part = 0; part < parts.count(); ++part) {
        split.elements.push_back(part_elements(curves, parts.parts, static_cast<std::uint32_t>(part)));
        split.paths.push_back(part_path(*member.path, split.elements.back()));
      }
    }
    for (std::size_t part = 0; part < parts.count(); ++part) {
      output->members.push_back(part_member(member, split.paths[part], split.elements[part]));
      if (parts.marked(part)) mark(output->members.back(), node.id, set_fill, set_stroke, parts.values[part]);
    }
  }
  return GraphValue{GraphGeometryPtr{std::move(output)}};
}
}  // namespace vecto::core
