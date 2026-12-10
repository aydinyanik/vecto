#pragma once

#include "vecto/core/appearance.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/match_const.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

namespace vecto::core {

struct BendIntent;
struct BlendIntent;
struct BooleanIntent;
struct EffectorIntent;
struct FieldIntent;
struct MaskObjectIntent;
struct PhysicsConstraintIntent;
struct PhysicsForceIntent;
struct GroupIntent;
struct InstanceIntent;
struct GenerateModifierIntent;
struct ImageIntent;
struct PointCloudIntent;
struct PointGeneratorIntent;
struct PrimitiveIntent;
struct TextIntent;

// Serialized records whose authored values come from descriptors (step 25). A
// record's fields are the descriptors of its families, keyed by the address
// after the record's id segments (transform.prefix.<id>.rotation is the prefix
// record's "rotation"). Encoding writes each field the descriptor reads;
// decoding stores each known key through store_bound. Ids, kinds, order and
// counts stay in the hand-written record structure. A node record holds the
// object families (transform, spatial, node state, object outputs) plus those
// of its node type:
// - generate: the Generate family, the procedural parameters, references, Cloner
//   layout, components, modes, particle settings and colors of Generate kinds and
//   the channels of a particle system's own rigid body;
// - point source: the Cloner layout, references, display settings and colors of
//   Point Generators and Point Clouds;
// - deformer: its kind's settings, references and Spirograph alignment;
// - group: artboard instance timing, perspective, recording overlay, Filter Layer,
//   Bone and IK chain channels of the group kinds;
// - instance: the source;
// - compound: the Boolean and Blend modes;
// - effector: the output channels, kind settings, references, Sampler choices
//   and a Sound Effector's sound settings;
// - field: the shape, path, random, index, time, population, image and paint
//   settings, references, switches and sound settings (the kind decides the
//   structure);
// - force: the kind, numbers and switches of a Physics Force (each target's
//   settings are a force target entry record, keyed by its owner id);
// - constraint: the motor numbers, Target Spring and breakage settings of a physics
//   constraint (hinge), at every version (an older constraint holds defaults);
// - image: the editorial clip and video retime family;
// - primitive: the shape channels and the QR Code and Pattern Grid tables;
// - text: the unranged typography (font, size, spacing, alignment and the sparse
//   typography map, whose unset fields read their defaults), the area frame and the
//   path binding's channels. Ranged typography (text.range.<id>.<field>) reads the
//   span style at a range's start; the spans stay structural.
// Aliases of state another record holds are skipped (AuthoredProperty::alias).
// An owner store writes its owner's addresses in its own record (fluid: the
// settings and source, keyed after "fluid."; rigid body: the soft-body numbers;
// physics world: its gravity and walls, keyed after "physics.world.";
// rope: its stretchiness; solid: every solid.* property, keyed after "solid.";
// plane: every plane.* property, keyed after "plane."; area light: every
// area_light.* property, keyed after "area_light."; artboard 3D settings: every
// layer_3d.* property, keyed after "layer_3d.", owned by the artboard).
// A baked clone's base pose is a clone bake record keyed
// by its path ("physics.clone.<path>."). The scalar noise of a Field, Effector,
// Noise deformer or Flow Trails is a node noise record (keyed after
// "scalar_noise."), a force's a force noise record ("physics.force.noise.").
// A Layout's settings are a layout record (keyed after "layout."), each variant a
// layout variant record ("layout.variant.<id>.", with its settings under
// "override."), each column or row track a track record keyed by its index, and an
// object's layout item a layout item record ("layout_item."). Each path anchor is a
// path point record ("path.point.<anchor id>."); its index in contour order is the
// binding's index, a lookup hint.
// An appearance entry (of a node's base appearance or a style definition, the
// owner) is an appearance entry record ("appearance.entry.<entry id>."): its
// color, compositing, stroke settings and path-length material. Its dash parts,
// width points, gradient and path gradient stops and freeform points are entry
// records by their ids. The Fill material and the entry's noise stay structural:
// every entry kind stores a material (strokes render with it) but only Fills
// animate it, and the entry noise address names a Fill material's or a path-length
// material's noise by kind. Brush behavior keeps its component list. An effect is
// an effect record ("effect.<effect id>.": its field table, noise of its type,
// levels and references); its ramp stops are records by id and its neighborhood
// cells index records written as bare array values. A swatch writes its color and
// gradient stops from swatch and swatch stop records.
// A field layer of a node (any layer owner) is a field layer record
// ("field.layer.<layer id>."), one of an effect an effect field layer record
// ("effect.<effect id>.field.layer.<layer id>.", owner: the style definition); the
// layer's kind, parent, name, source field and targets stay structural. Sound
// settings are fields of the Field and Sound Effector records (Fields carry the
// channels sound_field_property names) and each beat marker a sound beat record
// ("effector.sound.beat.<beat id>."). A Text Effector's outputs are a text output
// record keyed by their addresses; it holds only the outputs the Effector stores,
// since which ones it stores decides what the inspector shows. An owner's Effector
// assignment is an Effector assignment record ("effector.assignment.<effector id>.":
// its strength). A Grid Warp knot is a Grid Warp knot record ("grid_warp.point.<knot
// id>.": position, handles and link) where the deformer is a Grid Warp; a deformer
// switched to another kind writes the same fields from its knots. A Rig Binding's
// route Bone is a Rig Binding Bone record ("rig_binding.bone.<bone id>.": its
// influence). A plain Null's rig shape is a Null display record ("null."), written
// only when it differs from the defaults. Every profile point is a profile point record keyed after its
// profile's point pattern ("profile.remap.point.<point id>.": position, value,
// in.x, in.y, out.x, out.y); a profile without descriptors, or one its owner does
// not carry (a kind's dormant profile, a stroke's Fill material noise), writes the
// same fields from its points.
// A node-graph node is a graph node record ("graph.<graph id>.<node id>.": the
// Number value, the Geometry Output choice and the noise output), its noise a graph
// noise record ("graph.<graph id>.<node id>.noise."); the owner is the graph's
// object, or the graph itself for a node group. A node's kind, integer (which group
// value and Geometry Property nodes also use) and the graph's enabled flag (which
// node groups also store) stay hand-written. Its input numbers, vectors, Boolean
// and text values, native values and socket values are positional: each element is
// written from its index or socket record where the node carries it, else from the
// stored value (a linked node's settings, a port without a number), so the arrays
// keep their length.
// A modifier's Input row is an input row record ("input.row.<row id>.": enabled,
// operation, invert); its id and name patterns stay structural.
enum class AuthoredRecord : std::uint8_t {
  object, generate, image, transform_prefix, primitive, particle_burst, particle_prototype, point_source,
  fluid, deformer, group, instance, compound, effector, field, force, force_target, constraint, rigid_body,
  physics_world, clone_bake, rope, node_noise, force_noise, text, layout, layout_variant, layout_column, layout_row,
  layout_variant_column, layout_variant_row, layout_item, path_point, appearance_entry, dash_part, width_point,
  gradient_stop, path_gradient_stop, freeform_point, effect, effect_ramp_stop, spectral_light, neighborhood_weight,
  neighborhood_enabled, swatch, swatch_stop, field_layer, effect_field_layer, material_tag_field_layer,
  graph_node_field_layer, sound_beat, text_output,
  effector_assignment, grid_knot, graph_node, graph_noise, graph_input, graph_vector, graph_boolean, graph_string,
  graph_native, graph_socket, graph_socket_x, graph_socket_y, graph_socket_z, solid, plane,
  area_light, layer_3d, constraint_tag, constraint_target, mask_object, rig_bone, null_display, live_paint_fill, paint_index_entry,
  input_row,
  // A Lens Flare element, one stop of its ramp and an element group (LF-2b).
  lens_flare_element, lens_flare_ramp_stop, lens_flare_group,
  // A profile's points; its fields depend on the profile (profile_point_fields).
  profile_point
};

template <class Node>
[[nodiscard]] constexpr AuthoredRecord node_record() noexcept {
  if constexpr (std::is_same_v<Node, GenerateModifierIntent>) return AuthoredRecord::generate;
  else if constexpr (std::is_same_v<Node, ImageIntent>) return AuthoredRecord::image;
  else if constexpr (std::is_same_v<Node, PrimitiveIntent>) return AuthoredRecord::primitive;
  else if constexpr (std::is_same_v<Node, TextIntent>) return AuthoredRecord::text;
  else if constexpr (std::is_same_v<Node, PointGeneratorIntent> || std::is_same_v<Node, PointCloudIntent>)
    return AuthoredRecord::point_source;
  else if constexpr (std::is_same_v<Node, BendIntent>) return AuthoredRecord::deformer;
  else if constexpr (std::is_same_v<Node, GroupIntent>) return AuthoredRecord::group;
  else if constexpr (std::is_same_v<Node, InstanceIntent>) return AuthoredRecord::instance;
  else if constexpr (std::is_same_v<Node, EffectorIntent>) return AuthoredRecord::effector;
  else if constexpr (std::is_same_v<Node, FieldIntent>) return AuthoredRecord::field;
  else if constexpr (std::is_same_v<Node, MaskObjectIntent>) return AuthoredRecord::mask_object;
  else if constexpr (std::is_same_v<Node, PhysicsForceIntent>) return AuthoredRecord::force;
  else if constexpr (std::is_same_v<Node, PhysicsConstraintIntent>) return AuthoredRecord::constraint;
  else if constexpr (std::is_same_v<Node, BooleanIntent> || std::is_same_v<Node, BlendIntent>)
    return AuthoredRecord::compound;
  else return AuthoredRecord::object;
}

// The scalar noise an effect's type carries (Organic Flow, Noise, Transition and
// Noise Deform), the noise its effect record's noise.<member> fields name.
template <class Effect>
auto* effect_noise(Effect& effect) noexcept {
  using Noise = match_const_t<Effect, ScalarNoiseSettings>;
  switch (effect.type) {
    case EffectType::organic_flow: return &effect.organic_flow.noise;
    case EffectType::noise: return &effect.noise_texture.noise;
    case EffectType::transition: return &effect.transition_noise;
    case EffectType::noise_deform: return &effect.noise_deform_noise;
    default: return static_cast<Noise*>(nullptr);
  }
}

// The point pattern and leading ids of a brush mapping's curve, by the mapping's
// prefix ("brush.mapping.size.", "brush.texture.<layer id>.strength.").
struct BrushCurveProfile final {
  std::string pattern;
  std::array<Uuid, 3> ids{};
};
[[nodiscard]] inline BrushCurveProfile brush_curve_profile(std::string_view prefix, const Uuid& entry) {
  BrushCurveProfile result{"appearance.entry.*.stroke.", {entry}};
  constexpr std::string_view kTexture = "brush.texture.";
  if (prefix.starts_with(kTexture) && prefix.size() > kTexture.size() + 36) {
    result.ids[1] = Uuid{std::string(prefix.substr(kTexture.size(), 36))};
    result.pattern += std::string(kTexture) + '*' + std::string(prefix.substr(kTexture.size() + 36));
  } else {
    result.pattern += prefix;
  }
  result.pattern += "curve.point.*.";
  return result;
}

struct AuthoredRecordField final {
  std::string_view key;
  const AuthoredProperty* property{};
};

// In sample-pass order, so decoding stores a record's fields as samples apply.
[[nodiscard]] std::span<const AuthoredRecordField> authored_record_fields(AuthoredRecord record) noexcept;
// Nullptr when the key is not a field of the record.
[[nodiscard]] const AuthoredRecordField* find_authored_record_field(AuthoredRecord record,
                                                                    std::string_view key) noexcept;
// The fields of the profile point record of the profile whose point pattern is
// `profile` ("profile.remap.point.*."); empty for a profile without descriptors.
[[nodiscard]] std::span<const AuthoredRecordField> profile_point_fields(std::string_view profile) noexcept;
// Every profile point pattern with descriptors.
[[nodiscard]] std::span<const std::string_view> profile_point_patterns() noexcept;
// Whether a rigid body's number is a field of its record: the soft-body numbers.
// Every body stores a gravity scale, but a particle system's own body does not
// carry it, so it stays hand-written.
[[nodiscard]] bool rigid_body_record_number(std::string_view id) noexcept;

}  // namespace vecto::core
