#pragma once
// API-029 3D GPU particles (docs/slices/API-029-particles.md): a side-effect free describe of 3D Particle Systems and
// their particle objects in hierarchy order; particle objects of every role through API-006's creation flow
// (CreationCommands::create_particles_3d); the Color over Life / Color along Trail gradient through the inspector's
// FieldCommands::set_particle_look_gradient over explicit IDs.
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/material.hpp"
#include "vecto/core/noise.hpp"
#include "vecto/core/particles_3d.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kParticleTargets = 64, kParticleDescribed = 256, kParticleGradientStops = 256;

struct ParticleProfileView final {
  std::string name;  // particle-size-life, particle-opacity-life, particle-trail-width, particle-trail-opacity
  std::vector<SplineProfilePoint> points;
};
struct ParticleForceView final {
  std::string force, kind;
  double multiplier{};
};
struct ParticleObjectView final {
  std::string id, name, role, system;
  std::optional<std::string> parent;
  std::size_t depth{};  // 0: the system
  bool enabled{};
  std::vector<std::pair<std::string, AnimationValue>> values;  // authored base of every applicable particles3d.*
  std::optional<std::string> event_source, change_target;      // structural references (nil: none)
  std::optional<std::string> emitter_source;                     // an Image or Object emitter's picked source (image, paint layer, glTF model, Solid, 2D object)
  // The Material an Emitter, Group or System resolves (shader-graph.md 4.3) and the tag it comes
  // from (its own or a parent's); nil without one.
  std::optional<std::string> material, material_tag;
  std::string condition_test;                                  // a Condition's test text
  std::vector<std::string> conditions;                         // enclosing Conditions, outermost first
  std::vector<std::string> sources;  // direct non-particle children: Shape sources, Follow Path paths, Sprite frames
  std::vector<std::string> avoid_objects;  // an Avoid's Objects list: Solids and glTF models, in list order
  std::vector<std::string> surface_objects;  // a Follow Surface's Surfaces list: Solids and glTF models, in list order
  std::vector<std::string> form_objects;     // a Form's Objects list: Solids and glTF models, in list order
  std::vector<ParticleProfileView> profiles;
  std::vector<GradientStop> gradient;  // Color over Life (Emitter/Group) or Color along Trail (Trail)
  std::vector<ParticleForceView> forces;  // forces targeting this System or Group
};
struct ParticleDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<ParticleObjectView> objects;
  bool truncated{};
  AutomationState state;
};

struct ParticleGradientStop final {
  std::string id;  // empty: a new stop
  double offset{};
  Color color{};
  GradientStopInterpolation interpolation{GradientStopInterpolation::linear};
  double midpoint{0.5};
};
struct ParticleGradientRequest final {
  std::vector<std::string> targets;  // Emitters/Groups, or Trails with `trail`
  std::vector<ParticleGradientStop> stops;
  bool trail{}, replace_values{};
};
// The whole object list of Avoid operators (Objects) or Follow Surface operators (Surfaces).
struct ParticleObjectsRequest final {
  Particle3DRole role{Particle3DRole::avoid};  // avoid or surface_follow
  std::vector<std::string> targets;  // operators of `role`
  std::vector<std::string> objects;  // the whole list, in order: Solids and glTF models (at most 8)
};
struct ParticleEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};
// The particle role tokens API-029 creates as `particles.<token>` (kParticle3DRoles ids).
[[nodiscard]] std::vector<std::string> automation_particle_kinds();
}  // namespace vecto::core
