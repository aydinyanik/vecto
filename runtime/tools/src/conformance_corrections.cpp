// GAME-013: conformance of pose-driven corrections (conformance_corrections.hpp).

#include "conformance_corrections.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace vecto_runtime::tools::corrections_reference {

namespace {

std::string number_text(double value) {
  char buffer[40];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

}  // namespace

bool compare_mesh(const Character& character, const Instance& instance, std::uint32_t mesh,
                  std::span<const Vertex> vertices, const std::vector<double>& expected, const std::string& pose,
                  std::string_view slot, ConformResult& result) {
  if (!instance.mesh_corrected(mesh)) {
    return false;
  }
  const CorrectedMeshRecord record = character.corrected_mesh(character.mesh_corrections(mesh));
  const double limit = static_cast<double>(record.drift_max) + result.position_limit;
  result.drift_limit = std::max(result.drift_limit, limit);
  for (std::size_t vertex = 0; vertex < vertices.size() && vertex * 2 + 1 < expected.size(); ++vertex) {
    // The drift is a distance in the plane, as the exporter measures it.
    const double dx = vertices[vertex].x - expected[vertex * 2];
    const double dy = vertices[vertex].y - expected[vertex * 2 + 1];
    const double difference = std::sqrt(dx * dx + dy * dy);
    ++result.values;
    ++result.drift_values;
    result.largest_drift = std::max(result.largest_drift, difference);
    if (!(difference <= limit) && result.failures++ == 0) {
      result.first_failure = pose + ": " + std::string(slot) + " vertex " + std::to_string(vertex) +
                             " drifts by " + number_text(difference) + " (the file states " +
                             number_text(record.drift_max) + ", allowed " + number_text(limit) + ")";
    }
  }
  return true;
}

void compare_both(const Character& character, Instance& instance, const std::vector<std::uint32_t>& mesh_slots,
                  const std::vector<std::optional<std::vector<double>>>& expected, const std::string& pose,
                  ConformResult& result) {
  bool both = false;
  for (std::uint32_t index = 0; index < character.corrected_mesh_count() && !both; ++index) {
    both = character.mesh_solved(character.corrected_mesh(index).mesh) != kNone;
  }
  if (!both || instance.deformation() == Deformation::corrections) {
    return;
  }
  const Deformation own = instance.deformation();
  std::vector<std::uint8_t> before(character.mesh_count(), 0);
  for (std::uint32_t mesh = 0; mesh < character.mesh_count(); ++mesh) {
    before[mesh] = instance.mesh_corrected(mesh) ? 1 : 0;
  }
  instance.set_deformation(Deformation::corrections);
  Pose corrected;
  instance.pose(corrected);
  for (std::size_t row = 0; row < mesh_slots.size() && row < expected.size(); ++row) {
    if (!expected[row]) {
      continue;
    }
    for (const DrawItem& draw : corrected.draws()) {
      const AttachmentRecord attachment = character.attachment(draw.attachment);
      if (draw.slot != mesh_slots[row] || attachment.kind != static_cast<std::uint32_t>(AttachmentKind::mesh) ||
          before[attachment.data] != 0 || draw.index_count == 0) {
        continue;
      }
      std::uint32_t first = corrected.indices()[draw.first_index];
      for (std::uint32_t index = 0; index < draw.index_count; ++index) {
        first = std::min(first, corrected.indices()[draw.first_index + index]);
      }
      const std::uint32_t count = character.mesh(attachment.data).vertex_count;
      const std::string_view name = character.string(character.slot(mesh_slots[row]).name);
      compare_mesh(character, instance, attachment.data, corrected.vertices().subspan(first, count), *expected[row],
                   pose + " (corrections)", name, result);
    }
  }
  instance.set_deformation(own);
}

}  // namespace vecto_runtime::tools::corrections_reference
