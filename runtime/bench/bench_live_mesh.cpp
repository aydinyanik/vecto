// GAME-061: Live Mesh sub-timings. They call the solver's stages one by one on the first
// solve mesh of a character, with the same factors and scratch an Instance uses, so the
// sum shows where a Live Mesh frame spends its time.

#include "bench.hpp"

#include "live_mesh_shared.hpp"

#include "vecto/core/puppet_pose.hpp"
#include "vecto/core/puppet_solver.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace vecto_runtime::bench {

namespace solver = vecto::core;

namespace {

// Small turns of each bone, different per frame: cosine and sine of 0 to 24 degrees.
struct Turns {
  std::array<double, 25> cosine{};
  std::array<double, 25> sine{};
  Turns() {
    for (std::size_t index = 0; index < cosine.size(); ++index) {
      const double radians = static_cast<double>(index) * 3.14159265358979323846 / 180.0;
      cosine[index] = std::cos(radians);
      sine[index] = std::sin(radians);
    }
  }
};

void pose_pins(const Character& character, const SolveBindingRecord& binding, const LiveMeshShared::Mesh& mesh,
               int frame, const Turns& turns, std::vector<solver::PuppetMeshPin>& pins) {
  pins.clear();
  for (const solver::PuppetPinRecipe& recipe : mesh.pins) {
    const std::size_t step = (static_cast<std::size_t>(frame) * (recipe.bone + 1)) % turns.cosine.size();
    const solver::AffineTransform map{turns.cosine[step], turns.sine[step], -turns.sine[step], turns.cosine[step], 0, 0};
    const SolveBoneRecord bone = character.solve_bone(binding.first_bone + recipe.bone);
    solver::PuppetMeshPin pin = solver::pin_from(recipe, map, bone.in_front);
    pin.amount = 0.5;
    pin.extent = 24;
    pins.push_back(pin);
  }
}

}  // namespace

void live_mesh_rows(const Settings& settings, const Character& character, std::vector<Row>& rows) {
  LiveMeshShared* shared = character.live_mesh_shared();
  if (shared == nullptr || shared->count == 0) {
    return;
  }
  const LiveMeshShared::Mesh& mesh = shared->prepared(character, 0);
  if (!mesh.system) {
    return;
  }
  const SolveBindingRecord binding = character.solve_binding(shared->binding_of[0]);
  const auto engine = static_cast<solver::PuppetEngine>(binding.engine);
  const solver::PuppetSystem& system = *mesh.system;
  const Turns turns;
  const std::string input = "live_arm, solve mesh 0: " + std::to_string(mesh.mesh->rest.size()) + " vertices, " +
                            std::to_string(mesh.mesh->triangles.size()) + " triangles, " +
                            std::to_string(mesh.pins.size()) + " pins, refinement " +
                            std::to_string(binding.refinement);

  std::vector<solver::PuppetMeshPin> pins;
  pins.reserve(mesh.pins.size());
  solver::PuppetWorkspace workspace;
  solver::PuppetPose pose;
  const int frames = settings.quick ? 20 : 60;

  {
    Row row{"live_mesh.sub.pin_from", "pose the pins (pin_from per pin)", input};
    row.runs_us = time_frames(settings, frames, [&](int k) { pose_pins(character, binding, mesh, k, turns, pins); });
    rows.push_back(row);
  }
  {
    Row row{"live_mesh.sub.solve_puppet", "solve_puppet: as-similar start, refinement passes, linear maps", input};
    Checksum checksum;
    for (int k = 0; k < frames; ++k) {
      pose_pins(character, binding, mesh, k, turns, pins);
      solver::solve_puppet(system, pins, engine, binding.refinement, workspace, pose);
      checksum.add(std::span<const solver::Point>(pose.positions));
      checksum.add(std::span<const std::array<double, 4>>(pose.linear));
    }
    row.checksum = checksum.value();
    row.has_checksum = true;
    row.runs_us = time_frames(settings, frames, [&](int k) {
      pose_pins(character, binding, mesh, k % 4, turns, pins);
      solver::solve_puppet(system, pins, engine, binding.refinement, workspace, pose);
    });
    rows.push_back(row);
  }
  {
    // One refinement pass instead of the binding's: the difference to the row above, over the
    // passes saved, is the time of one pass (fit, assembly, both rigid solves).
    Row row{"live_mesh.sub.solve_puppet_1", "solve_puppet with refinement 1", input};
    row.runs_us = time_frames(settings, frames, [&](int k) {
      pose_pins(character, binding, mesh, k % 4, turns, pins);
      solver::solve_puppet(system, pins, engine, 1, workspace, pose);
    });
    rows.push_back(row);
  }
  {
    Row row{"live_mesh.sub.pose_linear", "puppet_pose_linear (inside solve_puppet)", input};
    row.runs_us = time_frames(settings, frames, [&](int) { solver::puppet_pose_linear(system, pose, workspace); });
    rows.push_back(row);
  }
  {
    Row row{"live_mesh.sub.hold_pins", "puppet_hold_part: the placing pins' residuals", input};
    row.runs_us = time_frames(settings, frames, [&](int) { solver::puppet_hold_part(*mesh.mesh, pins, pose, workspace.targets); });
    rows.push_back(row);
  }
  // Back-substitutions alone. Each call starts from the same right-hand side (copied in, which
  // the times include), so repeated solves neither grow nor shrink the values.
  {
    std::vector<double> start(system.similar.size());
    for (std::size_t index = 0; index < start.size(); ++index) {
      start[index] = static_cast<double>(index % 17) - 8.0;
    }
    std::vector<double> values(start.size());
    std::vector<double> scratch(start.size());
    Row row{"live_mesh.sub.similar_solve", "one as-similar back-substitution (once per frame)",
            input + ", " + std::to_string(system.similar.size()) + " unknowns, " +
                std::to_string(system.similar.nonzeros()) + " factor nonzeros"};
    row.runs_us = time_frames(settings, frames, [&](int) {
      std::copy(start.begin(), start.end(), values.begin());
      system.similar.solve(values, scratch);
    });
    rows.push_back(row);
  }
  if (system.rigid.size() > 0) {
    std::vector<double> start(system.rigid.size());
    std::vector<double> start_second(start.size());
    for (std::size_t index = 0; index < start.size(); ++index) {
      start[index] = static_cast<double>(index % 13) - 6.0;
      start_second[index] = static_cast<double>(index % 11) - 5.0;
    }
    std::vector<double> values(start.size());
    std::vector<double> second(start.size());
    std::vector<double> scratch(2 * start.size());
    Row row{"live_mesh.sub.rigid_solve", "one as-rigid back-substitution (2 x refinement per frame before GAME-061)",
            input + ", " + std::to_string(system.rigid.size()) + " unknowns, " +
                std::to_string(system.rigid.nonzeros()) + " factor nonzeros"};
    row.runs_us = time_frames(settings, frames, [&](int) {
      std::copy(start.begin(), start.end(), values.begin());
      system.rigid.solve(values, std::span<double>(scratch.data(), start.size()));
    });
    rows.push_back(row);
    Row pair{"live_mesh.sub.rigid_solve_pair", "both as-rigid back-substitutions in one sweep (refinement per frame)",
             row.input};
    // The pair gives the bits of two solve() calls.
    std::copy(start.begin(), start.end(), values.begin());
    std::copy(start_second.begin(), start_second.end(), second.begin());
    system.rigid.solve_pair(values, second, scratch);
    std::vector<double> alone_first(start);
    std::vector<double> alone_second(start_second);
    system.rigid.solve(alone_first, std::span<double>(scratch.data(), start.size()));
    system.rigid.solve(alone_second, std::span<double>(scratch.data(), start.size()));
    const std::size_t bytes = start.size() * sizeof(double);
    if (std::memcmp(alone_first.data(), values.data(), bytes) != 0 ||
        std::memcmp(alone_second.data(), second.data(), bytes) != 0) {
      pair.what += " (DIFFERS from two solve() calls)";
    }
    pair.runs_us = time_frames(settings, frames, [&](int) {
      std::copy(start.begin(), start.end(), values.begin());
      std::copy(start_second.begin(), start_second.end(), second.begin());
      system.rigid.solve_pair(values, second, scratch);
    });
    rows.push_back(pair);
  }
  {
    // Map every render point of the meshes this solve mesh moves, as an Instance does.
    LiveMeshSolver live(character);
    std::vector<LiveMeshMap> maps(binding.bone_count);
    live.solve(shared->binding_of[0], maps);
    std::uint32_t points = 0;
    for (std::uint32_t solved = 0; solved < character.solved_mesh_count(); ++solved) {
      if (character.solved_mesh(solved).solve == 0) {
        points += character.mesh(character.solved_mesh(solved).mesh).vertex_count;
      }
    }
    Row row{"live_mesh.sub.map_points", "map every render vertex through the solved mesh (puppet_map_point)",
            input + ", " + std::to_string(points) + " render vertices"};
    double sink = 0;
    row.runs_us = time_frames(settings, frames, [&](int) {
      for (std::uint32_t solved = 0; solved < character.solved_mesh_count(); ++solved) {
        const SolvedMeshRecord record = character.solved_mesh(solved);
        if (record.solve != 0) {
          continue;
        }
        const std::uint32_t count = character.mesh(record.mesh).vertex_count;
        for (std::uint32_t point = 0; point < count; ++point) {
          double x = 0;
          double y = 0;
          live.mapped_point(solved, point, x, y);
          sink += x + y;
        }
      }
    });
    if (sink == 12345.678) {
      row.what += " ";
    }
    rows.push_back(row);
  }
}

}  // namespace vecto_runtime::bench
