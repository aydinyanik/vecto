#include "box2d_constraint_response.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::physics {
namespace {
response::Motion motion(b2Vec2 v, double w) { return {{v.x, v.y}, w}; }
template<class Id> std::size_t index(const std::vector<Id>& values, Id id) {
  for (std::size_t i = 0; i < values.size(); ++i) if (B2_ID_EQUALS(values[i], id)) return i;
  return values.size();
}
} // namespace

Box2dConstraintSnapshot capture_constraint_response(b2BodyId driven, double dt, core::Point gravity) {
  Box2dConstraintSnapshot out;
  const auto fail = [&](const char* message) { out.diagnostic = message; return out; };
  if (!b2Body_IsValid(driven) || b2Body_GetType(driven) != b2_dynamicBody ||
      !(dt > 0 && dt <= response::max_step_seconds) || !std::isfinite(gravity.x) || !std::isfinite(gravity.y))
    return fail("Invalid native constraint response input");
  out.bodies.push_back(driven);
  // Do not traverse through prescribed bodies: unrelated islands sharing the
  // world's ground body are not one response island.
  for (std::size_t i = 0; i < out.bodies.size(); ++i) {
    const auto body = out.bodies[i];
    if (!b2Body_IsEnabled(body)) return fail("Disabled native constraint endpoint");
    if (b2Body_GetType(body) != b2_dynamicBody) continue;
    if (b2Body_GetLinearDamping(body) != 0 || b2Body_GetAngularDamping(body) != 0)
      return fail("Native damping response is not implemented");
    if (b2Body_GetContactCapacity(body) != 0)
      return fail("Native contact island response is not implemented");
    const auto count = b2Body_GetJointCount(body);
    if (count > int(response::max_rows)) return fail("Native constraint island joint budget exhausted");
    std::array<b2JointId, response::max_rows> joints{};
    const int written = b2Body_GetJoints(body, joints.data(), count);
    for (int k = 0; k < written; ++k) {
      const auto joint = joints[k];
      if (index(out.joints, joint) < out.joints.size()) continue;
      if (out.joints.size() == response::max_rows) return fail("Native constraint island joint budget exhausted");
      if (b2Joint_GetType(joint) != b2_revoluteJoint || b2RevoluteJoint_IsMotorEnabled(joint) || b2RevoluteJoint_IsLimitEnabled(joint))
        return fail("Native joint type, motor or limit response is not implemented");
      out.joints.push_back(joint);
      if (out.joints.size() > 1) return fail("Multi-joint native phase response is not implemented");
      for (const auto endpoint : {b2Joint_GetBodyA(joint), b2Joint_GetBodyB(joint)}) {
        if (index(out.bodies, endpoint) < out.bodies.size()) continue;
        if (out.bodies.size() == response::max_bodies) return fail("Native constraint island body budget exhausted");
        out.bodies.push_back(endpoint);
      }
    }
  }
  for (const auto body : out.bodies) {
    const bool dynamic = b2Body_GetType(body) == b2_dynamicBody;
    const double mass = b2Body_GetMass(body), inertia = b2Body_GetRotationalInertia(body);
    auto velocity = motion(b2Body_GetLinearVelocity(body), b2Body_GetAngularVelocity(body));
    if (dynamic) {
      if (!(mass > 0)) return fail("Invalid native response mass");
      const double scale = b2Body_GetGravityScale(body) * dt;
      velocity.linear.x += gravity.x * scale; velocity.linear.y += gravity.y * scale;
    }
    out.island.bodies.push_back({dynamic ? 1 / mass : 0, dynamic && inertia > 0 ? 1 / inertia : 0, velocity});
  }
  int springs = 0;
  out.island.normalized_euler_rotation = true;
  for (const auto joint : out.joints) {
    const auto a = b2Joint_GetBodyA(joint), b = b2Joint_GetBodyB(joint);
    const auto ia = index(out.bodies, a), ib = index(out.bodies, b);
    const auto ra = b2Sub(b2Body_GetWorldPoint(a, b2Joint_GetLocalAnchorA(joint)), b2Body_GetWorldCenterOfMass(a));
    const auto rb = b2Sub(b2Body_GetWorldPoint(b, b2Joint_GetLocalAnchorB(joint)), b2Body_GetWorldCenterOfMass(b));
    const bool off_centre = b2Length(ra) > 1e-7f || b2Length(rb) > 1e-7f;
    if (off_centre && b2RevoluteJoint_IsSpringEnabled(joint))
      return fail("Off-centre torsional spring phase coupling is not implemented");
    if (out.island.rows.size() + 3 > response::max_rows) return fail("Native constraint island row budget exhausted");
    float hertz{}, damping_ratio{}; b2Joint_GetConstraintTuning(joint, &hertz, &damping_ratio);
    const double point_omega = 2 * std::numbers::pi * std::min(double(hertz), .25 / dt);
    const double point_beta = point_omega > 0 ? point_omega / (2 * damping_ratio + dt * point_omega) : 0;
    const double compliance_scale = point_omega > 0 ? 1 / (dt * point_omega * (2 * damping_ratio + dt * point_omega)) : 0;
    const auto& body_a = out.island.bodies[ia]; const auto& body_b = out.island.bodies[ib];
    const double inverse_mass = body_a.inverse_mass + body_b.inverse_mass;
    const double xx = inverse_mass + ra.y * double(ra.y) * body_a.inverse_inertia + rb.y * double(rb.y) * body_b.inverse_inertia;
    const double yy = inverse_mass + ra.x * double(ra.x) * body_a.inverse_inertia + rb.x * double(rb.x) * body_b.inverse_inertia;
    const double xy = -ra.x * double(ra.y) * body_a.inverse_inertia - rb.x * double(rb.y) * body_b.inverse_inertia;
    // Native point softness scales the FULL 2x2 effective mass. Its principal
    // axes give two diagonal-compliance rows without dropping the cross term.
    const double principal_angle = off_centre ? .5 * std::atan2(2 * xy, xx - yy) : 0;
    const auto separation = b2Sub(b2Body_GetWorldPoint(b, b2Joint_GetLocalAnchorB(joint)),
                                  b2Body_GetWorldPoint(a, b2Joint_GetLocalAnchorA(joint)));
    if (off_centre) out.island.point_relaxation = response::PointRelaxation{{ia, ib}, {{{ra.x, ra.y}, {rb.x, rb.y}}}, dt};
    for (int axis = 0; axis < 2; ++axis) {
      const core::Point n = axis ? core::Point{-std::sin(principal_angle), std::cos(principal_angle)} : core::Point{std::cos(principal_angle), std::sin(principal_angle)};
      response::Row row; row.bodies = {ia, ib};
      row.jacobian[0] = {{-n.x, -n.y}, -(ra.x * n.y - ra.y * n.x)};
      row.jacobian[1] = {n, rb.x * n.y - rb.y * n.x};
      if (!off_centre) out.island.relaxed_rows.push_back(row);
      row.compliance = compliance_scale * (n.x * n.x * xx + 2 * n.x * n.y * xy + n.y * n.y * yy);
      row.target = -point_beta * (n.x * separation.x + n.y * separation.y);
      out.island.rows.push_back(row);
    }
    if (!b2RevoluteJoint_IsSpringEnabled(joint)) continue;
    const double frequency = b2RevoluteJoint_GetSpringHertz(joint), damping = b2RevoluteJoint_GetSpringDampingRatio(joint);
    if (!(frequency > 0) || ++springs > 1) return fail("Multiple or zero-Hertz native spring response is not implemented");
    const double inverse_inertia = out.island.bodies[ia].inverse_inertia + out.island.bodies[ib].inverse_inertia;
    if (inverse_inertia == 0) continue;
    // Locked Box2D solves its rotational spring before integration, then again
    // using the integrated angle. For the independent central torsional mode:
    // lambda1=-(Jv+beta*C)/(D+gamma), C1=C+h*(Jv+D*lambda1),
    // lambda2=-(Jv+beta*C1)/(D+gamma). Condense BOTH phases into one
    // compliant row; a single implicit-Euler row would overstate stiffness.
    const double omega = 2 * std::numbers::pi * frequency;
    const double beta = omega / (2 * damping + dt * omega);
    const double gamma = inverse_inertia / (dt * omega * (2 * damping + dt * omega));
    const double denominator = inverse_inertia + gamma;
    const double gain = 1 + beta * dt * gamma / denominator;
    const double angle = std::remainder(double(b2RevoluteJoint_GetAngle(joint)) + b2Joint_GetReferenceAngle(joint) -
        b2RevoluteJoint_GetTargetAngle(joint), 2 * std::numbers::pi);
    response::Row row; row.bodies = {ia, ib};
    row.jacobian[0].angular = -1; row.jacobian[1].angular = 1;
    row.compliance = denominator / gain - inverse_inertia;
    row.target = -beta * (1 - beta * dt * inverse_inertia / denominator) * angle / gain;
    out.island.relaxed_rows.push_back(row);
    row.compliance = gamma; row.target = -beta * angle;
    out.island.rows.push_back(row);
  }
  response::valid(out.island, out.diagnostic);
  return out;
}
} // namespace vecto::physics
