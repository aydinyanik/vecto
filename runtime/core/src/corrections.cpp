// GAME-013: pose-driven corrections (runtime/spec/format.md, sections "CORR" and
// "Pose-driven corrections"). A corrected mesh is skinned by its fitted weights after its
// rest vertices are moved by the blended correction shapes; the drivers are read from the
// final pose (after the action or mixer, forward kinematics and the constraint program), so
// the corrections follow runtime IK and blending. No allocation per pose: the offset scratch
// is sized once per Instance.

#include "vecto_runtime/instance.hpp"

#include "validate.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>

namespace vecto_runtime {

namespace {

class CorrectionsValidator final {
 public:
  CorrectionsValidator(const Character& character, LoadStatus& status) : character_(character), status_(status) {}

  bool run() {
    return drivers() && meshes() && mode() && features();
  }

 private:
  bool fail(const std::string& message) {
    status_.error = LoadError::invalid_data;
    status_.message = message;
    return false;
  }

  static std::string label(std::string_view kind, std::uint32_t index) {
    return "corrections " + std::string(kind) + " " + std::to_string(index);
  }

  static bool distance(float value) noexcept {
    return std::isfinite(value) && value >= 0.0f;
  }

  bool drivers() {
    for (std::uint32_t index = 0; index < character_.correction_driver_count(); ++index) {
      const CorrectionDriverRecord driver = character_.correction_driver(index);
      const std::string where = label("driver", index);
      if (driver.kind > static_cast<std::uint32_t>(CorrectionDriverKind::stretch)) {
        return fail(where + ": kind must be 0 (rotation) or 1 (stretch)");
      }
      if (driver.node >= character_.node_count()) {
        return fail(where + ": node is not a valid node index");
      }
      if (driver.reference != kNone &&
          (driver.reference >= character_.node_count() ||
           driver.kind == static_cast<std::uint32_t>(CorrectionDriverKind::stretch))) {
        return fail(where + ": reference must be none for a stretch and a valid node index otherwise");
      }
      if (!std::isfinite(driver.rest)) {
        return fail(where + ": rest must be finite");
      }
    }
    return true;
  }

  // Meshes own consecutive sets, sets consecutive samples and shapes, shapes consecutive
  // deltas; every record belongs to exactly one owner.
  bool meshes() {
    std::uint32_t next_set = 0;
    for (std::uint32_t index = 0; index < character_.corrected_mesh_count(); ++index) {
      const CorrectedMeshRecord record = character_.corrected_mesh(index);
      const std::string where = label("mesh", index);
      if (record.mesh >= character_.mesh_count()) {
        return fail(where + ": mesh is not a valid mesh index");
      }
      if (index > 0 && record.mesh <= character_.corrected_mesh(index - 1).mesh) {
        return fail(where + ": corrected meshes must be in increasing mesh order, each once");
      }
      if (record.reserved != 0 || record.reserved_2 != 0) {
        return fail(where + ": reserved fields must be 0");
      }
      if (character_.mesh_skin(record.mesh) == kNone) {
        return fail(where + ": a corrected mesh must have weights (WGHT)");
      }
      if (!distance(record.tolerance) || !distance(record.drift_max) || !distance(record.drift_p95)) {
        return fail(where + ": tolerance, drift_max and drift_p95 must be finite and not negative");
      }
      // No set: the fitted weights alone follow the mesh.
      if (record.first_set != next_set || record.set_count > kMaximumCorrectionSets) {
        return fail(where + ": sets must follow those of the previous mesh, at most 1024 of them");
      }
      const std::uint64_t set_end = static_cast<std::uint64_t>(record.first_set) + record.set_count;
      if (set_end > character_.correction_set_count()) {
        return fail(where + ": sets extend past their table");
      }
      const std::uint32_t vertex_count = character_.mesh(record.mesh).vertex_count;
      for (std::uint32_t set = record.first_set; set < set_end; ++set) {
        if (!check_set(set, vertex_count)) {
          return false;
        }
      }
      next_set = static_cast<std::uint32_t>(set_end);
    }
    if (next_set != character_.correction_set_count() || next_sample_ != character_.correction_sample_count() ||
        next_shape_ != character_.correction_shape_count() || next_delta_ != character_.correction_delta_count()) {
      return fail("CORR holds sets, samples, shapes or deltas that no corrected mesh uses");
    }
    return true;
  }

  bool check_set(std::uint32_t index, std::uint32_t vertex_count) {
    const CorrectionSetRecord set = character_.correction_set(index);
    const std::string where = label("set", index);
    const bool pair = set.count_1 != 0;
    if (set.driver_0 >= character_.correction_driver_count()) {
      return fail(where + ": driver_0 is not a valid driver index");
    }
    if (pair ? (set.driver_1 >= character_.correction_driver_count() || set.driver_1 == set.driver_0)
             : set.driver_1 != kNone) {
      return fail(where + ": driver_1 must be another driver with count_1 samples, or none with count_1 0");
    }
    const auto count_ok = [](std::uint32_t count) { return count >= 2 && count <= kMaximumCorrectionSamples; };
    if (!count_ok(set.count_0) || (pair && !count_ok(set.count_1))) {
      return fail(where + ": each driver has 2 to 256 samples");
    }
    if (set.first_sample != next_sample_ || set.first_shape != next_shape_) {
      return fail(where + ": samples and shapes must follow those of the previous set");
    }
    const std::uint64_t sample_end = static_cast<std::uint64_t>(set.first_sample) + set.count_0 + set.count_1;
    const std::uint64_t shape_count = static_cast<std::uint64_t>(set.count_0) * (pair ? set.count_1 : 1);
    const std::uint64_t shape_end = static_cast<std::uint64_t>(set.first_shape) + shape_count;
    if (sample_end > character_.correction_sample_count() || shape_end > character_.correction_shape_count()) {
      return fail(where + ": samples or shapes extend past their table");
    }
    for (std::uint32_t run = 0; run < (pair ? 2u : 1u); ++run) {
      const std::uint32_t first = set.first_sample + (run == 0 ? 0 : set.count_0);
      const std::uint32_t count = run == 0 ? set.count_0 : set.count_1;
      for (std::uint32_t sample = first; sample < first + count; ++sample) {
        const float value = character_.correction_sample(sample);
        if (!std::isfinite(value) || (sample > first && !(value > character_.correction_sample(sample - 1)))) {
          return fail(where + ": samples must be finite and strictly increasing per driver");
        }
      }
    }
    next_sample_ = static_cast<std::uint32_t>(sample_end);
    for (std::uint32_t shape = set.first_shape; shape < shape_end; ++shape) {
      if (!check_shape(shape, vertex_count)) {
        return false;
      }
    }
    next_shape_ = static_cast<std::uint32_t>(shape_end);
    return true;
  }

  bool check_shape(std::uint32_t index, std::uint32_t vertex_count) {
    const CorrectionShapeRecord shape = character_.correction_shape(index);
    const std::string where = label("shape", index);
    if (shape.reserved != 0) {
      return fail(where + ": reserved must be 0");
    }
    if (!distance(shape.scale)) {
      return fail(where + ": scale must be finite and not negative");
    }
    if (shape.first_delta != next_delta_) {
      return fail(where + ": deltas must follow those of the previous shape");
    }
    const std::uint64_t delta_end = static_cast<std::uint64_t>(shape.first_delta) + shape.delta_count;
    if (delta_end > character_.correction_delta_count()) {
      return fail(where + ": deltas extend past their table");
    }
    for (std::uint32_t delta = shape.first_delta; delta < delta_end; ++delta) {
      const std::uint32_t vertex = character_.correction_delta(delta).vertex;
      if (vertex >= vertex_count ||
          (delta > shape.first_delta && vertex <= character_.correction_delta(delta - 1).vertex)) {
        return fail(where + ": delta vertices must be below the mesh's vertex_count and increase");
      }
    }
    next_delta_ = static_cast<std::uint32_t>(delta_end);
    return true;
  }

  // export_mode 2 (corrections) or 3 (both) exactly when CORR holds a mesh; both needs SOLV,
  // and with corrections alone no corrected mesh is also solved.
  bool mode() {
    const std::uint32_t mode = character_.info().export_mode;
    const bool corrected = character_.corrected_mesh_count() > 0;
    const bool named = mode == static_cast<std::uint32_t>(ExportMode::corrections) ||
                       mode == static_cast<std::uint32_t>(ExportMode::both);
    if (corrected != named) {
      return fail("info: export_mode must be corrections or both exactly when CORR holds a corrected mesh");
    }
    if (mode == static_cast<std::uint32_t>(ExportMode::both) && character_.solve_binding_count() == 0) {
      return fail("info: export_mode both needs Live Mesh solve meshes (SOLV)");
    }
    if (mode == static_cast<std::uint32_t>(ExportMode::corrections)) {
      for (std::uint32_t index = 0; index < character_.corrected_mesh_count(); ++index) {
        if (character_.mesh_solved(character_.corrected_mesh(index).mesh) != kNone) {
          return fail(label("mesh", index) + ": with export_mode corrections a corrected mesh is not also solved");
        }
      }
    }
    return true;
  }

  bool features() {
    if (character_.corrected_mesh_count() > 0 && (character_.required_features() & feature::corrections) == 0) {
      return fail("the file uses feature corrections but does not list it in required_features");
    }
    return true;
  }

  const Character& character_;
  LoadStatus& status_;
  std::uint32_t next_sample_ = 0;
  std::uint32_t next_shape_ = 0;
  std::uint32_t next_delta_ = 0;
};

// Interval of `value` among a driver's samples and the share of its upper end; outside the
// samples the nearest end holds.
void bracket(const Character& character, std::uint32_t first, std::uint32_t count, double value,
             std::uint32_t& lower, double& share) noexcept {
  if (value <= character.correction_sample(first)) {
    lower = 0;
    share = 0;
    return;
  }
  if (value >= character.correction_sample(first + count - 1)) {
    lower = count - 2;
    share = 1;
    return;
  }
  std::uint32_t low = 0;
  std::uint32_t high = count - 1;
  while (high - low > 1) {
    const std::uint32_t middle = low + (high - low) / 2;
    if (value >= character.correction_sample(first + middle)) {
      low = middle;
    } else {
      high = middle;
    }
  }
  const double from = character.correction_sample(first + low);
  const double to = character.correction_sample(first + low + 1);
  lower = low;
  share = (value - from) / (to - from);
}

}  // namespace

bool validate_corrections(const Character& character, LoadStatus& status) {
  return CorrectionsValidator(character, status).run();
}

std::uint32_t Character::mesh_corrections(std::uint32_t mesh) const noexcept {
  // Corrected meshes are stored in increasing mesh order (validated): a binary search finds one.
  std::uint32_t low = 0;
  std::uint32_t high = corrected_meshes_.count;
  while (low < high) {
    const std::uint32_t middle = low + (high - low) / 2;
    const std::uint32_t at = corrected_meshes_.get<CorrectedMeshRecord>(middle).mesh;
    if (at == mesh) {
      return middle;
    }
    if (at < mesh) {
      low = middle + 1;
    } else {
      high = middle;
    }
  }
  return kNone;
}

void Instance::init_corrections() {
  std::uint32_t largest = 0;
  for (std::uint32_t index = 0; index < character_->corrected_mesh_count(); ++index) {
    largest = std::max(largest, character_->mesh(character_->corrected_mesh(index).mesh).vertex_count);
  }
  correction_offsets_.assign(static_cast<std::size_t>(largest) * 2, 0.0);
}

bool Instance::mesh_corrected(std::uint32_t mesh) const noexcept {
  if (character_->mesh_corrections(mesh) == kNone) {
    return false;
  }
  if (skinning_only(mesh)) {
    return false;  // GAME-052: skinning-only mode skins by the weights alone
  }
  return character_->mesh_solved(mesh) == kNone || deformation_ == Deformation::corrections;
}

void Instance::node_frames(std::uint32_t node, double carried[6], double joint[6]) const noexcept {
  const Matrix& c = carried_[node];
  const Matrix& j = joint_[node];
  carried[0] = c.a;
  carried[1] = c.b;
  carried[2] = c.c;
  carried[3] = c.d;
  carried[4] = c.tx;
  carried[5] = c.ty;
  joint[0] = j.a;
  joint[1] = j.b;
  joint[2] = j.c;
  joint[3] = j.d;
  joint[4] = j.tx;
  joint[5] = j.ty;
}

bool Instance::corrections_prepare(std::uint32_t mesh) noexcept {
  if (!mesh_corrected(mesh)) {
    return false;
  }
  const CorrectedMeshRecord record = character_->corrected_mesh(character_->mesh_corrections(mesh));
  const std::uint32_t vertex_count = character_->mesh(mesh).vertex_count;
  std::fill(correction_offsets_.begin(), correction_offsets_.begin() + static_cast<std::ptrdiff_t>(vertex_count) * 2,
            0.0);
  const auto driver_value = [this](std::uint32_t index) {
    const CorrectionDriverRecord driver = character_->correction_driver(index);
    double carried[6];
    double joint[6];
    double reference[6];
    node_frames(driver.node, carried, joint);
    const bool referenced = driver.reference != kNone;
    if (referenced) {
      double unused[6];
      node_frames(driver.reference, reference, unused);
    }
    const auto kind = static_cast<CorrectionDriverKind>(driver.kind);
    return correction_driver_value(kind, correction_driver_raw(kind, carried, joint, referenced ? reference : nullptr),
                                   driver.rest);
  };
  for (std::uint32_t index = record.first_set; index < record.first_set + record.set_count; ++index) {
    const CorrectionSetRecord set = character_->correction_set(index);
    std::uint32_t lower_0 = 0;
    double share_0 = 0;
    bracket(*character_, set.first_sample, set.count_0, driver_value(set.driver_0), lower_0, share_0);
    std::uint32_t lower_1 = 0;
    double share_1 = 0;
    const bool pair = set.count_1 != 0;
    if (pair) {
      bracket(*character_, set.first_sample + set.count_0, set.count_1, driver_value(set.driver_1), lower_1, share_1);
    }
    // The (bi)linear blend of the shapes at the interval's corners.
    for (std::uint32_t corner = 0; corner < (pair ? 4u : 2u); ++corner) {
      const std::uint32_t step_0 = corner & 1u;
      const std::uint32_t step_1 = corner >> 1;
      double weight = step_0 != 0 ? share_0 : 1.0 - share_0;
      std::uint32_t shape_index = set.first_shape + lower_0 + step_0;
      if (pair) {
        weight *= step_1 != 0 ? share_1 : 1.0 - share_1;
        shape_index = set.first_shape + (lower_0 + step_0) * set.count_1 + lower_1 + step_1;
      }
      if (weight == 0.0) {
        continue;
      }
      const CorrectionShapeRecord shape = character_->correction_shape(shape_index);
      const double factor = weight * static_cast<double>(shape.scale);
      for (std::uint32_t delta = shape.first_delta; delta < shape.first_delta + shape.delta_count; ++delta) {
        const CorrectionDeltaRecord offset = character_->correction_delta(delta);
        correction_offsets_[offset.vertex * 2] += factor * offset.dx;
        correction_offsets_[offset.vertex * 2 + 1] += factor * offset.dy;
      }
    }
  }
  return true;
}

}  // namespace vecto_runtime
