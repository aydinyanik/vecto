#include "box2d_constraint_response.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::physics {
Box2dConstraintSnapshot capture_contact_response(b2ShapeId polygon, b2ShapeId circle, double dt,
                                                core::Point gravity, Box2dContactTuning tuning) {
  Box2dConstraintSnapshot out;
  const auto fail = [&](const char* message) { out.diagnostic = message; return out; };
  if (!b2Shape_IsValid(polygon) || !b2Shape_IsValid(circle) || b2Shape_GetType(polygon) != b2_polygonShape ||
      b2Shape_GetType(circle) != b2_circleShape || !(dt > 0 && dt <= response::max_step_seconds) ||
      !std::isfinite(gravity.x) || !std::isfinite(gravity.y) || !(tuning.hertz >= 0 && tuning.hertz <= 1e5) ||
      !(tuning.damping >= 0 && tuning.damping <= 1e3) || !(tuning.push_speed >= 0 && tuning.push_speed <= 1e4))
    return fail("Invalid native single-contact response input");
  out.bodies = {b2Shape_GetBody(polygon), b2Shape_GetBody(circle)};
  if (B2_ID_EQUALS(out.bodies[0], out.bodies[1]) ||
      b2StoreWorldId(b2Body_GetWorld(out.bodies[0])) != b2StoreWorldId(b2Body_GetWorld(out.bodies[1])))
    return fail("Native contact endpoints must be distinct bodies in one world");
  const auto a_filter = b2Shape_GetFilter(polygon), b_filter = b2Shape_GetFilter(circle);
  const bool collides = a_filter.groupIndex != 0 && a_filter.groupIndex == b_filter.groupIndex ? a_filter.groupIndex > 0 :
      (a_filter.maskBits & b_filter.categoryBits) != 0 && (b_filter.maskBits & a_filter.categoryBits) != 0;
  if (!collides) return fail("Native contact pair is filtered out");
  for (const auto shape : {polygon, circle}) {
    const auto material = b2Shape_GetSurfaceMaterial(shape);
    if (b2Shape_IsSensor(shape) || material.friction != 0 || material.restitution != 0 || material.rollingResistance != 0)
      return fail("Sensor, friction, restitution or rolling contact response is not implemented");
  }
  for (const auto body : out.bodies) {
    if (b2Body_GetType(body) != b2_dynamicBody || !b2Body_IsEnabled(body) ||
        b2Body_GetLinearDamping(body) != 0 || b2Body_GetAngularDamping(body) != 0 ||
        b2Body_GetJointCount(body) != 0 || b2Body_GetShapeCount(body) != 1)
      return fail("Contact response requires two enabled, undamped, single-shape dynamic bodies without joints");
    if (b2Body_GetContactCapacity(body) > 1) return fail("Multiple native contact response is not implemented");
    b2ContactData data{};
    if (b2Body_GetContactData(body, &data, 1) == 1 &&
        !((B2_ID_EQUALS(data.shapeIdA, polygon) && B2_ID_EQUALS(data.shapeIdB, circle)) ||
          (B2_ID_EQUALS(data.shapeIdB, polygon) && B2_ID_EQUALS(data.shapeIdA, circle))))
      return fail("Unmodeled native contact endpoint");
    const double mass = b2Body_GetMass(body), inertia = b2Body_GetRotationalInertia(body);
    if (!(mass > 0)) return fail("Invalid native contact mass");
    const auto v = b2Body_GetLinearVelocity(body);
    const double scale = dt * b2Body_GetGravityScale(body);
    out.island.bodies.push_back({1 / mass, inertia > 0 ? 1 / inertia : 0,
        {{v.x + scale * gravity.x, v.y + scale * gravity.y}, b2Body_GetAngularVelocity(body)}});
  }
  out.island.normalized_euler_rotation = true;
  const auto polygon_shape = b2Shape_GetPolygon(polygon);
  const auto circle_shape = b2Shape_GetCircle(circle);
  const auto manifold = b2CollidePolygonAndCircle(&polygon_shape, b2Body_GetTransform(out.bodies[0]),
                                                 &circle_shape, b2Body_GetTransform(out.bodies[1]));
  if (manifold.pointCount > 1) return fail("Multiple manifold point response is not implemented");
  if (manifold.pointCount == 1) {
    const auto& point = manifold.points[0];
    const auto n = manifold.normal;
    std::array<b2Vec2, 2> arm{point.anchorA, point.anchorB};
    for (int k = 0; k < 2; ++k) arm[k] = b2Sub(arm[k], b2RotateVector(b2Body_GetRotation(out.bodies[k]),
                                                                              b2Body_GetLocalCenterOfMass(out.bodies[k])));
    // The native solver reconstructs this float separation even before moving.
    const float base = point.separation - b2Dot(b2Sub(arm[1], arm[0]), n);
    const float separation = base + b2Dot(b2Sub(arm[1], arm[0]), n);
    response::Row row; row.bodies = {0, 1}; row.unilateral = true;
    row.jacobian = {response::Motion{{-n.x, -n.y}, -b2Cross(arm[0], n)},
                    response::Motion{{n.x, n.y}, b2Cross(arm[1], n)}};
    double inverse = 0;
    for (int k = 0; k < 2; ++k) inverse += out.island.bodies[k].inverse_mass +
        out.island.bodies[k].inverse_inertia * row.jacobian[k].angular * row.jacobian[k].angular;
    if (separation > 0) row.target = -separation / dt;
    else if (tuning.hertz > 0) {
      const double frequency = 2 * std::numbers::pi * std::min(tuning.hertz, .125 / dt);
      const double denominator = 2 * tuning.damping + dt * frequency;
      row.compliance = inverse / (dt * frequency * denominator);
      row.target = -std::max(frequency / denominator * separation, -tuning.push_speed);
    }
    out.island.rows.push_back(row);
    out.island.contact_relaxation = response::ContactRelaxation{
        {core::Point{arm[0].x, arm[0].y}, core::Point{arm[1].x, arm[1].y}}, {n.x, n.y}, point.separation, dt};
  }
  response::valid(out.island, out.diagnostic);
  return out;
}
} // namespace vecto::physics
