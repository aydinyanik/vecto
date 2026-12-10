#pragma once
#include "vecto/core/physics_evaluation.hpp"

namespace vecto::core {
struct DrawItem;
// Direct objects and occurrences share particle mass, material sampling and identity.
// All mesh/source coordinates here are artboard-local.
void append_soft_body_instance(const Document& authored,const RigidBodyIntent& tag,
    PhysicsDefinition::SoftBody soft,const AffineTransform& initial,
    PhysicsDefinition& output,std::stop_token stop);
void append_soft_cloner_occurrence(const Document& authored,const RigidBodyIntent& tag,
    const std::vector<const DrawItem*>& items,const Uuid& owner,
    const AffineTransform& initial,const AffineTransform& board_inverse,
    PhysicsDefinition& output,std::stop_token stop);
}
