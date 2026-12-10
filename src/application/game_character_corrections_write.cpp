// GAME-013: the output records of the corrections fit and how they are written into the
// character data (game_character_corrections_write.hpp).
#include "game_character_corrections_write.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::application::corrections {

namespace rt = vecto_runtime;
namespace tools = vecto_runtime::tools;

ShapeOut quantize(const std::vector<Point2>& offsets, double drop) {
  ShapeOut shape;
  double largest = 0;
  for (const auto& offset : offsets)
    if (std::hypot(offset[0], offset[1]) > drop) largest = std::max({largest, std::abs(offset[0]), std::abs(offset[1])});
  if (!(largest > 0)) return shape;
  shape.scale = static_cast<float>(largest / 32767.0);
  const double scale = static_cast<double>(shape.scale);
  for (std::size_t v = 0; v < offsets.size(); ++v) {
    if (!(std::hypot(offsets[v][0], offsets[v][1]) > drop)) continue;
    const auto dx = static_cast<std::int16_t>(std::clamp(std::lround(offsets[v][0] / scale), -32767L, 32767L));
    const auto dy = static_cast<std::int16_t>(std::clamp(std::lround(offsets[v][1] / scale), -32767L, 32767L));
    shape.deltas.push_back({static_cast<std::uint32_t>(v), dx, dy});
  }
  return shape;
}

// Rewrites WGHT with `added` skins, every skin in increasing mesh order.
void write_skins(tools::CharacterData& data, std::vector<SkinOut> added) {
  const auto fitted = added.size();
  for (const auto& skin : data.skins) {
    // GAME-014: a Delta Mush mesh's sampled weights give way to its fitted ones.
    const auto refitted = [&](const SkinOut& out) { return out.mesh == skin.mesh; };
    if (std::any_of(added.begin(), added.begin() + static_cast<std::ptrdiff_t>(fitted), refitted)) continue;
    SkinOut kept;
    kept.mesh = skin.mesh;
    kept.bones.assign(data.skin_bones.begin() + skin.first_bone, data.skin_bones.begin() + skin.first_bone + skin.bone_count);
    const auto count = data.meshes.at(skin.mesh).vertex_count;
    kept.weights.assign(data.vertex_weights.begin() + skin.first_weight,
                        data.vertex_weights.begin() + skin.first_weight + count);
    added.push_back(std::move(kept));
  }
  std::ranges::sort(added, {}, &SkinOut::mesh);
  data.skins.clear();
  data.skin_bones.clear();
  data.vertex_weights.clear();
  for (const auto& skin : added) {
    data.skins.push_back({skin.mesh, static_cast<std::uint32_t>(data.skin_bones.size()),
                          static_cast<std::uint32_t>(skin.bones.size()),
                          static_cast<std::uint32_t>(data.vertex_weights.size())});
    data.skin_bones.insert(data.skin_bones.end(), skin.bones.begin(), skin.bones.end());
    data.vertex_weights.insert(data.vertex_weights.end(), skin.weights.begin(), skin.weights.end());
  }
}

// Rewrites CORR from `meshes` (any order) and `drivers`.
void write_corrections(tools::CharacterData& data, const std::vector<rt::CorrectionDriverRecord>& drivers,
                       std::vector<MeshOut> meshes) {
  std::ranges::sort(meshes, {}, &MeshOut::mesh);
  data.corrected_meshes.clear();
  data.correction_sets.clear();
  data.correction_samples.clear();
  data.correction_shapes.clear();
  data.correction_deltas.clear();
  data.correction_drivers = drivers;
  for (const auto& mesh : meshes) {
    rt::CorrectedMeshRecord record{};
    record.mesh = mesh.mesh;
    record.first_set = static_cast<std::uint32_t>(data.correction_sets.size());
    record.set_count = static_cast<std::uint32_t>(mesh.sets.size());
    record.tolerance = mesh.tolerance;
    record.drift_max = mesh.drift_max;
    record.drift_p95 = mesh.drift_p95;
    data.corrected_meshes.push_back(record);
    for (const auto& set : mesh.sets) {
      rt::CorrectionSetRecord out{};
      out.driver_0 = set.driver;
      out.driver_1 = set.driver_1;  // two-driver grid: kNone for one driver
      out.first_sample = static_cast<std::uint32_t>(data.correction_samples.size());
      out.count_0 = static_cast<std::uint32_t>(set.samples.size()) - set.count_1;
      out.count_1 = set.count_1;
      out.first_shape = static_cast<std::uint32_t>(data.correction_shapes.size());
      data.correction_sets.push_back(out);
      data.correction_samples.insert(data.correction_samples.end(), set.samples.begin(), set.samples.end());
      for (const auto& shape : set.shapes) {
        data.correction_shapes.push_back({static_cast<std::uint32_t>(data.correction_deltas.size()),
                                          static_cast<std::uint32_t>(shape.deltas.size()), shape.scale, 0});
        data.correction_deltas.insert(data.correction_deltas.end(), shape.deltas.begin(), shape.deltas.end());
      }
    }
  }
}

// Removes SOLV bindings whose `remove` flag is set, keeping the others' records in order.
void remove_solve_bindings(tools::CharacterData& data, const std::vector<bool>& remove) {
  const auto old = data;
  data.solve_bindings.clear();
  data.solve_bones.clear();
  data.solve_meshes.clear();
  data.solve_vertices.clear();
  data.solve_triangles.clear();
  data.solve_edges.clear();
  data.solve_pins.clear();
  data.solved_meshes.clear();
  data.solve_points.clear();
  std::vector<std::uint32_t> mesh_map(old.solve_meshes.size(), rt::kNone);
  for (std::size_t b = 0; b < old.solve_bindings.size(); ++b) {
    if (remove[b]) continue;
    auto binding = old.solve_bindings[b];
    const auto first_bone = binding.first_bone;
    const auto first_mesh = binding.first_mesh;
    binding.first_bone = static_cast<std::uint32_t>(data.solve_bones.size());
    binding.first_mesh = static_cast<std::uint32_t>(data.solve_meshes.size());
    data.solve_bones.insert(data.solve_bones.end(), old.solve_bones.begin() + first_bone,
                            old.solve_bones.begin() + first_bone + binding.bone_count);
    for (std::uint32_t m = first_mesh; m < first_mesh + binding.mesh_count; ++m) {
      auto mesh = old.solve_meshes[m];
      mesh_map[m] = static_cast<std::uint32_t>(data.solve_meshes.size());
      const auto copy = [](auto& to, const auto& from, std::uint32_t& first, std::uint32_t count) {
        const auto at = first;
        first = static_cast<std::uint32_t>(to.size());
        to.insert(to.end(), from.begin() + at, from.begin() + at + count);
      };
      copy(data.solve_vertices, old.solve_vertices, mesh.first_vertex, mesh.vertex_count);
      copy(data.solve_triangles, old.solve_triangles, mesh.first_triangle, mesh.triangle_count);
      copy(data.solve_edges, old.solve_edges, mesh.first_edge, mesh.edge_count);
      copy(data.solve_pins, old.solve_pins, mesh.first_pin, mesh.pin_count);
      data.solve_meshes.push_back(mesh);
    }
    data.solve_bindings.push_back(binding);
  }
  for (const auto& solved : old.solved_meshes) {
    if (mesh_map[solved.solve] == rt::kNone) continue;
    const auto count = old.meshes.at(solved.mesh).vertex_count;
    data.solved_meshes.push_back(
        {solved.mesh, mesh_map[solved.solve], static_cast<std::uint32_t>(data.solve_points.size()), 0});
    data.solve_points.insert(data.solve_points.end(), old.solve_points.begin() + solved.first_point,
                             old.solve_points.begin() + solved.first_point + count);
  }
}

}  // namespace vecto::application::corrections
