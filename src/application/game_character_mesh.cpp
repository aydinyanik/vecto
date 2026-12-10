// GAME-010: Weighted Rig Bindings in a Game Character export. The planner step reports
// every Rig Binding that reaches an exported part; after the atlas, each part a Weighted
// binding moves becomes a render mesh with sampled weights and bind matrices; the
// conformance reference maps each render vertex with Vecto's own Weighted mapping
// (map_rig_binding), and records the outline Vecto draws (the evaluated scene's paths).
#include "vecto/application/game_character_mesh.hpp"

#include "vecto/application/game_character_live_mesh.hpp"  // GAME-011
#include "vecto/application/game_character_curve_follow.hpp"  // GAME-014
#include "../modifiers/rig_binding_map.hpp"
#include "vecto/application/output.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/rig_binding_weights.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <unordered_map>

namespace vecto::application {
namespace {
using core::AffineTransform;
using core::Document;
using core::Point;
using core::Uuid;
using Status = GameCharacterStatus;

constexpr double kPi = 3.14159265358979323846;

AffineTransform translation(Point offset) { return {1, 0, 0, 1, offset.x, offset.y}; }

// A node's runtime frame in document world space (game_character_atlas.cpp node_frame).
std::optional<AffineTransform> node_frame(const Document& document, const GameCharacterNode& node) {
  const auto world = document.world_matrix(node.id);
  if (!world) return std::nullopt;
  return core::compose(*world, translation(node.origin));
}

GameCharacterRow* row_of(GameCharacterPlan& plan, const Uuid& id) {
  const auto found = std::ranges::find(plan.rows, id.text(), &GameCharacterRow::id);
  return found == plan.rows.end() ? nullptr : &*found;
}

void refuse(GameCharacterPlan& plan, const Uuid& id, std::string reason) {
  if (auto* row = row_of(plan, id); row && row->status != Status::refused) {
    row->status = Status::refused;
    row->reason = std::move(reason);
  }
}

const core::BendIntent* active_binding(const Document& document, const Uuid& id) {
  const auto* bend = document.find_bend(id);
  if (!bend || bend->kind != core::DeformerKind::rig_binding) return nullptr;
  if (document.visibility_of(id) == core::Visibility::off || document.enabled_of(id) == false) return nullptr;
  return bend;
}

// The binding's problem for export, or empty when it exports Live.
std::string binding_problem(const core::RigBindingIntent& rig, const std::map<std::string, std::size_t>& nodes) {
  // GAME-014: Curve Follow exports Live (game_character_curve_follow.cpp) and Delta Mush as
  // corrections (game_character_delta_mush.cpp); neither is refused here any more.
  if (!rig.weights) return "This binding has no weights. Rebind the artwork.";
  for (const auto& bone : rig.route)
    if (!nodes.contains(bone.bone.text()))
      return "A Bone of this binding is not part of the Game Character. Move the Bone into it or exclude the binding.";
  return {};
}

}  // namespace

void plan_game_character_bindings(const Document& document, GameCharacterPlan& plan,
                                  const std::set<std::string>& excluded) {
  std::map<std::string, std::size_t> nodes;
  for (std::size_t n = 0; n < plan.nodes.size(); ++n) nodes[plan.nodes[n].id.text()] = n;

  // Bindings in discovery order and the parts each one reaches: a binding deforms its
  // parent and everything below it, so a part is reached by the bindings among the
  // children of itself and of each ancestor up to the character's root.
  std::vector<Uuid> order;
  std::map<std::string, std::vector<std::size_t>> reached;
  const auto note = [&](const Uuid& binding) {
    if (!reached.contains(binding.text())) {
      reached[binding.text()];
      order.push_back(binding);
    }
  };
  for (std::size_t p = 0; p < plan.parts.size(); ++p) {
    std::vector<Uuid> found;
    for (std::optional<Uuid> at = plan.parts[p].id; at; at = document.parent_of(*at)) {
      if (const auto* children = document.children_of(*at))
        for (const auto& child : *children)
          if (active_binding(document, child)) found.push_back(child);
      if (*at == plan.root) break;
    }
    for (const auto& binding : found) {
      note(binding);
      reached[binding.text()].push_back(p);
    }
    if (found.size() > 1)
      refuse(plan, plan.parts[p].id,
             "This artwork is under more than one Rig Binding; a game character follows one. Remove all but one.");
  }
  // Bindings the planner listed (inside a Group of the character) that reach no part.
  for (const auto& row : plan.rows)
    if (active_binding(document, row.source) && row.id == row.source.text()) note(row.source);

  for (const auto& id : order) {
    const auto& rig = document.find_bend(id)->rig_binding;
    auto* row = row_of(plan, id);
    if (!row) {
      GameCharacterRow value;
      value.id = id.text();
      value.source = id;
      value.name = std::string(document.name_of(id));
      value.excluded = excluded.contains(value.id);
      plan.rows.push_back(std::move(value));
      row = &plan.rows.back();
    }
    row->feature = "Rig Binding";
    // GAME-011: a Mesh binding exports as Live Mesh (game_character_live_mesh.cpp).
    if (rig.method == core::RigBindingMethod::mesh) {
      plan_game_character_live_mesh(document, plan, id, reached[id.text()], nodes, *row);
      continue;
    }
    // GAME-014: a Curve Follow binding exports Live (game_character_curve_follow.cpp).
    if (rig.method == core::RigBindingMethod::curve_follow) {
      plan_game_character_curve_follow(document, plan, id, reached[id.text()], nodes, *row);
      continue;
    }
    const auto problem = binding_problem(rig, nodes);
    GameCharacterBinding binding;
    binding.id = id;
    for (const auto p : reached[id.text()]) {
      const auto* part_row = row_of(plan, plan.parts[p].id);
      if (rig.weights && rig.weights->part(plan.parts[p].id) && part_row && part_row->status != Status::refused)
        binding.parts.push_back(p);
    }
    if (!problem.empty()) {
      row->status = Status::refused;
      row->reason = problem;
      continue;
    }
    if (binding.parts.empty()) {
      row->status = Status::not_in_output;
      row->reason = "Moves no exported artwork: nothing it moves has painted weights.";
      continue;
    }
    row->status = Status::live;
    row->reason = "Weighted: its artwork is drawn as a mesh whose points follow the Bones by the painted weights "
                  "(at most four Bones per point).";
    // GAME-014: with Delta Mush the weights are fitted to Vecto's Delta Mush and corrections added
    // when exported (game_character_corrections.cpp); the drift shows then.
    if (rig.delta_mush && rig.mush_amount > 0) {
      row->status = Status::converted;
      row->reason = "Weighted with Delta Mush: the game moves it with fitted weights plus corrections that follow "
                    "Vecto's Delta Mush. Fitted when you export; the drift shows then.";
      binding.delta_mush = true;
    }
    if (row->excluded) continue;
    for (const auto& bone : rig.route) binding.bones.push_back(nodes.at(bone.bone.text()));
    for (const auto p : binding.parts)
      if (auto* part_row = row_of(plan, plan.parts[p].id)) {
        part_row->feature = "Mesh";
        part_row->reason = "Rendered into the atlas at rest and drawn as a mesh that bends with its Rig Binding; "
                           "strokes bend as an image.";
      }
    plan.bindings.push_back(std::move(binding));
  }
}

namespace {

// Weights of every route Bone at a rest point of the binding space, with the Bones' and
// the binding's Influence folded in (a smaller Influence leaves the share at rest).
class WeightSampler final {
 public:
  WeightSampler(const core::RigBindingIntent& rig, const core::RigPartWeights& part) : rig_(rig), part_(part) {}

  std::vector<double> at(Point rest) const {
    std::vector<double> weights(rig_.route.size(), 0.0);
    if (!core::sample_rig_part_weights(*rig_.weights, part_, rest, weights)) return weights;
    for (std::size_t b = 0; b < weights.size(); ++b) weights[b] *= rig_.route[b].influence * rig_.influence;
    return weights;
  }

 private:
  const core::RigBindingIntent& rig_;
  const core::RigPartWeights& part_;
};

// The trimmed image of a part: alpha lookup and texel-to-binding-space placement.
struct PartImage final {
  const GameCharacterAtlas& atlas;
  const GameCharacterRegion& region;
  AffineTransform to_node{};   // trimmed image texel to the part node's frame
  AffineTransform to_space{};  // the part node's frame to the binding space

  bool opaque(std::uint32_t x, std::uint32_t y) const {
    // GAME-044: the region's own main-Size picture (its page may be any of several).
    if (!region.pixels.empty()) return region.pixels.front()[(std::size_t(y) * region.width + x) * 4 + 3] > 0;
    std::uint32_t px = region.x + x;
    std::uint32_t py = region.y + y;
    if (region.rotated) {
      px = region.x + region.height - 1 - y;
      py = region.y + x;
    }
    return atlas.rgba8[(std::size_t(py) * atlas.width + px) * 4 + 3] > 0;
  }
  // Any texel with alpha in [x0 - 1, x1 + 1) x [y0 - 1, y1 + 1): the filtered edge too.
  bool covers(std::uint32_t x0, std::uint32_t y0, std::uint32_t x1, std::uint32_t y1) const {
    const std::uint32_t left = x0 > 0 ? x0 - 1 : 0, top = y0 > 0 ? y0 - 1 : 0;
    const std::uint32_t right = std::min(x1 + 1, region.width), bottom = std::min(y1 + 1, region.height);
    for (std::uint32_t y = top; y < bottom; ++y)
      for (std::uint32_t x = left; x < right; ++x)
        if (opaque(x, y)) return true;
    return false;
  }
  Point node_point(double x, double y) const { return core::transform_point(to_node, {x, y}); }
  Point space_point(double x, double y) const { return core::transform_point(to_space, node_point(x, y)); }
};

struct Grid final {
  std::uint32_t spacing{};
  std::uint32_t columns{}, rows{};
  std::vector<std::uint32_t> xs, ys;  // grid line positions in texels
  std::vector<bool> kept;             // per cell
};

Grid make_grid(const PartImage& image, std::uint32_t spacing) {
  Grid grid;
  grid.spacing = spacing;
  grid.columns = (image.region.width + spacing - 1) / spacing;
  grid.rows = (image.region.height + spacing - 1) / spacing;
  for (std::uint32_t i = 0; i <= grid.columns; ++i) grid.xs.push_back(std::min(i * spacing, image.region.width));
  for (std::uint32_t j = 0; j <= grid.rows; ++j) grid.ys.push_back(std::min(j * spacing, image.region.height));
  grid.kept.resize(std::size_t(grid.columns) * grid.rows);
  for (std::uint32_t j = 0; j < grid.rows; ++j)
    for (std::uint32_t i = 0; i < grid.columns; ++i)
      grid.kept[std::size_t(j) * grid.columns + i] = image.covers(grid.xs[i], grid.ys[j], grid.xs[i + 1], grid.ys[j + 1]);
  return grid;
}

// Largest difference between a Bone's weight and its linear interpolation over the
// grid's triangles, at cell centres, edge midpoints and triangle centroids.
double interpolation_error(const PartImage& image, const WeightSampler& sampler, const Grid& grid) {
  std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<double>> corners;
  const auto corner = [&](std::uint32_t i, std::uint32_t j) -> const std::vector<double>& {
    auto [found, inserted] = corners.try_emplace({i, j});
    if (inserted) found->second = sampler.at(image.space_point(grid.xs[i], grid.ys[j]));
    return found->second;
  };
  double error = 0;
  const auto check = [&](double x, double y, std::initializer_list<const std::vector<double>*> ends) {
    const auto actual = sampler.at(image.space_point(x, y));
    for (std::size_t b = 0; b < actual.size(); ++b) {
      double mean = 0;
      for (const auto* end : ends) mean += (*end)[b];
      mean /= static_cast<double>(ends.size());
      error = std::max(error, std::abs(mean - actual[b]));
    }
  };
  for (std::uint32_t j = 0; j < grid.rows; ++j)
    for (std::uint32_t i = 0; i < grid.columns; ++i) {
      if (!grid.kept[std::size_t(j) * grid.columns + i]) continue;
      const double x0 = grid.xs[i], x1 = grid.xs[i + 1], y0 = grid.ys[j], y1 = grid.ys[j + 1];
      const auto& tl = corner(i, j);
      const auto& tr = corner(i + 1, j);
      const auto& bl = corner(i, j + 1);
      const auto& br = corner(i + 1, j + 1);
      check((x0 + x1) / 2, (y0 + y1) / 2, {&tl, &br});
      check((x0 + x1) / 2, y0, {&tl, &tr});
      check(x0, (y0 + y1) / 2, {&tl, &bl});
      check((x0 + x1) / 2, y1, {&bl, &br});
      check(x1, (y0 + y1) / 2, {&tr, &br});
      check((2 * x0 + x1) / 3, (y0 + 2 * y1) / 3, {&tl, &bl, &br});
      check((x0 + 2 * x1) / 3, (2 * y0 + y1) / 3, {&tl, &br, &tr});
    }
  return error;
}

std::uint32_t choose_spacing(const PartImage& image, const WeightSampler& sampler) {
  const std::uint32_t longest = std::max(image.region.width, image.region.height);
  const std::uint32_t minimum =
      std::max(kGameCharacterMinimumSpacing, (longest + kGameCharacterMaximumCells - 1) / kGameCharacterMaximumCells);
  std::uint32_t spacing = 1;
  while (spacing < longest) spacing *= 2;
  while (spacing > minimum) {
    if (interpolation_error(image, sampler, make_grid(image, spacing)) <= kGameCharacterWeightTolerance) break;
    spacing = std::max(minimum, spacing / 2);
  }
  return spacing;
}

// Top four Bones of a weight row; the total is kept by scaling the kept weights.
void top_four(const std::vector<double>& weights, std::array<std::size_t, 4>& bones, std::array<double, 4>& kept,
              std::size_t& count) {
  std::vector<std::size_t> order(weights.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) { return weights[a] > weights[b]; });
  double total = 0, chosen = 0;
  for (const double w : weights) total += w;
  count = 0;
  for (const auto b : order) {
    if (count == 4 || !(weights[b] > 0)) break;
    bones[count] = b;
    kept[count] = weights[b];
    chosen += weights[b];
    ++count;
  }
  if (chosen > 0)
    for (std::size_t k = 0; k < count; ++k) kept[k] *= total / chosen;
}

bool near_identity(const AffineTransform& m, double extent) {
  constexpr double kLinear = 1e-6;
  const double move = 1e-6 * std::max(1.0, extent);
  return std::abs(m.a - 1) <= kLinear && std::abs(m.b) <= kLinear && std::abs(m.c) <= kLinear &&
      std::abs(m.d - 1) <= kLinear && std::abs(m.tx) <= move && std::abs(m.ty) <= move;
}

// Rotation and uniform scale only (no stretch across, no shear).
bool similarity(const AffineTransform& m) {
  const double x = std::hypot(m.a, m.b), y = std::hypot(m.c, m.d);
  const double scale = std::max({x, y, 1e-12});
  return std::abs(x - y) <= 1e-6 * scale && std::abs(m.a * m.c + m.b * m.d) <= 1e-6 * scale * scale;
}

std::array<float, 6> as_floats(const AffineTransform& m) {
  return {static_cast<float>(m.a), static_cast<float>(m.b), static_cast<float>(m.c),
          static_cast<float>(m.d), static_cast<float>(m.tx), static_cast<float>(m.ty)};
}

GameCharacterMesh build_mesh(const PartImage& image, const WeightSampler& sampler,
                             const std::vector<AffineTransform>& binds, std::uint32_t spacing) {
  GameCharacterMesh mesh;
  mesh.spacing = spacing;
  const auto grid = make_grid(image, spacing);
  std::vector<std::uint32_t> index((grid.columns + 1) * std::size_t(grid.rows + 1), 0xFFFFFFFFu);
  std::vector<std::uint32_t> uses(binds.size(), 0);
  std::vector<std::vector<double>> rows;
  const auto vertex = [&](std::uint32_t i, std::uint32_t j) {
    auto& slot = index[std::size_t(j) * (grid.columns + 1) + i];
    if (slot != 0xFFFFFFFFu) return slot;
    slot = static_cast<std::uint32_t>(mesh.vertices.size());
    const double u = grid.xs[i], v = grid.ys[j];
    const auto node = image.node_point(u, v);
    // The file holds 32-bit floats: the rest point the reference maps comes from them.
    const std::array<float, 4> stored{static_cast<float>(node.x), static_cast<float>(node.y), static_cast<float>(u),
                                      static_cast<float>(v)};
    mesh.vertices.push_back(stored);
    const auto rest = core::transform_point(image.to_space, {stored[0], stored[1]});
    mesh.rest.push_back(rest);
    rows.push_back(sampler.at(rest));
    return slot;
  };
  for (std::uint32_t j = 0; j < grid.rows; ++j)
    for (std::uint32_t i = 0; i < grid.columns; ++i) {
      if (!grid.kept[std::size_t(j) * grid.columns + i]) continue;
      const auto tl = vertex(i, j), bl = vertex(i, j + 1), br = vertex(i + 1, j + 1), tr = vertex(i + 1, j);
      // As region quads: top-left, bottom-left, bottom-right, then top-left, bottom-right, top-right.
      mesh.triangles.push_back({tl, bl, br});
      mesh.triangles.push_back({tl, br, tr});
    }
  // Influences: the four strongest Bones; then only the Bones some vertex uses are kept.
  std::vector<std::array<std::size_t, 4>> chosen(rows.size());
  std::vector<std::array<double, 4>> amounts(rows.size());
  std::vector<std::size_t> counts(rows.size());
  for (std::size_t v = 0; v < rows.size(); ++v) {
    top_four(rows[v], chosen[v], amounts[v], counts[v]);
    for (std::size_t k = 0; k < counts[v]; ++k) ++uses[chosen[v][k]];
  }
  std::vector<std::uint8_t> remap(binds.size(), 0xFF);
  for (std::size_t b = 0; b < binds.size(); ++b)
    if (uses[b] > 0) {
      remap[b] = static_cast<std::uint8_t>(mesh.bones.size());
      mesh.bones.push_back(b);  // route index for now; the caller turns it into a plan node
      mesh.binds.push_back(as_floats(binds[b]));
    }
  if (mesh.bones.empty()) return mesh;  // nothing moves it: a mesh on its node without weights
  for (std::size_t v = 0; v < rows.size(); ++v) {
    std::array<std::uint8_t, 4> influence{0xFF, 0xFF, 0xFF, 0xFF};
    std::array<float, 4> weight{0, 0, 0, 0};
    double total = 0;
    for (std::size_t k = 0; k < counts[v]; ++k) {
      influence[k] = remap[chosen[v][k]];
      weight[k] = static_cast<float>(amounts[v][k]);
      total += weight[k];
    }
    // 32-bit rounding must not push the total past 1.
    if (total > 1)
      for (std::size_t k = 0; k < counts[v]; ++k) weight[k] = static_cast<float>(weight[k] / total);
    mesh.influences.push_back(influence);
    mesh.weights.push_back(weight);
  }
  return mesh;
}

// Chord of the rest outline (units): straight edges get points along them, so the mesh
// carries them through the bend. Drawn outlines flatten each evaluated cubic in kDrawnSteps.
constexpr double kRestChord = 1.0;
constexpr double kDrawnChord = 0.0;
constexpr int kDrawnSteps = 8;

// The contours of every draw item of a part (its own and its descendants'), flattened and
// mapped by `to_output` from document world space. With a positive `chord` every piece is
// split so that no step exceeds it; otherwise lines stay whole and curves take kDrawnSteps.
std::vector<std::vector<Point>> part_outline(const core::EvaluatedScene& scene, const Document& document,
                                             const Uuid& part, const AffineTransform& to_output, double chord) {
  std::vector<std::vector<Point>> contours;
  for (const auto& item : scene.items.view()) {
    if (!item.path) continue;
    bool inside = false;
    for (std::optional<Uuid> at = item.owner; at && !inside; at = document.parent_of(*at)) inside = *at == part;
    if (!inside) continue;
    const auto map = core::compose(to_output, item.world_matrix);
    std::vector<Point> contour;
    Point current{}, start{};
    const auto finish = [&] {
      if (contour.size() >= 2) contours.push_back(std::move(contour));
      contour.clear();
    };
    const auto piece = [&](const auto& at, double length) {
      const int steps = chord > 0 ? std::clamp(static_cast<int>(std::ceil(length / chord)), 1, 4096) : kDrawnSteps;
      for (int step = 1; step <= steps; ++step) contour.push_back(core::transform_point(map, at(double(step) / steps)));
    };
    for (const auto& element : item.path->elements) {
      const auto& p = element.points;
      switch (element.verb) {
        case core::PathVerb::move:
          finish();
          current = start = p[0];
          contour.push_back(core::transform_point(map, current));
          break;
        case core::PathVerb::line: {
          const Point a = current, b = p[0];
          if (chord > 0) piece([&](double t) { return Point{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; },
                               std::hypot(b.x - a.x, b.y - a.y));
          else contour.push_back(core::transform_point(map, b));
          current = b;
          break;
        }
        case core::PathVerb::quadratic:
        case core::PathVerb::cubic: {
          const bool cubic = element.verb == core::PathVerb::cubic;
          const Point a = current, c1 = p[0], c2 = cubic ? p[1] : p[0], e = cubic ? p[2] : p[1];
          const double length = std::hypot(c1.x - a.x, c1.y - a.y) + std::hypot(c2.x - c1.x, c2.y - c1.y) +
              std::hypot(e.x - c2.x, e.y - c2.y);
          piece([&](double t) {
            const double u = 1 - t;
            if (!cubic) return Point{u * u * a.x + 2 * u * t * c1.x + t * t * e.x, u * u * a.y + 2 * u * t * c1.y + t * t * e.y};
            return Point{u * u * u * a.x + 3 * u * u * t * c1.x + 3 * u * t * t * c2.x + t * t * t * e.x,
                         u * u * u * a.y + 3 * u * u * t * c1.y + 3 * u * t * t * c2.y + t * t * t * e.y};
          }, length);
          current = e;
          break;
        }
        case core::PathVerb::close:
          if (chord > 0 && (current.x != start.x || current.y != start.y)) {
            const Point a = current, b = start;
            piece([&](double t) { return Point{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; },
                  std::hypot(b.x - a.x, b.y - a.y));
          }
          current = start;
          finish();
          break;
      }
    }
    finish();
  }
  return contours;
}

std::vector<std::vector<double>> flat(const std::vector<std::vector<Point>>& contours) {
  std::vector<std::vector<double>> out;
  for (const auto& contour : contours) {
    std::vector<double> row;
    for (const auto& point : contour) {
      row.push_back(point.x);
      row.push_back(point.y);
    }
    out.push_back(std::move(row));
  }
  return out;
}

}  // namespace

void build_game_character_meshes(GameCharacterSnapshot& snapshot, GameCharacterPlan& plan, GameCharacterAtlas& atlas,
                                 std::stop_token stop) {
  const auto& document = snapshot.rest.document;
  const double scale = core::game_character_page_scale(plan.settings);  // GAME-044: the main Size
  std::optional<core::EvaluatedScene> rest_scene;
  for (std::size_t b = 0; b < plan.bindings.size(); ++b) {
    if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
    const auto& binding = plan.bindings[b];
    // GAME-011: a Live Mesh binding carries its solve mesh (game_character_live_mesh.cpp).
    if (binding.live_mesh) {
      build_game_character_live_mesh(snapshot, plan, atlas, b, rest_scene, stop);
      continue;
    }
    // GAME-014: a Curve Follow binding carries its route (game_character_curve_follow.cpp).
    if (binding.curve_follow) {
      build_game_character_curve_follow(snapshot, plan, atlas, b, rest_scene, stop);
      continue;
    }
    const auto* bend = document.find_bend(binding.id);
    const auto world = document.world_matrix(binding.id);
    const auto inverse_world = world ? core::inverse(*world) : std::nullopt;
    if (!bend || !inverse_world) {
      refuse(plan, binding.id, "This binding has a scale of zero at rest, so its artwork cannot be placed.");
      continue;
    }
    const auto& rig = bend->rig_binding;
    // Weights are sampled at the rest artwork, so the binding must hold it still at rest.
    std::string problem;
    const auto rest = core::prepare_document_rig_binding(document, rig, binding.id, *inverse_world, problem);
    if (!rest) {
      refuse(plan, binding.id, problem + ".");
      continue;
    }
    double extent = 0;
    for (const auto& bone : rig.route) extent = std::max({extent, std::abs(bone.origin.x), std::abs(bone.origin.y)});
    const bool still = std::ranges::all_of(rest->bone_maps, [&](const auto& m) { return near_identity(m, extent); });
    if (!still) {
      refuse(plan, binding.id, "This binding was captured in another pose than the rest pose, so the game would bend "
                               "its artwork twice. Rebind it at the rest pose.");
      continue;
    }
    // Bone frames in the binding space. Both sides bend with each Bone's whole frame,
    // but Vecto's bind record keeps one rest scale per Bone, so the rest must be uniform.
    std::vector<AffineTransform> bone_frames;
    bool uniform = true;
    for (const auto node : binding.bones) {
      const auto frame = node_frame(document, plan.nodes[node]);
      if (!frame) {
        uniform = false;
        break;
      }
      bone_frames.push_back(*frame);
      uniform = uniform && similarity(core::compose(*inverse_world, *frame));
    }
    if (!uniform) {
      refuse(plan, binding.id, "A Bone of this binding or a Group above it is scaled unevenly at rest, which a game "
                               "bends differently. Use the same Scale X and Y there.");
      continue;
    }
    for (const auto p : binding.parts) {
      const auto& part = plan.parts[p];
      const auto region = std::ranges::find(atlas.regions, p, &GameCharacterRegion::part);
      const auto* weights = rig.weights->part(part.id);
      const auto space = node_frame(document, plan.nodes[part.node]);
      if (region == atlas.regions.end() || !weights || !space) continue;  // draws nothing at rest
      // Trimmed texel (u, v) -> attachment units around the image centre -> the node's frame.
      const double radians = region->rotation * kPi / 180;
      const double cosine = std::cos(radians), sine = std::sin(radians);
      const AffineTransform placement{cosine * region->scale_x, sine * region->scale_x, -sine * region->scale_y,
                                      cosine * region->scale_y, region->center_x, region->center_y};
      const AffineTransform texel{1 / scale, 0, 0, 1 / scale,
                                  (region->offset_x - region->original_width / 2.0) / scale,
                                  (region->offset_y - region->original_height / 2.0) / scale};
      PartImage image{atlas, *region, core::compose(placement, texel), core::compose(*inverse_world, *space)};
      // Bind: the part node's rest frame to each Bone's rest frame.
      std::vector<AffineTransform> binds;
      for (const auto& frame : bone_frames) {
        const auto inverse_bone = core::inverse(frame);
        binds.push_back(inverse_bone ? core::compose(*inverse_bone, *space) : AffineTransform{});
      }
      const WeightSampler sampler(rig, *weights);
      auto mesh = build_mesh(image, sampler, binds, choose_spacing(image, sampler));
      if (mesh.triangles.empty()) continue;
      mesh.part = p;
      mesh.binding = b;
      for (auto& bone : mesh.bones) bone = binding.bones[bone];
      // What Vecto draws at rest, finely flattened, for the drawn-outline comparison.
      if (!rest_scene) rest_scene = evaluate_output(snapshot.rest, stop);
      const auto to_node = core::inverse(*space);
      if (to_node) mesh.outline = part_outline(*rest_scene, document, part.id, *to_node, kRestChord);
      atlas.meshes.push_back(std::move(mesh));
    }
  }
}

const GameCharacterMesh* game_character_mesh_of(const GameCharacterAtlas& atlas, std::size_t part) noexcept {
  const auto found = std::ranges::find(atlas.meshes, part, &GameCharacterMesh::part);
  return found == atlas.meshes.end() ? nullptr : &*found;
}

void add_game_character_mesh_slots(const GameCharacterPlan& plan, const GameCharacterAtlas& atlas,
                                   vecto_runtime::tools::Reference& reference) {
  bool outlines = true;
  for (const auto part : atlas.draw_order)
    if (const auto* mesh = game_character_mesh_of(atlas, part)) {
      reference.mesh_slots.push_back(plan.parts[part].id.text());
      reference.mesh_outlines.push_back(flat(mesh->outline));
      outlines = outlines && !mesh->outline.empty();
    }
  if (!outlines) reference.mesh_outlines.clear();  // a mesh without an outline: no outline measure
}

void add_game_character_mesh_vertices(const Document& sampled, const core::EvaluatedScene& scene,
                                      const GameCharacterPlan& plan, const GameCharacterAtlas& atlas,
                                      const AffineTransform& to_character, vecto_runtime::tools::ReferencePose& pose) {
  for (std::size_t slot = 0; slot < atlas.draw_order.size(); ++slot) {
    const auto* mesh = game_character_mesh_of(atlas, atlas.draw_order[slot]);
    if (!mesh) continue;
    if (slot < pose.corners.size()) pose.corners[slot].reset();
    const auto& binding = plan.bindings[mesh->binding];
    const auto& part = plan.parts[mesh->part];
    const auto* bend = sampled.find_bend(binding.id);
    const auto world = sampled.world_matrix(binding.id);
    const auto inverse_world = world ? core::inverse(*world) : std::nullopt;
    if (!bend || !inverse_world)
      throw std::runtime_error("The conformance check cannot place ‘" + std::string(sampled.name_of(binding.id)) + "’.");
    std::string problem;
    const auto rig = core::prepare_document_rig_binding(sampled, bend->rig_binding, binding.id, *inverse_world, problem);
    if (!rig) throw std::runtime_error("The conformance check cannot evaluate a Rig Binding: " + problem + ".");
    const auto* weights = rig->part(part.id);
    const auto to_output = core::compose(to_character, *world);
    // GAME-011: a Live Mesh binding maps through the mesh Vecto solved for this scene.
    const auto live = game_character_live_map(scene, plan, *mesh, *rig);
    std::vector<double> row;
    row.reserve(mesh->rest.size() * 2);
    for (const auto& rest : mesh->rest) {
      const auto moved = core::transform_point(to_output, live ? live(rest) : core::map_rig_binding(rest, *rig, weights));
      row.push_back(moved.x);
      row.push_back(moved.y);
    }
    pose.vertices.emplace_back(std::move(row));
    // What Vecto draws in this pose: the part's evaluated paths (after the Rig Binding).
    auto drawn = part_outline(scene, sampled, part.id, to_character, kDrawnChord);
    if (drawn.empty()) pose.outlines.emplace_back();
    else pose.outlines.emplace_back(flat(drawn));
  }
}

// D12: a Tolerance above 0.5 px also lets a Live row drift that far (Tolerance 1.0: 0.7 px stays Live).
double game_character_outline_bound(const GameCharacterPlan& plan) noexcept {
  return std::max(kGameCharacterOutlineBound, plan.settings.tolerance);
}

void note_game_character_mesh_drift(GameCharacterPlan& plan, const GameCharacterConformance& conformance) {
  if (!conformance.error.empty() || conformance.outline_element.empty()) return;
  char text[96];
  std::snprintf(text, sizeof text, "%.2g", conformance.largest_outline);
  std::string where = "rest pose";
  if (!conformance.outline_action.empty()) {
    char frame[32];
    std::snprintf(frame, sizeof frame, "%g", conformance.outline_frame);
    where = "frame " + std::string(frame) + " of " + conformance.outline_action;
  }
  const std::string measured = " Largest difference from Vecto's drawing: " + std::string(text) + " px (" + where + ").";
  for (const auto& binding : plan.bindings) {
    auto* row = row_of(plan, binding.id);
    if (!row || row->status != Status::live) continue;
    row->drift = conformance.largest_outline;  // GAME-040: the report's Drift
    row->drift_action = conformance.outline_action;  // GAME-040: where (empty: the rest pose)
    row->drift_frame = conformance.outline_action.empty() ? 0.0 : conformance.outline_frame;
    if (conformance.largest_outline <= game_character_outline_bound(plan)) {
      row->reason += measured;
      continue;
    }
    row->status = Status::converted;
    // GAME-011, GAME-013C: a smaller Tolerance or a larger Atlas Scale gives a Live Mesh more points.
    const std::string hint =
        binding.live_mesh ? " A smaller Tolerance or a larger Atlas Scale gives its mesh more points."
                          : " Fewer, smoother weight changes or a larger Atlas Scale bring it closer.";
    row->reason = "Vecto bends this artwork exactly; the game bends its image on a mesh of points, so the outline "
                  "drifts." + measured + hint;
  }
}

// GAME-011: the render mesh of a part a Live Mesh binding moves (game_character_live_mesh.cpp).
GameCharacterMesh game_character_grid_mesh(const Document& document, const core::EvaluatedScene& rest_scene,
                                           const GameCharacterPlan& plan, const GameCharacterAtlas& atlas,
                                           std::size_t part_index, const AffineTransform& to_binding,
                                           double cell_units, double detail) {
  GameCharacterMesh mesh;
  const auto& part = plan.parts[part_index];
  const auto region = std::ranges::find(atlas.regions, part_index, &GameCharacterRegion::part);
  const auto space = node_frame(document, plan.nodes[part.node]);
  if (region == atlas.regions.end() || !space) return mesh;  // draws nothing at rest
  const double scale = core::game_character_page_scale(plan.settings);  // GAME-044: the main Size
  // Trimmed texel (u, v) -> attachment units around the image centre -> the node's frame, as
  // build_game_character_meshes places a Weighted part.
  const double radians = region->rotation * kPi / 180;
  const double cosine = std::cos(radians), sine = std::sin(radians);
  const AffineTransform placement{cosine * region->scale_x, sine * region->scale_x, -sine * region->scale_y,
                                  cosine * region->scale_y, region->center_x, region->center_y};
  const AffineTransform texel{1 / scale, 0, 0, 1 / scale, (region->offset_x - region->original_width / 2.0) / scale,
                              (region->offset_y - region->original_height / 2.0) / scale};
  const PartImage image{atlas, *region, core::compose(placement, texel), core::compose(to_binding, *space)};
  // Grid spacing: the largest power of two texels within `cell_units`, inside the limits of a
  // Weighted mesh (kGameCharacterMinimumSpacing, kGameCharacterMaximumCells). GAME-013C: the
  // Tolerance's `detail` scales the smallest spacing, never below one texel.
  const std::uint32_t longest = std::max(region->width, region->height);
  const auto smallest = static_cast<std::uint32_t>(
      std::max(1.0, std::floor(static_cast<double>(kGameCharacterMinimumSpacing) * detail)));
  const std::uint32_t minimum =
      std::max(smallest, (longest + kGameCharacterMaximumCells - 1) / kGameCharacterMaximumCells);
  const double wanted = std::max(1.0, cell_units * scale);
  std::uint32_t spacing = 1;
  while (static_cast<double>(spacing) * 2 <= wanted && spacing < longest) spacing *= 2;
  spacing = std::max(spacing, minimum);
  const auto grid = make_grid(image, spacing);
  mesh.spacing = spacing;
  std::vector<std::uint32_t> index((grid.columns + 1) * std::size_t(grid.rows + 1), 0xFFFFFFFFu);
  const auto vertex = [&](std::uint32_t i, std::uint32_t j) {
    auto& slot = index[std::size_t(j) * (grid.columns + 1) + i];
    if (slot != 0xFFFFFFFFu) return slot;
    slot = static_cast<std::uint32_t>(mesh.vertices.size());
    const double u = grid.xs[i], v = grid.ys[j];
    const auto node = image.node_point(u, v);
    // The file holds 32-bit floats: the rest point the solve maps comes from them.
    const std::array<float, 4> stored{static_cast<float>(node.x), static_cast<float>(node.y), static_cast<float>(u),
                                      static_cast<float>(v)};
    mesh.vertices.push_back(stored);
    mesh.rest.push_back(core::transform_point(image.to_space, {stored[0], stored[1]}));
    return slot;
  };
  for (std::uint32_t j = 0; j < grid.rows; ++j)
    for (std::uint32_t i = 0; i < grid.columns; ++i) {
      if (!grid.kept[std::size_t(j) * grid.columns + i]) continue;
      const auto tl = vertex(i, j), bl = vertex(i, j + 1), br = vertex(i + 1, j + 1), tr = vertex(i + 1, j);
      mesh.triangles.push_back({tl, bl, br});
      mesh.triangles.push_back({tl, br, tr});
    }
  if (mesh.triangles.empty()) return mesh;
  mesh.part = part_index;
  const auto to_node = core::inverse(*space);
  if (to_node) mesh.outline = part_outline(rest_scene, document, part.id, *to_node, kRestChord);
  return mesh;
}

}  // namespace vecto::application
