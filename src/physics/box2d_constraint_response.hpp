#pragma once

#include "physics_constraint_response.hpp"
#include <box2d/box2d.h>

namespace vecto::physics {
// Native handles remain confined to the adapter. Capture is read-only; callers
// commit pressure/external forces once and let native joints/contacts supply their
// own reaction. Applying a predicted native reaction again would double it.
struct Box2dConstraintSnapshot {
  response::Island island;
  std::vector<b2BodyId> bodies;
  std::vector<b2JointId> joints;
  std::string diagnostic;
  [[nodiscard]] bool ok() const { return diagnostic.empty(); }
};
// Qualified response: one revolute connection, with a torsional spring only at
// the COM, including pose integration and final relaxation. Unsupported native state
// is diagnosed, never replaced by a free body or infinitely stiff spring.
Box2dConstraintSnapshot capture_constraint_response(b2BodyId driven, double dt, core::Point gravity);
// The world owner supplies its actual tuning; native getters do not expose it.
// One dynamic polygon/circle pair, no joints, friction, restitution, rolling
// resistance or material/pre-solve callbacks. The polygon is the driven body.
struct Box2dContactTuning { double hertz{}, damping{}, push_speed{}; };
Box2dConstraintSnapshot capture_contact_response(b2ShapeId polygon, b2ShapeId circle, double dt,
                                                core::Point gravity, Box2dContactTuning tuning);
} // namespace vecto::physics
