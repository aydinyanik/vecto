#pragma once

#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/field_layer_evaluation.hpp"
#include "spatial_field_sampler.hpp"
#include <array>
#include <span>

namespace vecto::core {

// Compile bounded layers once per tick, after placement/property sampling;
// the referenced Fields must remain alive and unchanged while sampling sites.
class PhysicsForceFieldSampler final {
 public:
   explicit PhysicsForceFieldSampler(std::span<const PhysicsForceField> fields, std::optional<double> frame = {},
       std::span<const std::vector<PhysicsForceField>> sampled_history = {});
  [[nodiscard]] explicit operator bool() const noexcept { return valid_; }
  [[nodiscard]] double operator()(Point point, std::uint32_t key) const noexcept;
  [[nodiscard]] double sample_particle(SpatialPoint point, std::uint32_t key,
      std::uint32_t member, std::uint32_t count, bool spatial) const noexcept;
  [[nodiscard]] std::string_view spatial_warning() const noexcept { return spatial_warning_; }

 private:
  std::span<const PhysicsForceField> fields_;
  std::array<AffineTransform, 256> to_fields_;
  FieldLayerProgram program_;
  std::vector<std::vector<PhysicsForceField>> history_;
  std::vector<std::vector<AffineTransform>> history_inverses_;
  std::vector<FieldLayerProgram> history_programs_;
  FieldLayerProgram::HistoryPlan history_plan_;
  std::vector<std::optional<SpatialFieldFrame>> spatial_frames_;
  std::vector<std::vector<std::optional<SpatialFieldFrame>>> spatial_history_;
  std::string spatial_warning_;
  bool valid_{true};
};

}  // namespace vecto::core
