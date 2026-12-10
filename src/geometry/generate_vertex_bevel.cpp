#include "generate_vertex_bevel.hpp"
#include "vertex_bevel_network.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <cmath>
#include <array>
#include <cstdint>
#include <limits>
#include <map>
#include <numbers>

namespace vecto::geometry {
namespace {
using core::CanonicalPath;
using core::PathVerb;
using core::Point;
using point_math::add;
using point_math::sub;
using point_math::mul;
using point_math::length;
using point_math::midpoint;
using vertex_bevel::kJoinTolerance;
constexpr double pi = std::numbers::pi;

struct Junction final {
  std::vector<std::size_t> arms;
  std::vector<double> angles;
  std::vector<bool> eligible;
};
// What a piece end continues, so the stitch can follow one source contour
// through a junction that several contours share.
enum class EndKind : std::uint8_t {
  none,   // A patch between two different contours.
  branch, // A cut-back branch at its port, or at the node when it is not cut.
  patch,  // A patch that carries one contour from this arm to its partner.
  port,   // A retained interval of an ineligible sector at its port.
  node,   // That interval at the original junction node.
};
struct PieceEnd final {
  EndKind kind{EndKind::none};
  std::size_t arm{};
};
struct Piece final {
  CanonicalPath path;
  std::size_t start{}, end{}, source{};
  std::array<PieceEnd, 2> ends{};
  bool visited{};
};

constexpr auto kNoArm = std::numeric_limits<std::size_t>::max();

// The arm that carries the same source contour on through each arm's node.
std::vector<std::size_t> contour_partners(const vertex_bevel::Network& network) {
  constexpr double tolerance = 1e-7;
  std::vector<std::size_t> partner(network.edges.size() * 2, kNoArm);
  for (const auto& node : network.nodes) {
    for (const auto arriving : node.arms) {
      if (arriving % 2 == 0) continue;
      const auto& in = network.edges[arriving / 2];
      for (const auto leaving : node.arms) {
        if (leaving % 2 == 1 || partner[leaving] != kNoArm) continue;
        const auto& out = network.edges[leaving / 2];
        if (out.source != in.source || out.contour != in.contour) continue;
        const bool continues = std::abs(out.start - in.end) <= tolerance ||
            (in.end >= 1 - tolerance && out.start <= tolerance);
        if (!continues) continue;
        partner[arriving] = leaving;
        partner[leaving] = arriving;
        break;
      }
    }
  }
  return partner;
}

void append_piece(CanonicalPath& destination, const CanonicalPath& path, bool reverse) {
  if (!reverse) {
    destination.elements.insert(destination.elements.end(), path.elements.begin() + 1, path.elements.end());
    return;
  }
  std::vector<Point> starts;
  auto point = path.elements.front().points[0];
  for (std::size_t i = 1; i < path.elements.size(); ++i) {
    starts.push_back(point);
    const auto& element = path.elements[i];
    point = element.points[element.verb == PathVerb::cubic ? 2 : 0];
  }
  for (std::size_t i = path.elements.size() - 1; i > 0; --i) {
    const auto& element = path.elements[i];
    if (element.verb == PathVerb::cubic)
      destination.elements.push_back({PathVerb::cubic, {element.points[1], element.points[0], starts[i - 1]}});
    else destination.elements.push_back({PathVerb::line, {starts[i - 1], {}, {}}});
  }
}

CanonicalPath patch(Point a, Point b, Point center, Point ta, Point tb,
                    double angle, double radius, const core::VertexBevelIntent& intent) {
  CanonicalPath path;
  path.elements.push_back({PathVerb::move, {a, {}, {}}});
  if (intent.style == core::VertexBevelStyle::chamfer) {
    if (std::abs(intent.patch_bias) > 1e-12) {
      const auto mid = midpoint(a, b);
      path.elements.push_back({PathVerb::line, {add(mid, mul(sub(mid, center), intent.patch_bias)), {}, {}}});
    }
    path.elements.push_back({PathVerb::line, {b, {}, {}}});
  } else {
    const double turn = pi - angle;
    const double handle = radius * (4.0 / 3.0) * std::tan(turn * .25) / std::tan(turn * .5);
    const auto c1 = sub(a, mul(ta, handle)), c2 = sub(b, mul(tb, handle));
    // Split a tangent fillet at its midpoint. Bias translates the center and
    // neighboring controls only, retaining both branch attachment tangents.
    const auto p = midpoint(a, c1), q = midpoint(c1, c2), r = midpoint(c2, b);
    const auto s = midpoint(p, q), t = midpoint(q, r), mid = midpoint(s, t);
    const auto offset = mul(sub(mid, center), intent.patch_bias);
    path.elements.push_back({PathVerb::cubic, {p, add(s, offset), add(mid, offset)}});
    path.elements.push_back({PathVerb::cubic, {add(t, offset), r, b}});
  }
  return path;
}

Point anchor_point(const core::PathElement& element) {
  return element.points[element.verb == PathVerb::cubic ? 2 : element.verb == PathVerb::quadratic ? 1 : 0];
}

// Point-level Input: a vertex is bevelled only when an input anchor there is a
// member of the named point set. Crossings carry no input anchor, so they keep
// their shape while points are picked. Empty when no element is held, which
// leaves every vertex eligible exactly as without a point set.
std::vector<bool> held_nodes(const std::vector<CanonicalPath>& input, const vertex_bevel::Network& network,
                             const GenerateEvaluationContext& context) {
  if (!context.input_held) return {};
  struct Anchor final {
    Point point;
    bool held{};
  };
  std::vector<Anchor> anchors;
  bool any_held = false;
  for (const auto& path : input) {
    const auto& elements = path.elements;
    for (std::size_t first = 0; first < elements.size();) {
      std::size_t end = first + 1;
      while (end < elements.size() && elements[end].verb != PathVerb::move) ++end;
      const bool closed = std::any_of(elements.begin() + static_cast<std::ptrdiff_t>(first),
          elements.begin() + static_cast<std::ptrdiff_t>(end),
          [](const core::PathElement& element) { return element.verb == PathVerb::close; });
      // A closed contour's start vertex is its move element; a last segment
      // returning there does not name that vertex a second time.
      std::size_t last = end;
      for (auto element = end; element > first + 1; --element)
        if (elements[element - 1].verb != PathVerb::close) {
          last = element - 1;
          break;
        }
      const auto start = anchor_point(elements[first]);
      for (auto element = first; element < end; ++element) {
        if (elements[element].verb == PathVerb::close) continue;
        const auto point = anchor_point(elements[element]);
        if (closed && element == last && length(sub(point, start)) <= kJoinTolerance) continue;
        const bool held = context.input_held(path, element);
        any_held = any_held || held;
        anchors.push_back({point, held});
      }
      first = end;
    }
  }
  if (!any_held) return {};

  using Cell = std::pair<std::int64_t, std::int64_t>;
  const auto cell_of = [](Point point) {
    return Cell{static_cast<std::int64_t>(std::floor(point.x / kJoinTolerance)),
                static_cast<std::int64_t>(std::floor(point.y / kJoinTolerance))};
  };
  std::map<Cell, std::vector<std::size_t>> cells;
  for (std::size_t n = 0; n < network.nodes.size(); ++n) cells[cell_of(network.nodes[n].point)].push_back(n);
  std::vector<bool> held(network.nodes.size(), true);
  for (const auto& anchor : anchors) {
    if (anchor.held) continue;
    const auto cell = cell_of(anchor.point);
    for (int x = -1; x <= 1; ++x)
      for (int y = -1; y <= 1; ++y) {
        const auto found = cells.find({cell.first + x, cell.second + y});
        if (found == cells.end()) continue;
        for (const auto n : found->second)
          if (length(sub(network.nodes[n].point, anchor.point)) <= kJoinTolerance) held[n] = false;
      }
  }
  return held;
}
} // namespace

GenerateResult evaluate_vertex_bevel(const std::vector<CanonicalPath>& input,
    const core::VertexBevelIntent& intent, std::size_t max_segments, const GenerateEvaluationContext& context) {
  GenerateResult result;
  const auto network = vertex_bevel::build_network(input, context.quality);
  if (network.warning) { result.warning = network.warning; return result; }
  const auto held = held_nodes(input, network, context);
  std::vector<Junction> junctions(network.nodes.size());
  std::vector<double> cuts(network.edges.size() * 2);
  bool changed = false;
  for (std::size_t n = 0; n < network.nodes.size(); ++n) {
    const auto& node = network.nodes[n];
    auto& junction = junctions[n];
    junction.arms = node.arms;
    if (node.arms.size() < 2) continue;
    if (!held.empty() && held[n]) continue;
    const auto direction = [&](std::size_t arm) {
      const auto tangent = vertex_bevel::arm_tangent(network, arm);
      return std::atan2(tangent.y, tangent.x);
    };
    std::ranges::stable_sort(junction.arms, {}, direction);
    const auto sectors = junction.arms.size() == 2 ? 1 : junction.arms.size();
    for (std::size_t i = 0; i < sectors; ++i) {
      double angle = direction(junction.arms[(i + 1) % junction.arms.size()]) - direction(junction.arms[i]);
      if (angle < 0) angle += 2 * pi;
      if (junction.arms.size() == 2) angle = std::min(angle, 2 * pi - angle);
      const auto degrees = angle * 180 / pi;
      junction.angles.push_back(angle);
      junction.eligible.push_back(angle > 1e-7 && angle < pi - 1e-7 &&
          degrees + 1e-7 >= intent.minimum_angle && degrees <= intent.maximum_angle + 1e-7);
    }
    if (std::ranges::none_of(junction.eligible, [](bool value) { return value; })) continue;
    // One radius for the whole shared vertex, with deterministic first-source
    // component membership even when disconnected sources meet at that vertex.
    const auto& source = network.edges[node.arms.front() / 2];
    const auto local = context.for_component(input[source.source], source.element);
    const auto sampled = local.value(core::kVertexBevelRadius, intent.radius, node.point,
                                    static_cast<std::uint32_t>(source.source));
    const double radius = std::isfinite(sampled) ? std::clamp(sampled, 0.0, 1e6) : intent.radius;
    if (radius <= kJoinTolerance) { std::fill(junction.eligible.begin(), junction.eligible.end(), false); continue; }
    for (std::size_t i = 0; i < sectors; ++i) if (junction.eligible[i]) {
      cuts[junction.arms[i]] = radius;
      cuts[junction.arms[(i + 1) % junction.arms.size()]] = radius;
      changed = true;
    }
  }
  if (!changed) {
    std::size_t used{};
    for (std::size_t i = 0; i < input.size(); ++i) {
      used += input[i].elements.size();
      if (used > max_segments) { result.paths.clear(); result.overflow = true; return result; }
      result.paths.push_back({input[i], GenerateRole::primary, i});
    }
    result.valid_empty = input.empty();
    return result;
  }
  for (std::size_t e = 0; e < network.edges.size(); ++e) {
    const auto total = cuts[e * 2] + cuts[e * 2 + 1];
    const auto available = network.edges[e].length * .98;
    if (total > available) {
      cuts[e * 2] *= available / total;
      cuts[e * 2 + 1] *= available / total;
    }
  }

  std::vector<Point> points;
  for (const auto& node : network.nodes) points.push_back(node.point);
  std::vector<std::size_t> ports(cuts.size());
  for (std::size_t arm = 0; arm < cuts.size(); ++arm) {
    const auto& edge = network.edges[arm / 2];
    ports[arm] = edge.nodes[arm % 2];
    if (cuts[arm] > 0) {
      ports[arm] = points.size();
      points.push_back(path_coordinate_at(network.tables[edge.source], edge.contour,
          vertex_bevel::arm_coordinate(edge, arm, cuts[arm])).point);
    }
  }
  const auto partner = contour_partners(network);
  std::vector<Piece> pieces;
  std::size_t used{};
  const auto emit = [&](CanonicalPath path, std::size_t start, std::size_t end, std::size_t source,
                        std::array<PieceEnd, 2> ends = {}) {
    if (path.elements.size() < 2) return;
    used += path.elements.size() - 1;
    if (used > max_segments) { result.overflow = true; return; }
    path.elements.front().points[0] = points[start];
    auto& last = path.elements.back();
    last.points[last.verb == PathVerb::cubic ? 2 : 0] = points[end];
    pieces.push_back({std::move(path), start, end, source, ends});
  };
  for (std::size_t e = 0; e < network.edges.size(); ++e) {
    const auto& edge = network.edges[e];
    emit(path_interval(network.tables[edge.source], edge.contour,
        vertex_bevel::arm_coordinate(edge, e * 2, cuts[e * 2]),
        vertex_bevel::arm_coordinate(edge, e * 2 + 1, cuts[e * 2 + 1])),
        ports[e * 2], ports[e * 2 + 1], edge.source,
        {PieceEnd{EndKind::branch, e * 2}, PieceEnd{EndKind::branch, e * 2 + 1}});
    if (result.overflow) return result;
  }
  for (std::size_t n = 0; n < junctions.size(); ++n) {
    const auto& junction = junctions[n];
    std::vector<bool> reconnect(junction.arms.size());
    for (std::size_t i = 0; i < junction.eligible.size(); ++i) {
      const auto next = (i + 1) % junction.arms.size();
      const auto a = junction.arms[i], b = junction.arms[next];
      if (!junction.eligible[i]) { reconnect[i] = true; reconnect[next] = true; continue; }
      const auto ends = partner[a] == b
          ? std::array{PieceEnd{EndKind::patch, a}, PieceEnd{EndKind::patch, b}}
          : std::array<PieceEnd, 2>{};
      emit(patch(points[ports[a]], points[ports[b]], points[n],
          vertex_bevel::arm_tangent(network, a, cuts[a]), vertex_bevel::arm_tangent(network, b, cuts[b]),
          junction.angles[i], std::min(cuts[a], cuts[b]), intent), ports[a], ports[b],
          std::min(network.edges[a / 2].source, network.edges[b / 2].source), ends);
      if (result.overflow) return result;
    }
    for (std::size_t i = 0; i < reconnect.size(); ++i) if (reconnect[i]) {
      const auto arm = junction.arms[i];
      if (cuts[arm] == 0) continue;
      const auto& edge = network.edges[arm / 2];
      const auto coordinate = vertex_bevel::arm_coordinate(edge, arm, cuts[arm]);
      // Ineligible sectors keep the original branch interval, not a new chord.
      const auto start = arm % 2 ? coordinate : edge.start;
      const auto end = arm % 2 ? edge.end : coordinate;
      const PieceEnd at_port{EndKind::port, arm}, at_node{EndKind::node, arm};
      emit(path_interval(network.tables[edge.source], edge.contour, start, end),
          arm % 2 ? ports[arm] : n, arm % 2 ? n : ports[arm], edge.source,
          arm % 2 ? std::array{at_port, at_node} : std::array{at_node, at_port});
      if (result.overflow) return result;
    }
  }

  // Join piece ends. Two pieces meeting simply continue. Where more meet, each
  // source contour continues along its own branch, rounded corner or retained
  // interval, so contours that share a crossing stay closed for their fill and
  // a multi-valent wire network retains every patch connection.
  constexpr auto unlinked = std::numeric_limits<std::size_t>::max();
  std::vector<std::vector<std::size_t>> incident(points.size()); // Piece * 2 + end.
  for (std::size_t i = 0; i < pieces.size(); ++i) {
    incident[pieces[i].start].push_back(i * 2);
    incident[pieces[i].end].push_back(i * 2 + 1);
  }
  std::vector<std::size_t> links(pieces.size() * 2, unlinked);
  const auto end_of = [&](std::size_t slot) -> const PieceEnd& { return pieces[slot / 2].ends[slot % 2]; };
  for (const auto& slots : incident) {
    const auto join = [&](std::size_t a, std::size_t b) {
      links[a] = b;
      links[b] = a;
    };
    if (slots.size() == 2) {
      join(slots[0], slots[1]);
      continue;
    }
    const auto find_end = [&](std::size_t self, std::size_t arm, EndKind kind, EndKind other_kind) {
      for (const auto slot : slots) {
        const auto& end = end_of(slot);
        if (slot != self && links[slot] == unlinked && end.arm == arm &&
            (end.kind == kind || end.kind == other_kind))
          return slot;
      }
      return unlinked;
    };
    for (const auto slot : slots) {
      if (links[slot] != unlinked) continue;
      const auto& end = end_of(slot);
      auto other = unlinked;
      if (end.kind == EndKind::branch) {
        other = find_end(slot, end.arm, EndKind::patch, EndKind::patch);
        if (other == unlinked) other = find_end(slot, end.arm, EndKind::port, EndKind::port);
      }
      // At an uncut node the contour continues directly into its partner arm.
      if (other == unlinked && (end.kind == EndKind::branch || end.kind == EndKind::node) &&
          partner[end.arm] != kNoArm)
        other = find_end(slot, partner[end.arm], EndKind::branch, EndKind::node);
      if (other != unlinked) join(slot, other);
    }
  }

  // Patches between different contours are wire only. Beside a closed contour
  // they become their own open output, which strokes and never fills: a fill
  // would close each of them with a chord across its neighbors.
  std::vector<CanonicalPath> outputs(input.size()), wires(input.size());
  const auto trace = [&](std::size_t first, std::size_t entry) {
    const auto& head = pieces[first];
    CanonicalPath path;
    path.elements.push_back({PathVerb::move, {points[entry ? head.end : head.start], {}, {}}});
    bool closed = false, branch = false;
    auto index = first, enter = entry;
    while (true) {
      auto& piece = pieces[index];
      piece.visited = true;
      branch = branch || piece.ends[0].kind == EndKind::branch;
      append_piece(path, piece.path, enter == 1);
      const auto next = links[index * 2 + 1 - enter];
      if (next == first * 2 + entry) {
        closed = true;
        break;
      }
      if (next == unlinked || pieces[next / 2].visited) break;
      index = next / 2;
      enter = next % 2;
    }
    if (closed) {
      path.elements.push_back({PathVerb::close, {}});
      if (++used > max_segments) result.overflow = true;
    }
    auto& output = closed || branch ? outputs[head.source] : wires[head.source];
    output.elements.insert(output.elements.end(), path.elements.begin(), path.elements.end());
  };
  for (std::size_t i = 0; i < pieces.size(); ++i) if (!pieces[i].visited) {
    if (links[i * 2] == unlinked) trace(i, 0);
    else if (links[i * 2 + 1] == unlinked) trace(i, 1);
  }
  // Branches come first, so a closed contour keeps its source direction.
  for (std::size_t i = 0; i < pieces.size(); ++i) if (!pieces[i].visited) trace(i, 0);
  if (result.overflow) return result;
  for (std::size_t i = 0; i < outputs.size(); ++i) {
    auto& output = outputs[i];
    auto& wire = wires[i];
    const bool filled = std::ranges::any_of(output.elements,
        [](const core::PathElement& element) { return element.verb == PathVerb::close; });
    if (!filled) {
      output.elements.insert(output.elements.end(), wire.elements.begin(), wire.elements.end());
      wire.elements.clear();
    }
    for (auto* path : {&output, &wire}) {
      if (path->elements.empty()) continue;
      path->fill_rule = input[i].fill_rule;
      point_math::update_bounds(*path);
      result.paths.push_back({std::move(*path), GenerateRole::primary, i});
    }
  }
  return result;
}
} // namespace vecto::geometry
