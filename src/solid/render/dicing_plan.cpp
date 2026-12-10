#include "solid/render/dicing_plan.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <tuple>

namespace vecto::solid {

static_assert(sizeof(DicingSide) == 28);
static_assert(sizeof(DicingCorner) == 24);
static_assert(sizeof(DicingEdge) == 60);
static_assert(sizeof(DicingPatch) == 92);

namespace {

// An edge is split at most this many times (4096 << 12 segments per base edge), which also
// bounds the patch recursion.
constexpr std::uint32_t kMaxSplitGeneration = 12u;
constexpr std::uint32_t kNoEdge = 0xffffffffu;

glm::vec3 unit_barycentric(std::uint32_t corner) {
  glm::vec3 result(0.0f);
  result[static_cast<int>(corner)] = 1.0f;
  return result;
}

struct HostEdge {
  std::uint32_t start{0}; // corner ids
  std::uint32_t end{0};
  std::uint32_t triangle{0};
  std::uint32_t local_edge{kDicingInternalEdge};
  std::uint32_t second_triangle{kDicingNoTriangle};
  glm::vec3 start_barycentric{0.0f};
  glm::vec3 end_barycentric{0.0f};
  std::uint32_t side_first{0};
  std::uint32_t side_count{0};
  std::uint32_t generation{0};
  std::uint64_t wants{1};  // segments the finest instance asks for
  bool splittable{false};  // on screen somewhere and wants more than the maximum
  std::array<std::uint32_t, 2> children{kNoEdge, kNoEdge};
  std::uint32_t midpoint{0};
};

struct PatchCorner {
  std::uint32_t id{0};
  glm::vec3 barycentric{0.0f};
};

struct PatchEdge {
  std::uint32_t edge{0};
  bool reversed{false};
};

struct EdgeMeasure {
  std::uint64_t wants{1};
  bool splittable{false};
};

// Film-pixel length of a world segment, from its part inside the view (widened by a
// one-rate margin), scaled to the whole segment. Returns a negative value when no part
// is inside.
double visible_pixel_length(const DicingCamera& camera, double rate, glm::dvec3 a, glm::dvec3 b) {
  const glm::dmat4 clip_from_world(camera.clip_from_world);
  const glm::dvec4 c0 = clip_from_world * glm::dvec4(a, 1.0);
  const glm::dvec4 c1 = clip_from_world * glm::dvec4(b, 1.0);
  const double width = camera.film_width;
  const double height = camera.film_height;
  const double grow_x = 1.0 + 2.0 * rate / width;
  const double grow_y = 1.0 + 2.0 * rate / height;
  const auto planes = std::array<glm::dvec4, 6>{
      glm::dvec4(-1.0, 0.0, 0.0, grow_x), glm::dvec4(1.0, 0.0, 0.0, grow_x),
      glm::dvec4(0.0, -1.0, 0.0, grow_y), glm::dvec4(0.0, 1.0, 0.0, grow_y),
      glm::dvec4(0.0, 0.0, 0.0, 1.0),     glm::dvec4(0.0, 0.0, 1.0, 0.0)};
  double t0 = 0.0;
  double t1 = 1.0;
  // Perspective views also clip behind the camera (w > 0) and before the near plane
  // (z >= 0 in either clip-depth convention); an orthographic view measures any depth.
  const std::size_t plane_count = camera.orthographic ? 4u : 6u;
  for (std::size_t index = 0; index < plane_count; ++index) {
    const double minimum = index == 4u ? 1e-9 : 0.0;
    const double d0 = glm::dot(planes[index], c0) - minimum;
    const double d1 = glm::dot(planes[index], c1) - minimum;
    if (d0 < 0.0 && d1 < 0.0) {
      return -1.0;
    }
    if (d0 < 0.0) {
      t0 = std::max(t0, d0 / (d0 - d1));
    } else if (d1 < 0.0) {
      t1 = std::min(t1, d0 / (d0 - d1));
    }
  }
  const double fraction = t1 - t0;
  if (fraction <= 1e-9) {
    return -1.0;
  }
  const glm::dvec4 p0 = c0 + (c1 - c0) * t0;
  const glm::dvec4 p1 = c0 + (c1 - c0) * t1;
  const glm::dvec2 s0(p0.x / p0.w * 0.5 * width, p0.y / p0.w * 0.5 * height);
  const glm::dvec2 s1(p1.x / p1.w * 0.5 * width, p1.y / p1.w * 0.5 * height);
  return glm::length(s1 - s0) / fraction;
}

// Film pixels per world unit at `distance` from the camera, for edges outside the view.
double pixels_per_unit(const DicingCamera& camera, double distance) {
  const glm::dmat4 m(camera.clip_from_world);
  const double row_x = glm::length(glm::dvec3(m[0][0], m[1][0], m[2][0]));
  const double row_y = glm::length(glm::dvec3(m[0][1], m[1][1], m[2][1]));
  const double scale = 0.5 * std::max(camera.film_width * row_x, camera.film_height * row_y);
  if (camera.orthographic) {
    return scale;
  }
  const double row_w = glm::length(glm::dvec3(m[0][3], m[1][3], m[2][3]));
  return scale / std::max(distance * row_w, 1e-12);
}

double distance_to_segment(glm::dvec3 point, glm::dvec3 a, glm::dvec3 b) {
  const glm::dvec3 along = b - a;
  const double length_squared = glm::dot(along, along);
  double t = 0.0;
  if (length_squared > 0.0) {
    t = std::clamp(glm::dot(point - a, along) / length_squared, 0.0, 1.0);
  }
  return glm::length(point - (a + along * t));
}

std::uint64_t segments_for(double pixels, double rate) {
  const double segments = std::ceil(pixels / rate);
  if (!(segments >= 1.0)) {
    return 1u;
  }
  return static_cast<std::uint64_t>(std::min(segments, 1e12));
}

class PlanBuilder final {
 public:
  PlanBuilder(const DicingInput& input, float rate) : input_(input), rate_(rate) {}

  DicingPlan build();

 private:
  EdgeMeasure measure(std::uint32_t triangle, glm::vec3 from, glm::vec3 to) const;
  std::uint32_t add_edge(HostEdge edge);
  bool needs_split(std::uint32_t edge) const;
  void split_edge(std::uint32_t edge);
  std::uint32_t add_internal_edge(std::uint32_t triangle, PatchCorner from, PatchCorner to,
                                  std::uint32_t generation);
  PatchEdge half(PatchEdge edge, bool first) const;
  void process(std::uint32_t triangle, std::array<PatchCorner, 3> corners,
               std::array<PatchEdge, 3> edges, std::uint32_t depth);
  void emit(std::uint32_t triangle, const std::array<PatchCorner, 3>& corners,
            const std::array<PatchEdge, 3>& edges);
  void weld_corners(std::vector<bool>& degenerate);
  void build_base_edges(const std::vector<bool>& degenerate, std::vector<PatchEdge>& base_edges);
  void finish();

  const DicingInput& input_;
  float rate_;
  DicingPlan plan_;
  std::vector<HostEdge> edges_;
};

EdgeMeasure PlanBuilder::measure(std::uint32_t triangle, glm::vec3 from, glm::vec3 to) const {
  const glm::dvec3 local_a(dicing_base_position(input_, triangle, from));
  const glm::dvec3 local_b(dicing_base_position(input_, triangle, to));
  const glm::dvec3 camera_position(input_.camera.position);
  const double rate = rate_;
  EdgeMeasure result{};
  const auto measure_instance = [&](const glm::dmat4& world_from_local) {
    const glm::dvec3 a(world_from_local * glm::dvec4(local_a, 1.0));
    const glm::dvec3 b(world_from_local * glm::dvec4(local_b, 1.0));
    const double visible = visible_pixel_length(input_.camera, rate, a, b);
    if (visible >= 0.0) {
      const std::uint64_t wants = segments_for(visible, rate);
      result.wants = std::max(result.wants, wants);
      result.splittable = result.splittable || wants > input_.max_segments;
      return;
    }
    const double distance = distance_to_segment(camera_position, a, b);
    const double pixels = glm::length(b - a) * pixels_per_unit(input_.camera, distance);
    result.wants = std::max(result.wants, segments_for(pixels, rate * input_.offscreen_scale));
  };
  if (input_.world_from_local.empty()) {
    measure_instance(glm::dmat4(1.0));
  }
  for (const glm::mat4& world_from_local : input_.world_from_local) {
    measure_instance(glm::dmat4(world_from_local));
  }
  return result;
}

std::uint32_t PlanBuilder::add_edge(HostEdge edge) {
  const EdgeMeasure measured = measure(edge.triangle, edge.start_barycentric, edge.end_barycentric);
  edge.wants = measured.wants;
  edge.splittable = measured.splittable;
  edges_.push_back(edge);
  return static_cast<std::uint32_t>(edges_.size() - 1u);
}

// Depends only on the edge, so every patch on it agrees.
bool PlanBuilder::needs_split(std::uint32_t edge) const {
  return edges_[edge].splittable && edges_[edge].generation < kMaxSplitGeneration;
}

void PlanBuilder::split_edge(std::uint32_t edge_index) {
  if (edges_[edge_index].children[0] != kNoEdge) {
    return;
  }
  const HostEdge edge = edges_[edge_index];
  const glm::vec3 middle = (edge.start_barycentric + edge.end_barycentric) * 0.5f;
  DicingCorner corner{};
  corner.triangle = edge.triangle;
  corner.barycentric = middle;
  corner.side_first = static_cast<std::uint32_t>(plan_.sides.size());
  corner.side_count = edge.side_count;
  for (std::uint32_t side = 0; side < edge.side_count; ++side) {
    const DicingSide source = plan_.sides[edge.side_first + side];
    const glm::vec3 point = (source.start + source.end) * 0.5f;
    plan_.sides.push_back(DicingSide{source.triangle, point, point});
  }
  const auto midpoint = static_cast<std::uint32_t>(plan_.corners.size());
  plan_.corners.push_back(corner);

  std::array<std::uint32_t, 2> children{};
  for (std::uint32_t child = 0; child < 2u; ++child) {
    HostEdge part = edge;
    part.children = {kNoEdge, kNoEdge};
    part.generation = edge.generation + 1u;
    part.start = child == 0u ? edge.start : midpoint;
    part.end = child == 0u ? midpoint : edge.end;
    part.start_barycentric = child == 0u ? edge.start_barycentric : middle;
    part.end_barycentric = child == 0u ? middle : edge.end_barycentric;
    part.side_first = static_cast<std::uint32_t>(plan_.sides.size());
    for (std::uint32_t side = 0; side < edge.side_count; ++side) {
      const DicingSide source = plan_.sides[edge.side_first + side];
      const glm::vec3 point = (source.start + source.end) * 0.5f;
      const DicingSide part_side = child == 0u ? DicingSide{source.triangle, source.start, point}
                                               : DicingSide{source.triangle, point, source.end};
      plan_.sides.push_back(part_side);
    }
    children[child] = add_edge(part);
  }
  edges_[edge_index].children = children;
  edges_[edge_index].midpoint = midpoint;
}

std::uint32_t PlanBuilder::add_internal_edge(std::uint32_t triangle, PatchCorner from, PatchCorner to,
                                             std::uint32_t generation) {
  HostEdge edge{};
  edge.start = from.id;
  edge.end = to.id;
  edge.triangle = triangle;
  edge.local_edge = kDicingInternalEdge;
  edge.start_barycentric = from.barycentric;
  edge.end_barycentric = to.barycentric;
  edge.side_first = static_cast<std::uint32_t>(plan_.sides.size());
  edge.side_count = 1u;
  edge.generation = generation;
  plan_.sides.push_back(DicingSide{triangle, from.barycentric, to.barycentric});
  return add_edge(edge);
}

// The half of a split patch edge next to its first (or second) patch corner.
PatchEdge PlanBuilder::half(PatchEdge edge, bool first) const {
  const HostEdge& host = edges_[edge.edge];
  if (!edge.reversed) {
    return {host.children[first ? 0 : 1], false};
  }
  return {host.children[first ? 1 : 0], true};
}

void PlanBuilder::process(std::uint32_t triangle, std::array<PatchCorner, 3> corners,
                          std::array<PatchEdge, 3> edges, std::uint32_t depth) {
  std::array<bool, 3> split{};
  std::uint32_t split_count = 0;
  for (std::uint32_t k = 0; k < 3u; ++k) {
    split[k] = needs_split(edges[k].edge);
    if (split[k]) {
      split_edge(edges[k].edge);
      ++split_count;
    }
  }
  if (split_count == 0u) {
    emit(triangle, corners, edges);
    return;
  }
  // Rotate so the split edges come first: one split -> edge 0; two -> edges 0 and 1.
  std::uint32_t rotation = 0;
  if (split_count == 1u) {
    rotation = split[0] ? 0u : (split[1] ? 1u : 2u);
  } else if (split_count == 2u) {
    const std::uint32_t unsplit = !split[0] ? 0u : (!split[1] ? 1u : 2u);
    rotation = (unsplit + 1u) % 3u;
  }
  std::array<PatchCorner, 3> p{};
  std::array<PatchEdge, 3> e{};
  for (std::uint32_t k = 0; k < 3u; ++k) {
    p[k] = corners[(k + rotation) % 3u];
    e[k] = edges[(k + rotation) % 3u];
  }
  const auto mid = [&](std::uint32_t k) {
    return PatchCorner{edges_[e[k].edge].midpoint, (p[k].barycentric + p[(k + 1u) % 3u].barycentric) * 0.5f};
  };
  const auto forward = [](std::uint32_t edge) { return PatchEdge{edge, false}; };
  const auto backward = [](std::uint32_t edge) { return PatchEdge{edge, true}; };
  const std::uint32_t generation = depth + 1u;
  const std::uint32_t next = depth + 1u;

  if (split_count == 1u) {
    const PatchCorner m0 = mid(0);
    const std::uint32_t inner = add_internal_edge(triangle, m0, p[2], generation);
    process(triangle, {p[0], m0, p[2]}, {half(e[0], true), forward(inner), e[2]}, next);
    process(triangle, {m0, p[1], p[2]}, {half(e[0], false), e[1], backward(inner)}, next);
    return;
  }
  if (split_count == 2u) {
    const PatchCorner m0 = mid(0);
    const PatchCorner m1 = mid(1);
    const std::uint32_t cut = add_internal_edge(triangle, m1, m0, generation);
    process(triangle, {m0, p[1], m1}, {half(e[0], false), half(e[1], true), forward(cut)}, next);
    // The quad p0, m0, m1, p2 is cut along its shorter diagonal.
    const auto position = [&](const PatchCorner& corner) {
      return dicing_base_position(input_, triangle, corner.barycentric);
    };
    const float diagonal_a = glm::length(position(m1) - position(p[0]));
    const float diagonal_b = glm::length(position(p[2]) - position(m0));
    if (diagonal_a <= diagonal_b) {
      const std::uint32_t diagonal = add_internal_edge(triangle, m1, p[0], generation);
      process(triangle, {p[0], m0, m1}, {half(e[0], true), backward(cut), forward(diagonal)}, next);
      process(triangle, {p[0], m1, p[2]}, {backward(diagonal), half(e[1], false), e[2]}, next);
    } else {
      const std::uint32_t diagonal = add_internal_edge(triangle, m0, p[2], generation);
      process(triangle, {p[0], m0, p[2]}, {half(e[0], true), forward(diagonal), e[2]}, next);
      process(triangle, {m0, m1, p[2]}, {backward(cut), half(e[1], false), backward(diagonal)}, next);
    }
    return;
  }
  const PatchCorner m0 = mid(0);
  const PatchCorner m1 = mid(1);
  const PatchCorner m2 = mid(2);
  const std::uint32_t inner_a = add_internal_edge(triangle, m0, m2, generation);
  const std::uint32_t inner_b = add_internal_edge(triangle, m0, m1, generation);
  const std::uint32_t inner_c = add_internal_edge(triangle, m2, m1, generation);
  process(triangle, {p[0], m0, m2}, {half(e[0], true), forward(inner_a), half(e[2], false)}, next);
  process(triangle, {m0, p[1], m1}, {half(e[0], false), half(e[1], true), backward(inner_b)}, next);
  process(triangle, {m2, m1, p[2]}, {forward(inner_c), half(e[1], false), half(e[2], true)}, next);
  process(triangle, {m0, m1, m2}, {forward(inner_b), backward(inner_c), backward(inner_a)}, next);
}

void PlanBuilder::emit(std::uint32_t triangle, const std::array<PatchCorner, 3>& corners,
                       const std::array<PatchEdge, 3>& edges) {
  DicingPatch patch{};
  patch.triangle = triangle;
  for (std::uint32_t k = 0; k < 3u; ++k) {
    patch.corners[k] = corners[k].id;
    patch.corner_barycentrics[k] = corners[k].barycentric;
    patch.edges[k] = edges[k].edge; // host edge index until finish()
    if (edges[k].reversed) {
      patch.reversed_mask |= 1u << k;
    }
  }
  plan_.patches.push_back(patch);
}

// Welds base vertices by exact position (+0 and -0 are one position) and numbers the welded
// corners in order of their lowest base vertex index.
void PlanBuilder::weld_corners(std::vector<bool>& degenerate) {
  const std::uint32_t vertex_count = input_.position_count;
  const auto key = [&](std::uint32_t vertex) {
    const glm::vec3 p = input_.positions[vertex];
    const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value == 0.0f ? 0.0f : value); };
    return std::make_tuple(bits(p.x), bits(p.y), bits(p.z), vertex);
  };
  std::vector<std::uint32_t> order(vertex_count);
  for (std::uint32_t vertex = 0; vertex < vertex_count; ++vertex) {
    order[vertex] = vertex;
  }
  std::sort(order.begin(), order.end(), [&](std::uint32_t a, std::uint32_t b) { return key(a) < key(b); });
  std::vector<std::uint32_t> representative(vertex_count);
  for (std::uint32_t index = 0; index < vertex_count; ++index) {
    const bool same = index > 0u && std::get<0>(key(order[index])) == std::get<0>(key(order[index - 1u])) &&
                      std::get<1>(key(order[index])) == std::get<1>(key(order[index - 1u])) &&
                      std::get<2>(key(order[index])) == std::get<2>(key(order[index - 1u]));
    representative[order[index]] = same ? representative[order[index - 1u]] : order[index];
  }
  plan_.welded_vertex.assign(vertex_count, 0u);
  std::uint32_t next = 0;
  for (std::uint32_t vertex = 0; vertex < vertex_count; ++vertex) {
    const std::uint32_t first = representative[vertex];
    plan_.welded_vertex[vertex] = first == vertex ? next++ : plan_.welded_vertex[first];
  }
  plan_.corners.assign(next, DicingCorner{});

  const std::uint32_t triangle_count = input_.index_count / 3u;
  degenerate.assign(triangle_count, false);
  // (welded corner, base vertex, triangle, local corner) of every used triangle corner.
  std::vector<std::array<std::uint32_t, 4>> uses;
  uses.reserve(static_cast<std::size_t>(triangle_count) * 3u);
  for (std::uint32_t triangle = 0; triangle < triangle_count; ++triangle) {
    std::array<std::uint32_t, 3> welded{};
    for (std::uint32_t k = 0; k < 3u; ++k) {
      welded[k] = plan_.welded_vertex[input_.indices[triangle * 3u + k]];
    }
    degenerate[triangle] = welded[0] == welded[1] || welded[1] == welded[2] || welded[2] == welded[0];
    if (degenerate[triangle]) {
      continue;
    }
    for (std::uint32_t k = 0; k < 3u; ++k) {
      uses.push_back({welded[k], input_.indices[triangle * 3u + k], triangle, k});
    }
  }
  std::sort(uses.begin(), uses.end());
  for (std::size_t index = 0; index < uses.size(); ++index) {
    const auto& use = uses[index];
    DicingCorner& corner = plan_.corners[use[0]];
    if (corner.triangle == kDicingNoTriangle) {
      corner.triangle = use[2];
      corner.barycentric = unit_barycentric(use[3]);
      corner.side_first = static_cast<std::uint32_t>(plan_.sides.size());
    }
    // One side per distinct base vertex at the position: its lowest triangle.
    if (index > 0u && uses[index - 1u][0] == use[0] && uses[index - 1u][1] == use[1]) {
      continue;
    }
    plan_.sides.push_back(DicingSide{use[2], unit_barycentric(use[3]), unit_barycentric(use[3])});
    ++corner.side_count;
  }
}

// Base edges keyed by welded corner pairs; the lowest triangle on an edge is canonical and
// fixes its direction.
void PlanBuilder::build_base_edges(const std::vector<bool>& degenerate, std::vector<PatchEdge>& base_edges) {
  const auto triangle_count = static_cast<std::uint32_t>(degenerate.size());
  base_edges.assign(static_cast<std::size_t>(triangle_count) * 3u, PatchEdge{});
  // (low corner, high corner, triangle, local edge)
  std::vector<std::array<std::uint32_t, 4>> uses;
  uses.reserve(static_cast<std::size_t>(triangle_count) * 3u);
  const auto welded = [&](std::uint32_t triangle, std::uint32_t k) {
    return plan_.welded_vertex[input_.indices[triangle * 3u + k % 3u]];
  };
  for (std::uint32_t triangle = 0; triangle < triangle_count; ++triangle) {
    if (degenerate[triangle]) {
      continue;
    }
    for (std::uint32_t k = 0; k < 3u; ++k) {
      const std::uint32_t a = welded(triangle, k);
      const std::uint32_t b = welded(triangle, k + 1u);
      uses.push_back({std::min(a, b), std::max(a, b), triangle, k});
    }
  }
  std::sort(uses.begin(), uses.end());
  std::size_t begin = 0;
  while (begin < uses.size()) {
    std::size_t end = begin + 1u;
    while (end < uses.size() && uses[end][0] == uses[begin][0] && uses[end][1] == uses[begin][1]) {
      ++end;
    }
    HostEdge edge{};
    edge.triangle = uses[begin][2];
    edge.local_edge = uses[begin][3];
    edge.start = welded(edge.triangle, edge.local_edge);
    edge.end = welded(edge.triangle, edge.local_edge + 1u);
    edge.start_barycentric = unit_barycentric(edge.local_edge);
    edge.end_barycentric = unit_barycentric((edge.local_edge + 1u) % 3u);
    edge.second_triangle = end - begin > 1u ? uses[begin + 1u][2] : kDicingNoTriangle;
    edge.side_first = static_cast<std::uint32_t>(plan_.sides.size());
    edge.side_count = static_cast<std::uint32_t>(end - begin);
    const auto edge_index = static_cast<std::uint32_t>(edges_.size());
    for (std::size_t use = begin; use < end; ++use) {
      const std::uint32_t triangle = uses[use][2];
      const std::uint32_t k = uses[use][3];
      const bool reversed = welded(triangle, k) != edge.start;
      const glm::vec3 from = unit_barycentric(k);
      const glm::vec3 to = unit_barycentric((k + 1u) % 3u);
      plan_.sides.push_back(DicingSide{triangle, reversed ? to : from, reversed ? from : to});
      base_edges[static_cast<std::size_t>(triangle) * 3u + k] = PatchEdge{edge_index, reversed};
    }
    add_edge(edge);
    begin = end;
  }
}

// Final factors, device edge order and the prefix offsets of points and micro-triangles.
void PlanBuilder::finish() {
  std::vector<std::uint32_t> device_edge(edges_.size(), kNoEdge);
  plan_.edge_point_offset = static_cast<std::uint32_t>(plan_.corners.size());
  std::uint64_t point = plan_.edge_point_offset;
  for (std::size_t index = 0; index < edges_.size(); ++index) {
    const HostEdge& host = edges_[index];
    if (host.children[0] != kNoEdge) {
      continue;
    }
    DicingEdge edge{};
    edge.factor = static_cast<std::uint32_t>(std::clamp<std::uint64_t>(host.wants, 1u, input_.max_segments));
    edge.first_point = static_cast<std::uint32_t>(std::min<std::uint64_t>(point, 0xffffffffu));
    edge.start_vertex = host.start;
    edge.end_vertex = host.end;
    edge.triangle = host.triangle;
    edge.local_edge = host.local_edge;
    edge.second_triangle = host.second_triangle;
    edge.side_first = host.side_first;
    edge.side_count = host.side_count;
    edge.start_barycentric = host.start_barycentric;
    edge.end_barycentric = host.end_barycentric;
    point += edge.factor - 1u;
    device_edge[index] = static_cast<std::uint32_t>(plan_.edges.size());
    plan_.edges.push_back(edge);
  }
  std::uint64_t triangle_offset = 0;
  const std::uint64_t interior_offset = point;
  for (DicingPatch& patch : plan_.patches) {
    patch.level = 1u;
    for (std::uint32_t k = 0; k < 3u; ++k) {
      patch.edges[k] = device_edge[patch.edges[k]];
      patch.edge_factors[k] = plan_.edges[patch.edges[k]].factor;
      patch.level = std::max(patch.level, patch.edge_factors[k]);
    }
    patch.first_interior = static_cast<std::uint32_t>(std::min<std::uint64_t>(point, 0xffffffffu));
    patch.first_triangle = static_cast<std::uint32_t>(std::min<std::uint64_t>(triangle_offset, 0xffffffffu));
    point += micro_vertex_count(patch);
    triangle_offset += micro_triangle_count(patch);
  }
  plan_.interior_point_offset = static_cast<std::uint32_t>(std::min<std::uint64_t>(interior_offset, 0xffffffffu));
  plan_.micro_vertex_count = point;
  plan_.micro_triangle_count = triangle_offset;
  constexpr std::uint64_t id_limit = 0xffffffffull;
  if (point > id_limit || triangle_offset > id_limit) {
    plan_.estimated_bytes = std::numeric_limits<std::uint64_t>::max(); // ids would overflow
    return;
  }
  plan_.estimated_bytes = point * input_.bytes_per_micro_vertex + triangle_offset * input_.bytes_per_micro_triangle +
                          plan_.corners.size() * sizeof(DicingCorner) + plan_.sides.size() * sizeof(DicingSide) +
                          plan_.edges.size() * sizeof(DicingEdge) + plan_.patches.size() * sizeof(DicingPatch);
}

DicingPlan PlanBuilder::build() {
  plan_.requested_rate = rate_;
  plan_.effective_rate = rate_;
  std::vector<bool> degenerate;
  weld_corners(degenerate);
  std::vector<PatchEdge> base_edges;
  build_base_edges(degenerate, base_edges);
  for (std::uint32_t triangle = 0; triangle < degenerate.size(); ++triangle) {
    if (degenerate[triangle]) {
      continue;
    }
    std::array<PatchCorner, 3> corners{};
    std::array<PatchEdge, 3> edges{};
    for (std::uint32_t k = 0; k < 3u; ++k) {
      corners[k] = PatchCorner{plan_.welded_vertex[input_.indices[triangle * 3u + k]], unit_barycentric(k)};
      edges[k] = base_edges[static_cast<std::size_t>(triangle) * 3u + k];
    }
    process(triangle, corners, edges, 0u);
  }
  finish();
  return std::move(plan_);
}

DicingPlan plan_at(const DicingInput& input, float rate) {
  return PlanBuilder(input, rate).build();
}

} // namespace

DicingView DicingPlan::view() const {
  DicingView result{};
  result.corners = corners.data();
  result.sides = sides.data();
  result.edges = edges.data();
  result.patches = patches.data();
  result.corner_count = static_cast<std::uint32_t>(corners.size());
  result.edge_count = static_cast<std::uint32_t>(edges.size());
  result.patch_count = static_cast<std::uint32_t>(patches.size());
  result.edge_point_offset = edge_point_offset;
  result.interior_point_offset = interior_point_offset;
  return result;
}

glm::vec3 dicing_base_position(const DicingInput& input, std::uint32_t triangle, glm::vec3 barycentric) {
  const std::uint32_t* corner = input.indices + static_cast<std::size_t>(triangle) * 3u;
  return input.positions[corner[0]] * barycentric.x + input.positions[corner[1]] * barycentric.y +
         input.positions[corner[2]] * barycentric.z;
}

// Plans at the requested rate; when the estimate exceeds the budget, finds the smallest
// uniform rate multiplier that fits (doubling, then bisection to 1 %).
DicingPlan plan_dicing(const DicingInput& input) {
  const float requested = std::max(input.rate, 1e-3f);
  DicingPlan plan = plan_at(input, requested);
  if (plan.estimated_bytes <= input.byte_budget) {
    return plan;
  }
  double too_fine = 1.0;
  double coarse = 2.0;
  DicingPlan fitting = plan_at(input, static_cast<float>(requested * coarse));
  for (int attempt = 0; attempt < 40 && fitting.estimated_bytes > input.byte_budget; ++attempt) {
    if (fitting.micro_triangle_count == fitting.patches.size()) {
      break; // one segment per edge already
    }
    too_fine = coarse;
    coarse *= 2.0;
    fitting = plan_at(input, static_cast<float>(requested * coarse));
  }
  if (fitting.estimated_bytes <= input.byte_budget) {
    while (coarse / too_fine > 1.01) {
      const double middle = std::sqrt(coarse * too_fine);
      DicingPlan candidate = plan_at(input, static_cast<float>(requested * middle));
      if (candidate.estimated_bytes <= input.byte_budget) {
        coarse = middle;
        fitting = std::move(candidate);
      } else {
        too_fine = middle;
      }
    }
  } else {
    fitting.fits = false;
  }
  fitting.requested_rate = requested;
  fitting.effective_rate = static_cast<float>(requested * coarse);
  fitting.limited_by_memory = true;
  return fitting;
}

DicingMicroMesh expand_dicing(const DicingPlan& plan) {
  DicingMicroMesh mesh{};
  const DicingView view = plan.view();
  mesh.vertices.resize(plan.micro_vertex_count);
  for (std::uint64_t id = 0; id < plan.micro_vertex_count; ++id) {
    mesh.vertices[id] = describe_micro_vertex(view, static_cast<std::uint32_t>(id));
  }
  mesh.indices.reserve(plan.micro_triangle_count * 3u);
  mesh.triangle_patch.reserve(plan.micro_triangle_count);
  for (std::uint32_t patch_index = 0; patch_index < view.patch_count; ++patch_index) {
    const DicingPatch& patch = plan.patches[patch_index];
    const std::uint32_t count = micro_triangle_count(patch);
    for (std::uint32_t local = 0; local < count; ++local) {
      const glm::uvec3 triangle = micro_triangle(view, patch, local);
      mesh.indices.push_back(triangle.x);
      mesh.indices.push_back(triangle.y);
      mesh.indices.push_back(triangle.z);
      mesh.triangle_patch.push_back(patch_index);
    }
  }
  return mesh;
}

} // namespace vecto::solid
