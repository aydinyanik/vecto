#pragma once
#include "vecto/core/particle_evaluation.hpp"
#include "vecto/core/evaluator.hpp"

namespace vecto::core {
[[nodiscard]] bool same_particle_items(std::span<const DrawItem>,std::span<const DrawItem>);
[[nodiscard]] std::shared_ptr<const ParticlePrototype> prepare_particle_prototype(
    const Uuid&,std::vector<DrawItem>,std::vector<DrawItem> collision,
    const AffineTransform& collection_inverse,const RigidBodyIntent*,double units_per_meter,
    std::stop_token = {});
[[nodiscard]] std::shared_ptr<const ParticlePrototype> particle_circle_prototype(
    const Uuid&,double radius,double units_per_meter,
    std::shared_ptr<const std::vector<DrawItem>> items = {});
} // namespace vecto::core
