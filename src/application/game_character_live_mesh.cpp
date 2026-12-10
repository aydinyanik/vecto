// GAME-011: Mesh Rig Bindings in a Game Character export, as Live Mesh. The planner step
// reports each Mesh binding Live or Refused; after the atlas, each one carries the meshes
// Vecto solved at rest, their stiffness, the pin recipe (rig_mesh_pins), its Bones' bind
// matrices and its binding space, and each part it moves becomes a render mesh without
// weights. The conformance reference maps the render vertices with Vecto's own Mesh
// binding and adds, per pose, the bone maps and the solve-mesh vertices Vecto solves from
// them, which the runtime reproduces bit for bit (decision D8).
#include "vecto/application/game_character_live_mesh.hpp"
#include "vecto/application/game_character_in_front.hpp"  // GAME-012

#include "../modifiers/puppet_plan.hpp"
#include "../modifiers/rig_binding_map.hpp"
#include "../modifiers/rig_mesh_binding.hpp"
#include "vecto/application/output.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/animation_clips.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <stdexcept>
#include <utility>

namespace vecto::application {
namespace {
using core::AffineTransform;
using core::Document;
using core::Point;
using core::Uuid;
using Status = GameCharacterStatus;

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

// A node's runtime frame in document world space (as game_character_mesh.cpp).
std::optional<AffineTransform> node_frame(const Document& document, const GameCharacterNode& node) {
  const auto world = document.world_matrix(node.id);
  if (!world) return std::nullopt;
  return core::compose(*world, AffineTransform{1, 0, 0, 1, node.origin.x, node.origin.y});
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

// Every animation track of the document: the Actions' sources and the timeline's own keys.
template <class Visit>
void each_track(const Document& document, Visit&& visit) {
  for (const auto& source : document.animation_sources())
    for (const auto& track : source.tracks)
      if (track.enabled) visit(track);
  for (const auto& track : document.base_animation_tracks())
    if (track.enabled) visit(track);
}

// Whether a track moves `object` or one of its ancestors.
bool moves(const Document& document, const core::AnimationTrack& track, const Uuid& object) {
  for (std::optional<Uuid> at = object; at; at = document.parent_of(*at))
    if (track.owner == *at) return true;
  return false;
}

// The binding's problem for Live Mesh, or empty.
std::string live_mesh_problem(const Document& document, const Uuid& id, const core::BendIntent& bend,
                              const std::map<std::string, std::size_t>& nodes) {
  const auto& rig = bend.rig_binding;
  if (!rig.cage || rig.cage->parts.empty()) return "This Mesh binding has no captured artwork. Rebind the artwork.";
  for (const auto& bone : rig.route)
    if (!nodes.contains(bone.bone.text()))
      return "A Bone of this binding is not part of the Game Character. Move the Bone into it or exclude the binding.";
  // Each of these values needs its own mesh, factor or pass count; the game solves one.
  static constexpr std::pair<std::string_view, std::string_view> kFixed[] = {
      {core::kRigMeshTriangles, "Triangles"}, {core::kRigMeshExpansion, "Expansion"},
      {core::kRigMeshMode, "Mesh mode"},      {core::kRigMeshEngine, "Engine"},
      {core::kRigMeshRefinement, "Refinement"}};
  std::string keyed;
  each_track(document, [&](const core::AnimationTrack& track) {
    if (!keyed.empty() || track.owner != id) return;
    for (const auto& [property, label] : kFixed)
      if (track.property == property) keyed = label;
  });
  if (!keyed.empty())
    return keyed + " is keyed on this Mesh binding, but the game solves one fixed mesh. Remove its keys or exclude "
                   "the binding.";
  // Stiffness Fields are sampled at rest and factored once.
  bool moving = false;
  for (const auto& field : bend.field_assignments) {
    const bool stiffness = std::ranges::any_of(field.target_properties, [](const std::string& target) {
      return target == "*" || target == core::kRigMeshStiffness;
    });
    if (!stiffness) continue;
    each_track(document, [&](const core::AnimationTrack& track) {
      moving = moving || moves(document, track, field.field_id);
    });
  }
  if (moving)
    return "A Stiffness Field of this Mesh binding moves, but the game factors the mesh once, at rest. Stop the "
           "Field's animation or exclude the binding.";
  return {};
}

}  // namespace

void plan_game_character_live_mesh(const Document& document, GameCharacterPlan& plan, const Uuid& id,
                                   const std::vector<std::size_t>& reached,
                                   const std::map<std::string, std::size_t>& nodes, GameCharacterRow& row) {
  const auto& bend = *document.find_bend(id);
  GameCharacterBinding binding;
  binding.id = id;
  binding.live_mesh = true;
  for (const auto p : reached) {
    const auto* part_row = row_of(plan, plan.parts[p].id);
    if (part_row && part_row->status != Status::refused) binding.parts.push_back(p);
  }
  if (const auto problem = live_mesh_problem(document, id, bend, nodes); !problem.empty()) {
    row.status = Status::refused;
    row.reason = problem;
    return;
  }
  if (binding.parts.empty()) {
    row.status = Status::not_in_output;
    row.reason = "Moves no exported artwork.";
    return;
  }
  row.status = Status::live;
  row.reason = "Mesh: its artwork is drawn as a mesh that Vecto's Mesh solver bends in the game (Live Mesh), "
               "factored when the game first shows it.";
  if (row.excluded) return;
  for (const auto& bone : bend.rig_binding.route) binding.bones.push_back(nodes.at(bone.bone.text()));
  plan.bindings.push_back(std::move(binding));
}

void build_game_character_live_mesh(GameCharacterSnapshot& snapshot, GameCharacterPlan& plan,
                                    GameCharacterAtlas& atlas, std::size_t index,
                                    std::optional<core::EvaluatedScene>& rest_scene, std::stop_token stop) {
  const auto& document = snapshot.rest.document;
  const auto& binding = plan.bindings[index];
  const auto* bend = document.find_bend(binding.id);
  const auto world = document.world_matrix(binding.id);
  const auto inverse_world = world ? core::inverse(*world) : std::nullopt;
  if (!bend || !inverse_world) {
    refuse(plan, binding.id, "This binding has a scale of zero at rest, so its artwork cannot be placed.");
    return;
  }
  const auto& rig = bend->rig_binding;
  // The binding must hold its artwork still at rest, or the game would bend it twice.
  std::string problem;
  const auto rest = core::prepare_document_rig_binding(document, rig, binding.id, *inverse_world, problem);
  if (!rest || !rest->mesh) {
    refuse(plan, binding.id, (problem.empty() ? std::string("Vecto cannot mesh this binding at rest") : problem) + ".");
    return;
  }
  double extent = 0;
  for (const auto& bone : rig.route) extent = std::max({extent, std::abs(bone.origin.x), std::abs(bone.origin.y)});
  if (!std::ranges::all_of(rest->bone_maps, [&](const auto& m) { return near_identity(m, extent); })) {
    refuse(plan, binding.id, "This binding was captured in another pose than the rest pose, so the game would bend "
                             "its artwork twice. Rebind it at the rest pose.");
    return;
  }
  // What Vecto drew at rest: its Puppet plan carries the meshes and the Field stiffness.
  if (!rest_scene) rest_scene = evaluate_output(snapshot.rest, stop);
  const auto published = rest_scene->rig_mesh_plans.find(binding.id);
  if (published == rest_scene->rig_mesh_plans.end() || !published->second || published->second->parts.empty()) {
    refuse(plan, binding.id, "Vecto cannot mesh this binding at rest. Rebind the artwork.");
    return;
  }
  const auto& puppet = *published->second;

  GameCharacterSolve solve;
  solve.binding = index;
  solve.engine = rig.engine;
  solve.refinement = rig.refinement;
  solve.influence = rig.influence;
  // The binding space follows the nearest character node above the binding.
  std::optional<std::size_t> space_node;
  for (auto at = document.parent_of(binding.id); at && !space_node; at = document.parent_of(*at)) {
    const auto found = std::ranges::find(plan.nodes, *at, &GameCharacterNode::id);
    if (found != plan.nodes.end()) space_node = static_cast<std::size_t>(found - plan.nodes.begin());
  }
  const auto node_world = space_node ? node_frame(document, plan.nodes[*space_node]) : std::nullopt;
  const auto node_inverse = node_world ? core::inverse(*node_world) : std::nullopt;
  if (!node_inverse || !similarity(core::compose(*node_inverse, *world))) {
    refuse(plan, binding.id, "This binding is not inside a Group or Bone of the Game Character, or it is scaled "
                             "unevenly. Move it into the character and use the same Scale X and Y.");
    return;
  }
  solve.node = *space_node;
  solve.space = core::compose(*node_inverse, *world);
  // Bones: the bind maps the binding space at rest into the Bone's frame at rest.
  for (std::size_t b = 0; b < binding.bones.size(); ++b) {
    const auto& node = plan.nodes[binding.bones[b]];
    const auto frame = node_frame(document, node);
    const auto inverse_frame = frame ? core::inverse(*frame) : std::nullopt;
    if (!inverse_frame || !similarity(core::compose(*inverse_world, *frame))) {
      refuse(plan, binding.id, "A Bone of this binding or a Group above it is scaled unevenly at rest, which a game "
                               "bends differently. Use the same Scale X and Y there.");
      return;
    }
    solve.bones.push_back({binding.bones[b], rig.route[b].influence, node.bone.in_front,
                           core::compose(*inverse_frame, *world)});
  }
  // Meshes and the pin recipe, in Vecto's part order (Combined: one mesh).
  std::vector<const core::PuppetMesh*> meshes;
  for (std::size_t k = 0; k < puppet.parts.size(); ++k) {
    meshes.push_back(puppet.parts[k].mesh.get());
    GameCharacterSolve::Mesh mesh;
    mesh.mesh = puppet.parts[k].mesh;
    if (k < puppet.stiffness.size()) mesh.stiffness = puppet.stiffness[k];
    solve.meshes.push_back(std::move(mesh));
  }
  for (const auto& pin : core::rig_mesh_pins(meshes, rig.route, rig.mesh_mode == core::PuppetMeshMode::combined))
    solve.meshes[pin.part].pins.push_back(pin);
  // Render meshes: a part with no mesh of its own (Per Object) stays at rest, as in Vecto.
  // GAME-013C: the Tolerance sets their detail. Cells of half the solve mesh's spacing, and the
  // smallest spacing of 4 texels, at the default Tolerance, both scaled by the square root of
  // Tolerance / default, since the drift of a linear mesh grows with the square of its cell
  // size: a quarter of the Tolerance halves the cells. game_character_grid_mesh rounds to a
  // power of two texels within its limits, so the default Tolerance keeps the meshes (and file
  // bytes) it gave before.
  const double detail = std::sqrt(plan.settings.tolerance / core::kGameCharacterDefaultTolerance);
  for (const auto p : binding.parts) {
    const auto* owner = puppet.part_for(plan.parts[p].id);
    if (!owner) continue;
    const auto k = static_cast<std::size_t>(owner - puppet.parts.data());
    const double cell_units = owner->mesh->spacing / 2 * detail;
    auto mesh = game_character_grid_mesh(document, *rest_scene, plan, atlas, p, *inverse_world, cell_units, detail);
    if (mesh.triangles.empty()) continue;
    mesh.binding = index;
    // GAME-012: the triangles in the order Vecto stacks the part at rest (In Front at rest).
    stack_game_character_mesh(mesh, [&](Point rest_point) { return puppet.depth(rest_point, owner); });
    solve.meshes[k].parts.push_back(p);
    atlas.meshes.push_back(std::move(mesh));
    if (auto* part_row = row_of(plan, plan.parts[p].id)) {
      part_row->feature = "Mesh";
      part_row->reason = "Rendered into the atlas at rest and drawn as a mesh that the Mesh solver bends in the game; "
                         "strokes bend as an image.";
    }
  }
  const bool any = std::ranges::any_of(solve.meshes, [](const auto& mesh) { return !mesh.parts.empty(); });
  if (!any) {
    if (auto* row = row_of(plan, binding.id); row && row->status == Status::live) {
      row->status = Status::not_in_output;
      row->reason = "Moves no exported artwork.";
    }
    return;
  }
  atlas.solves.push_back(std::move(solve));
}

std::function<Point(Point)> game_character_live_map(const core::EvaluatedScene& scene, const GameCharacterPlan& plan,
                                                    const GameCharacterMesh& mesh, const core::RigBindingPlan& rig) {
  const auto& binding = plan.bindings[mesh.binding];
  if (!binding.live_mesh) return {};
  const auto found = scene.rig_mesh_plans.find(binding.id);
  if (found == scene.rig_mesh_plans.end() || !found->second)
    throw std::runtime_error("The conformance check cannot evaluate a Mesh binding.");
  const auto puppet = found->second;
  const auto* part = puppet->part_for(plan.parts[mesh.part].id);
  const double influence = rig.influence;
  // As map_rig_binding for a Mesh plan: the mesh's map, eased toward rest by Influence.
  return [puppet, part, influence](Point p) {
    const Point out = puppet->map(p, part);
    return Point{p.x + (out.x - p.x) * influence, p.y + (out.y - p.y) * influence};
  };
}

void add_game_character_solve_reference(const Document& sampled, const GameCharacterPlan& plan,
                                        const GameCharacterAtlas& atlas, vecto_runtime::tools::ReferencePose& pose) {
  for (const auto& solve : atlas.solves) {
    const auto& binding = plan.bindings[solve.binding];
    const auto* bend = sampled.find_bend(binding.id);
    const auto world = sampled.world_matrix(binding.id);
    const auto inverse_world = world ? core::inverse(*world) : std::nullopt;
    if (!bend || !inverse_world)
      throw std::runtime_error("The conformance check cannot place ‘" + std::string(sampled.name_of(binding.id)) + "’.");
    // The stored stiffness, read back at the triangle centroids Vecto samples (already
    // quantized, so it reads back unchanged).
    std::map<std::pair<std::uint64_t, std::uint64_t>, float> stiffness;
    for (const auto& mesh : solve.meshes)
      for (std::size_t t = 0; t < mesh.stiffness.size(); ++t) {
        const auto& v = mesh.mesh->triangles[t];
        const auto& m = mesh.mesh->rest;
        const Point centroid{(m[v[0]].x + m[v[1]].x + m[v[2]].x) / 3, (m[v[0]].y + m[v[1]].y + m[v[2]].y) / 3};
        stiffness[{std::bit_cast<std::uint64_t>(centroid.x), std::bit_cast<std::uint64_t>(centroid.y)}] = mesh.stiffness[t];
      }
    std::function<double(Point)> sampler;
    if (!stiffness.empty())
      sampler = [&stiffness](Point at) {
        const auto found = stiffness.find({std::bit_cast<std::uint64_t>(at.x), std::bit_cast<std::uint64_t>(at.y)});
        return found == stiffness.end() ? 0.0 : static_cast<double>(found->second);
      };
    std::string problem;
    const auto rig = core::prepare_document_rig_binding(sampled, bend->rig_binding, binding.id, *inverse_world, problem,
                                                        sampler);
    if (!rig || !rig->mesh || rig->mesh->parts.size() != solve.meshes.size())
      throw std::runtime_error("The conformance check cannot evaluate a Mesh binding: " + problem + ".");
    vecto_runtime::tools::ReferenceSolve entry;
    for (const auto& m : rig->bone_maps) entry.maps.push_back({m.a, m.b, m.c, m.d, m.tx, m.ty});
    for (const auto& part : rig->mesh->parts) {
      std::vector<double> row;
      row.reserve(part.pose.positions.size() * 2);
      for (const auto& p : part.pose.positions) {
        row.push_back(p.x);
        row.push_back(p.y);
      }
      entry.vertices.push_back(std::move(row));
    }
    pose.solve.push_back(std::move(entry));
  }
}

std::string add_game_character_solve_json(std::string json, const GameCharacterPlan& plan,
                                          const GameCharacterAtlas& atlas) {
  if (atlas.solves.empty()) return json;
  namespace runtime = vecto_runtime;
  runtime::tools::CharacterData data;
  std::string error;
  if (!runtime::tools::read_json(json, data, error))
    throw std::runtime_error("The runtime cannot read the exported character: " + error);
  if (data.nodes.size() != plan.nodes.size()) throw std::runtime_error("The exported nodes do not match the plan.");
  // Mesh record of a part: the data of its mesh attachment (the attachment id is the part id).
  const auto mesh_of = [&](std::size_t part) -> std::uint32_t {
    for (const auto& attachment : data.attachments)
      if (attachment.kind == static_cast<std::uint32_t>(runtime::AttachmentKind::mesh) &&
          data.text(attachment.id) == plan.parts[part].id.text())
        return attachment.data;
    throw std::runtime_error("A Live Mesh part has no mesh attachment.");
  };
  struct Solved final {
    std::uint32_t mesh{}, solve{};
    const std::vector<Point>* points{};
  };
  std::vector<Solved> solved;
  for (const auto& solve : atlas.solves) {
    runtime::SolveBindingRecord record{};
    record.node = static_cast<std::uint32_t>(solve.node);
    record.engine = solve.engine == core::PuppetEngine::flexible ? 1u : 0u;
    record.refinement = solve.refinement;
    record.first_bone = static_cast<std::uint32_t>(data.solve_bones.size());
    record.bone_count = static_cast<std::uint32_t>(solve.bones.size());
    record.first_mesh = static_cast<std::uint32_t>(data.solve_meshes.size());
    record.mesh_count = static_cast<std::uint32_t>(solve.meshes.size());
    record.influence = solve.influence;
    record.space_a = solve.space.a;
    record.space_b = solve.space.b;
    record.space_c = solve.space.c;
    record.space_d = solve.space.d;
    record.space_tx = solve.space.tx;
    record.space_ty = solve.space.ty;
    data.solve_bindings.push_back(record);
    for (const auto& bone : solve.bones) {
      const auto& m = bone.bind;
      data.solve_bones.push_back({static_cast<std::uint32_t>(bone.node), 0, bone.influence, bone.in_front, m.a, m.b, m.c,
                                  m.d, m.tx, m.ty});
    }
    for (const auto& mesh : solve.meshes) {
      const auto& source = *mesh.mesh;
      runtime::SolveMeshRecord out{};
      out.first_vertex = static_cast<std::uint32_t>(data.solve_vertices.size());
      out.vertex_count = static_cast<std::uint32_t>(source.rest.size());
      out.first_triangle = static_cast<std::uint32_t>(data.solve_triangles.size());
      out.triangle_count = static_cast<std::uint32_t>(source.triangles.size());
      out.first_edge = static_cast<std::uint32_t>(data.solve_edges.size());
      out.edge_count = static_cast<std::uint32_t>(source.boundary.size());
      out.first_pin = static_cast<std::uint32_t>(data.solve_pins.size());
      out.pin_count = static_cast<std::uint32_t>(mesh.pins.size());
      out.components = source.components;
      out.spacing = source.spacing;
      const auto solve_index = static_cast<std::uint32_t>(data.solve_meshes.size());
      data.solve_meshes.push_back(out);
      for (std::size_t v = 0; v < source.rest.size(); ++v)
        data.solve_vertices.push_back({source.rest[v].x, source.rest[v].y, source.vertex_component[v], 0});
      for (std::size_t t = 0; t < source.triangles.size(); ++t) {
        const auto& corners = source.triangles[t];
        data.solve_triangles.push_back({corners[0], corners[1], corners[2], t < mesh.stiffness.size() ? mesh.stiffness[t] : 0.0F});
      }
      for (const auto& edge : source.boundary) data.solve_edges.push_back({edge[0], edge[1]});
      for (const auto& pin : mesh.pins) {
        runtime::SolvePinRecord record_pin{};
        record_pin.bone = pin.bone;
        record_pin.type = pin.type == core::PuppetPinType::advanced
                              ? static_cast<std::uint32_t>(runtime::SolvePinType::advanced)
                              : static_cast<std::uint32_t>(runtime::SolvePinType::position);
        record_pin.triangle = pin.where.triangle;
        record_pin.rest_x = pin.rest.x;
        record_pin.rest_y = pin.rest.y;
        record_pin.weight[0] = pin.where.weights[0];
        record_pin.weight[1] = pin.where.weights[1];
        record_pin.weight[2] = pin.where.weights[2];
        data.solve_pins.push_back(record_pin);
      }
      for (const auto part : mesh.parts) {
        const auto found = std::ranges::find(atlas.meshes, part, &GameCharacterMesh::part);
        if (found == atlas.meshes.end()) throw std::runtime_error("A Live Mesh part has no render mesh.");
        solved.push_back({mesh_of(part), solve_index, &found->rest});
      }
    }
  }
  // Solved meshes in mesh order, each with one point per render vertex.
  std::ranges::sort(solved, {}, &Solved::mesh);
  for (const auto& entry : solved) {
    data.solved_meshes.push_back({entry.mesh, entry.solve, static_cast<std::uint32_t>(data.solve_points.size()), 0});
    for (const auto& point : *entry.points) data.solve_points.push_back({point.x, point.y});
  }
  return runtime::tools::write_json(data);
}

}  // namespace vecto::application
