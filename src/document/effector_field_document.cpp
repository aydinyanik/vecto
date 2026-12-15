#include "vecto/core/object_constraint.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/particles_3d.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/time_field_dependencies.hpp"
#include "replacement_validation.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

namespace vecto::core {
namespace {
std::string display_name(std::string_view kind, std::string_view suffix) {
  std::string result{kind};
  if (!result.empty()) result.front() = static_cast<char>(std::toupper(
      static_cast<unsigned char>(result.front())));
  result += ' '; result += suffix;
  return result;
}
std::vector<SplineProfilePoint> profile(double low, double high) {
  const double range = high - low;
  return {{make_uuid_v7(), 0.0, low, {}, {1.0 / 3.0, range / 3.0}},
          {make_uuid_v7(), 1.0, high, {-1.0 / 3.0, -range / 3.0}, {}}};
}
void initialize_noise(ScalarNoiseSettings& noise) {
  noise.remap = default_noise_remap();
}
}

const std::vector<EffectorIntent>& Document::effectors() const noexcept { return effectors_; }
const std::vector<FieldIntent>& Document::fields() const noexcept { return fields_; }
const EffectorIntent* Document::find_effector(const Uuid& id) const noexcept {
  return indexed(effectors_, id);
}
const FieldIntent* Document::find_field(const Uuid& id) const noexcept {
  return indexed(fields_, id);
}

const SoundObjectIntent* Document::find_sound(const Uuid& id) const noexcept {
  if (const auto* value = find_effector(id); value && value->kind == EffectorKind::sound) return value;
  if (const auto* value = find_field(id); value && value->kind == FieldKind::sound) return value;
  return nullptr;
}

bool Document::replace_sound(const Uuid& id, SoundObjectIntent replacement) noexcept {
  if (const auto* source = find_effector(id); source && source->kind == EffectorKind::sound) {
    auto next = *source;
    static_cast<SoundObjectIntent&>(next) = std::move(replacement);
    return replace_effector(id, std::move(next));
  }
  if (const auto* source = find_field(id)) {
    auto next = *source;
    static_cast<SoundObjectIntent&>(next) = std::move(replacement);
    return replace_field(id, std::move(next));
  }
  return false;
}

Uuid Document::create_effector(EffectorKind kind, const HierarchyTarget& target,
                               TransformIntent transform) {
  const auto* board = find_artboard(target.artboard);
  if (!board || (target.parent && (!children_of(*target.parent) || find_instance(*target.parent))) ||
      board->locks.contains(LockScope::hierarchy) ||
      (target.parent && effective_lock(*target.parent, LockScope::hierarchy, true))) return {};
  EffectorIntent value;
  value.id = make_uuid_v7(); value.kind = kind; value.transform = std::move(transform);
  value.name = display_name(kind == EffectorKind::shader ? "noise" : effector_kind_name(kind), "Effector");
  if (kind == EffectorKind::random) {
    value.channels.position = {50.0, 50.0}; value.channels.rotation = 30.0;
    value.channels.scale = {0.2, 0.2};
  } else if (kind == EffectorKind::plain || kind == EffectorKind::step || kind == EffectorKind::sound) {
    value.channels.position = {0.0, -50.0};
  }
  if (kind == EffectorKind::step) value.step_progress_remap = profile(0.0, 1.0);
  if (kind == EffectorKind::sampler) value.sampler_remap = profile(0.0, 1.0);
  if (kind == EffectorKind::sound) {
    value.sound_envelope = default_sound_envelope(); value.sound_response = default_sound_response();
  }
  if (kind == EffectorKind::shader) initialize_noise(value.shader_noise);
  if (!valid_effector_intent(value)) return {};
  append(effectors_, value);
  if (!attach(value.id, target)) { pop_back(effectors_); return {}; }
  if (kind == EffectorKind::sampler) {
    PathContourIntent contour;
    contour.id = make_uuid_v7();
    contour.anchors = {{make_uuid_v7(), {-100.0, 0.0}}, {make_uuid_v7(), {100.0, 0.0}}};
    contour.segments = {make_uuid_v7()};
    const auto probe = create_path({target.artboard, value.id}, {}, {std::move(contour)});
    if (probe.text().empty()) { detach(value.id); pop_back(effectors_); return {}; }
    auto path = *find_path(probe);
    path.name = "Probe";
    (void)replace_path(probe, std::move(path));
  }
  mark_object_changed({value.id}, true);
  return value.id;
}

Uuid Document::create_field(FieldKind kind, const HierarchyTarget& target,
                            TransformIntent transform) {
  const auto* board = find_artboard(target.artboard);
  if (!board || (target.parent && (!children_of(*target.parent) || find_instance(*target.parent))) ||
      board->locks.contains(LockScope::hierarchy) ||
      (target.parent && effective_lock(*target.parent, LockScope::hierarchy, true))) return {};
  FieldIntent value;
  value.id = make_uuid_v7(); value.kind = kind; value.transform = std::move(transform);
  value.name = kind == FieldKind::selection_set ? "Selection Set Field" : kind == FieldKind::particle_property ? "Particle Property Field" : kind == FieldKind::color_range ? "Color Range Field" : kind == FieldKind::optical_flow ? "Optical Flow Field" : kind == FieldKind::depth_ai ? "Depth (AI) Field" : kind == FieldKind::data_source ? "Data Source Field" : display_name(field_kind_name(kind), "Field");
  value.remap = profile(0.0, 1.0);
  // Field Type can be keyed; dormant profile points need stable authored IDs too.
  value.path_along_remap = profile(0.0, 1.0);
  value.sound_envelope = default_sound_envelope();
  value.sound_response = default_sound_response();
  if (kind == FieldKind::noise) initialize_noise(value.noise);
  if (!valid_field_intent(value)) return {};
  append(fields_, value);
  if (!attach(value.id, target)) { pop_back(fields_); return {}; }
  mark_object_changed({value.id}, true);
  return value.id;
}

bool Document::assign_effector(const Uuid& owner, const Uuid& effector,
                               double strength) {
  if (!find_effector(effector) || !is_finite(strength)) return false;
  if (const auto* source = point_source(owner)) {
    if (std::ranges::any_of(source->effectors, [&](const auto& a) { return a.effector_id == effector; })) return false;
    if (const auto* cloud = find_point_cloud(owner)) {
      auto copy = *cloud; copy.effectors.push_back({effector, strength, {}, {}});
      return replace_point_cloud(owner, std::move(copy));
    }
    auto copy = *find_point_generator(owner); copy.effectors.push_back({effector, strength, {}, {}});
    return replace_point_generator(owner, std::move(copy));
  }
  if (const auto* text = find_text(owner)) {
    auto replacement = *text;
    if (std::ranges::any_of(replacement.effectors, [&](const auto& assignment) {
          return assignment.effector_id == effector;
        }))
      return false;
    replacement.effectors.push_back({effector, strength, {}, {}});
    return replace_text(owner, std::move(replacement));
  }
  if (const auto* blend = find_blend(owner)) {
    auto replacement = *blend;
    if (std::ranges::any_of(replacement.effectors, [&](const auto& assignment) {
          return assignment.effector_id == effector;
        }))
      return false;
    replacement.effectors.push_back({effector, strength, {}, {}});
    return replace_blend(owner, std::move(replacement));
  }
  const auto* generate = find_generate_modifier(owner);
  if (!generate || (!clones_child_sources(generate->kind) &&
                    generate->kind != GenerateModifierKind::halftone &&
                    generate->kind != GenerateModifierKind::speed_lines &&
                    generate->kind != GenerateModifierKind::image_trace &&
                    generate->kind != GenerateModifierKind::circle_packing &&
                    generate->kind != GenerateModifierKind::puzzle &&
                    generate->kind != GenerateModifierKind::repeat &&
                    generate->kind != GenerateModifierKind::connect_nearest))
    return false;
  auto replacement = *generate;
  if (std::ranges::any_of(replacement.cloner_effectors,
      [&](const auto& assignment) { return assignment.effector_id == effector; })) return false;
  replacement.cloner_effectors.push_back({effector, strength, {}, {}});
  return replace_generate_modifier(owner, std::move(replacement));
}

bool Document::assign_field(const Uuid& owner, const Uuid& field,
                            FieldBlendMode blend, double strength) {
  if (!find_field(field) || !is_finite(strength)) return false;
  const auto* current = field_layers(*this, owner);
  if (!current) return false;
  // These Generate kinds take no new Field layers.
  if (const auto* generate = find_generate_modifier(owner);
      generate && (generate->kind == GenerateModifierKind::cloner ||
                   generate->kind == GenerateModifierKind::connect_nearest ||
                   generate->kind == GenerateModifierKind::point_loom))
    return false;
  // A graph Primitive node's layers follow the Fields wired into its sockets.
  if (graph_field_node(*this, owner)) return false;
  auto layers = *current;
  layers.push_back({field, blend, strength});
  auto& input = layers.back();
  if (audio_effect_definition(*this, owner)) {
    input.point_sampling = FieldPointSampling::per_point;
  } else if (const auto* time = find_field(owner)) {
    if (field_accepts_parameter_inputs(time->kind)) {
      start_field_parameter_layer(*time, input);
    } else {
      input.mode = FieldLayerMode::value; input.high = .5;
      input.target_properties = {"field.time.phase"};
    }
  }
  return set_field_layers(owner, std::move(layers));
}

bool Document::set_field_layers(const Uuid& owner, std::vector<FieldAssignment> layers) {
  // field_layers decides which list the owner has; each branch below writes that
  // list through the owner's own replace path, in the same owner order.
  if (!field_layers(*this, owner)) return false;
  if (surface_materials.find_tag(owner)) return surface_materials.set_fields(owner, std::move(layers));
  // An audio effect's layers live in its (possibly shared) FX Chain definition.
  if (const auto definition = audio_effect_definition(*this, owner)) {
    const auto* style = appearance.find_style_definition(*definition);
    if (!style || !style->audio_fx) return false;
    auto chain = *style->audio_fx;
    const auto found = std::ranges::find(chain.effects, owner, &AudioEffect::id);
    if (found == chain.effects.end()) return false;
    found->fields = std::move(layers);
    return appearance.set_audio_chain(*definition, std::move(chain));
  }
  if (const auto effect = field_effect(*this, owner)) {
    EffectProperties patch;
    patch.fields = std::move(layers);
    return effects.set_effect_properties({*effect}, patch);
  }
  if (const auto* group = find_group(owner); group && group_owns_fields(*group)) {
    auto replacement = *group;
    replacement.layout_fields = std::move(layers);
    return replace_group(owner, std::move(replacement));
  }
  if (const auto* constraint = physics.find_physics_constraint(owner)) {
    auto copy = *constraint;
    copy.version = 4;
    copy.fields = std::move(layers);
    return physics.replace_physics_constraint(std::move(copy));
  }
  if (const auto* force = physics.find_physics_force(owner)) {
    auto copy = *force;
    copy.fields = std::move(layers);
    return physics.replace_physics_force(std::move(copy));
  }
  if (const auto* effector = find_effector(owner)) {
    auto replacement = *effector;
    replacement.fields = std::move(layers);
    return replace_effector(owner, std::move(replacement));
  }
  if (const auto* time = find_field(owner)) {
    auto replacement = *time;
    replacement.fields = std::move(layers);
    return replace_field(owner, std::move(replacement));
  }
  // Gaussian Splat Field targets (gaussian-splats.md 8).
  if (const auto* image = raster.find_image(owner); image && image->splat) {
    auto replacement = *image;
    replacement.splat->fields = std::move(layers);
    return raster.replace_image(owner, std::move(replacement));
  }
  // Image Source (data-sources.md 6.4).
  if (const auto* image = raster.find_image(owner)) {
    auto replacement = *image;
    replacement.field_assignments = std::move(layers);
    return raster.replace_image(owner, std::move(replacement));
  }
  if (const auto* bend = find_bend(owner)) {
    auto replacement = *bend;
    replacement.field_assignments = std::move(layers);
    return replace_bend(owner, std::move(replacement));
  }
  // Text Content, size, tracking and colors (data-sources.md 9.6).
  if (const auto* text = find_text(owner)) {
    auto replacement = *text;
    replacement.field_assignments = std::move(layers);
    return replace_text(owner, std::move(replacement));
  }
  if (const auto* generate = find_generate_modifier(owner)) {
    // Connect Nearest reads no Fields; validation keeps its list empty.
    if (generate->kind == GenerateModifierKind::connect_nearest) return false;
    auto replacement = *generate;
    replacement.field_assignments = std::move(layers);
    return replace_generate_modifier(owner, std::move(replacement));
  }
  if (const auto* primitive = find_primitive(owner); primitive && primitive->kind != PrimitiveKind::qr_code &&
      primitive->kind != PrimitiveKind::barcode) {
    auto replacement = *primitive;
    replacement.field_assignments = std::move(layers);
    return replace_primitive(owner, std::move(replacement));
  }
  // Constraint Strength layers of an owner without its own Field list.
  if (object_constraints.find(owner)) return object_constraints.set_fields(owner, std::move(layers));
  // A graph Primitive node's list: through the graph replacement, so the object
  // re-evaluates and the wiring stays checked (graph_node_fields.hpp, MAT-012b).
  if (const auto place = graph_field_node_place(*this, owner)) {
    const auto* object = object_of(place->object);
    if (!object) return false;
    auto graphs = object->node_graphs;
    auto& node = graphs[place->graph].nodes[place->node];
    if (!graph_node_field_layers_valid(node, layers)) return false;
    node.field_layers = std::move(layers);
    return replace_node_graphs(place->object, std::move(graphs));
  }
  return false;
}

bool Document::replace_effector(const Uuid& id, EffectorIntent replacement) noexcept {
  auto* found = mutable_find<EffectorIntent>(id);
  if (replacement.id != id || !detail::valid_effector_replacement(replacement, found)) return false;
  *found = std::move(replacement); mark_object_changed({id}); return true;
}
bool Document::replace_effectors(std::vector<EffectorIntent> replacements) noexcept {
  if (replacements.empty()) return false;
  for (const auto& replacement : replacements)
    if (!detail::valid_effector_replacement(replacement, find_effector(replacement.id))) return false;
  std::vector<Uuid> changed;
  for (auto& replacement : replacements) {
    changed.push_back(replacement.id);
    *mutable_find<EffectorIntent>(replacement.id) = std::move(replacement);
  }
  mark_object_changed(std::move(changed)); return true;
}
bool Document::replace_field(const Uuid& id, FieldIntent replacement) noexcept {
  auto* found = mutable_find<FieldIntent>(id);
  if (replacement.id != id || !detail::valid_field_replacement(*this, replacement, found)) return false;
  *found = std::move(replacement); mark_object_changed({id}); return true;
}
bool Document::replace_fields(std::vector<FieldIntent> replacements) noexcept {
  if (replacements.empty()) return false;
  for (const auto& replacement : replacements)
    if (!detail::valid_field_replacement(*this, replacement, find_field(replacement.id),
                                         replacements)) return false;
  std::vector<Uuid> changed;
  for (auto& replacement : replacements) {
    changed.push_back(replacement.id);
    *mutable_find<FieldIntent>(replacement.id) = std::move(replacement);
  }
  mark_object_changed(std::move(changed)); return true;
}

bool field_read_in_3d(const Document& doc, const Uuid& field) {
  if (spatial_inherited(doc, field)) return true;
  const auto* board = doc.owning_artboard(field);
  if (!board) return false;
  const auto uses = [&](const std::vector<FieldAssignment>& layers) {
    return std::ranges::any_of(layers, [&](const FieldAssignment& layer) {
      return layer.kind == FieldLayerKind::source && layer.field_id == field;
    });
  };
  bool system{};
  for (const auto& group : doc.groups()) {
    if (!group.particles_3d || doc.owning_artboard(group.id) != board) continue;
    if (group.particles_3d->role == Particle3DRole::system) system = true;
    if (group.particles_3d->role == Particle3DRole::condition && uses(group.layout_fields)) return true;
  }
  // Gaussian Splat Field targets sample splat centres in layer space (gaussian-splats.md 8).
  for (const auto& image : doc.raster.images())
    if (image.splat && uses(image.splat->fields) && doc.owning_artboard(image.id) == board) return true;
  if (!system) return false;
  return std::ranges::any_of(doc.physics.physics_forces(), [&](const PhysicsForceIntent& force) {
    return doc.owning_artboard(force.id) == board && uses(force.fields);
  });
}

}  // namespace vecto::core
