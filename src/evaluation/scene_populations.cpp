#include "scene_populations.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/null_display.hpp"
#include "vecto/core/particle_evaluation.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace vecto::core {
namespace {
// FNV-1a over the identity's parts: stable across runs, independent of list order.
struct IdentityHash final {
  std::uint64_t value{14695981039346656037ull};
  IdentityHash& add(std::string_view text) noexcept {
    for (const char c : text) value = (value ^ std::uint8_t(c)) * 1099511628211ull;
    value = (value ^ 0xFFu) * 1099511628211ull;
    return *this;
  }
  IdentityHash& add(std::uint64_t number) noexcept {
    for (int shift = 0; shift < 64; shift += 8) value = (value ^ ((number >> shift) & 0xFFu)) * 1099511628211ull;
    return *this;
  }
};

double uniform_scale(const AffineTransform& m) noexcept {
  return std::sqrt(std::abs(m.a * m.d - m.b * m.c));
}

Point center_of(const Rect& rect) noexcept {
  return {rect.x + rect.width * .5, rect.y + rect.height * .5};
}

// The emitter's live particles (published by the physics stage; never simulated here).
PopulationMembers particle_members(const ParticleFrame& frame) {
  PopulationMembers result{PopulationKind::particles, {}};
  result.members.reserve(frame.particles.size());
  for (const auto& particle : frame.particles) {
    PopulationMember member;
    member.identity = IdentityHash{}
                          .add(particle.id.system().text())
                          .add(particle.id.stream().text())
                          .add(particle.id.ordinal)
                          .value;
    // Particles live in metres around the frame's origin (particle_field_position).
    member.position = {frame.origin.x + particle.position.x * frame.units_per_meter,
                       frame.origin.y + particle.position.y * frame.units_per_meter};
    const bool prototype_color = !particle.mapped_color && particle.prototype && particle.prototype->items &&
        !particle.prototype->items->empty();
    member.color = prototype_color ? particle.prototype->items->front().color : particle.color;
    member.color.alpha = 1;
    member.opacity = std::clamp(particle.opacity, 0., 1.);
    member.scale = particle.scale;
    result.members.push_back(member);
  }
  return result;
}

// One member per occurrence of the Cloner (several items of one clone share it); its
// position is the clone's placed origin.
PopulationMembers clone_members(const EvaluatedScene& scene, const Uuid& cloner) {
  PopulationMembers result{PopulationKind::cloner, {}};
  std::unordered_map<std::uint64_t, std::size_t> seen;
  for (const auto& item : scene.items) {
    const auto occurrence = std::ranges::find(item.clone_occurrences, cloner, &CloneOccurrence::cloner);
    if (occurrence == item.clone_occurrences.end()) continue;
    const auto identity = IdentityHash{}
                              .add(occurrence->source.text())
                              .add(occurrence->path)
                              .add(std::uint64_t(occurrence->index))
                              .value;
    if (!seen.try_emplace(identity, result.members.size()).second) continue;
    PopulationMember member;
    member.identity = identity;
    const auto& placed = occurrence->source_to_world;
    member.position = {placed.tx, placed.ty};
    member.color = item.color;
    member.opacity = std::clamp(item.color.alpha, 0., 1.);
    member.color.alpha = 1;
    member.scale = uniform_scale(placed);
    result.members.push_back(member);
  }
  return result;
}

// One member per generated slot of another generator (Blend steps, Repeat iterations,
// packed instances): the slot's identity, at the centre of its artwork.
PopulationMembers generated_members(const EvaluatedScene& scene, const Uuid& generator) {
  PopulationMembers result{PopulationKind::generator, {}};
  std::unordered_map<std::uint64_t, std::size_t> seen;
  std::vector<Rect> bounds;
  for (const auto& item : scene.items) {
    const auto slot = std::ranges::find(item.expansion_path, generator, &OccurrenceExpansion::owner);
    if (slot == item.expansion_path.end() || slot->kind != OccurrenceExpansionKind::generated_slot) continue;
    const auto identity = IdentityHash{}.add(slot->source_root.text()).add(std::uint64_t(slot->index)).value;
    const auto [found, inserted] = seen.try_emplace(identity, result.members.size());
    if (!inserted) {
      bounds[found->second] = united(bounds[found->second], item.visual_bounds);
      continue;
    }
    PopulationMember member;
    member.identity = identity;
    member.color = item.color;
    member.opacity = std::clamp(item.color.alpha, 0., 1.);
    member.color.alpha = 1;
    member.scale = uniform_scale(item.world_matrix);
    result.members.push_back(member);
    bounds.push_back(item.visual_bounds);
  }
  for (std::size_t i = 0; i < result.members.size(); ++i) result.members[i].position = center_of(bounds[i]);
  return result;
}

// A Group's direct children: each child's origin, authored opacity and the colour of
// its first published item.
PopulationMembers child_members(const Document& document, const EvaluatedScene& scene, const Uuid& group) {
  PopulationMembers result{PopulationKind::group, {}};
  const auto* children = document.children_of(group);
  if (!children) return result;
  for (const auto& child : *children) {
    const auto world = document.world_matrix(child);
    if (!world) continue;
    PopulationMember member;
    member.identity = IdentityHash{}.add(child.text()).value;
    member.position = {world->tx, world->ty};
    member.opacity = std::clamp(document.opacity_of(child).value_or(1.), 0., 1.);
    member.scale = uniform_scale(*world);
    const auto item = std::ranges::find(scene.items, child, &DrawItem::owner);
    if (item != scene.items.end()) member.color = item->color;
    member.color.alpha = 1;
    result.members.push_back(member);
  }
  return result;
}
} // namespace

ScenePopulations::ScenePopulations(const Document& document, const EvaluatedScene& scene,
                                   std::shared_ptr<const std::vector<ParticleFrame>> particles) noexcept
    : document_(document), scene_(scene), particles_(std::move(particles)) {}

std::shared_ptr<const PopulationMembers> ScenePopulations::find(const Uuid& object) const {
  const std::lock_guard lock(mutex_);
  if (const auto found = resolved_.find(object); found != resolved_.end()) return found->second;
  auto members = resolve(object);
  std::shared_ptr<const PopulationMembers> result;
  if (members.kind != PopulationKind::none) result = std::make_shared<const PopulationMembers>(std::move(members));
  resolved_.emplace(object, result);
  return result;
}

PopulationMembers ScenePopulations::resolve(const Uuid& object) const {
  if (particles_)
    if (const auto frame = std::ranges::find(*particles_, object, &ParticleFrame::owner); frame != particles_->end())
      return particle_members(*frame);
  if (std::ranges::any_of(scene_.items, [&](const DrawItem& item) {
        return std::ranges::any_of(item.clone_occurrences, [&](const CloneOccurrence& occurrence) {
          return occurrence.cloner == object;
        });
      }))
    return clone_members(scene_, object);
  if (std::ranges::any_of(scene_.items, [&](const DrawItem& item) {
        return std::ranges::any_of(item.expansion_path, [&](const OccurrenceExpansion& slot) {
          return slot.owner == object && slot.kind == OccurrenceExpansionKind::generated_slot;
        });
      }))
    return generated_members(scene_, object);
  // A plain Group (Null) with children; Cameras, 3D layers and other roles stay one light,
  // and so does a generator that published nothing (hidden): never its sources.
  if (document_.find_generate_modifier(object) || document_.find_blend(object)) return {};
  const auto* group = document_.find_group(object);
  const auto* children = group && plain_null(*group) ? document_.children_of(object) : nullptr;
  if (children && !children->empty()) return child_members(document_, scene_, object);
  return {};
}

bool document_reads_populations(const Document& document) noexcept {
  return std::ranges::any_of(document.appearance.style_definitions(), [](const StyleDefinitionIntent& definition) {
    return std::ranges::any_of(definition.effects, [](const EffectEntry& effect) {
      return effect.type == EffectType::lens_flare && effect.enabled && effect.lens_flare_light &&
          effect.lens_flare.source_mode == LensFlareSourceMode::object;
    });
  });
}
} // namespace vecto::core
