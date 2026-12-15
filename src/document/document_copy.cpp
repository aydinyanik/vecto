#include "drawing_sheet_copy.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "vecto/core/rig_binding_weights.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/layout.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/physics_bake_intent.hpp"
#include "vecto/core/physics_constraint.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/rope.hpp"
#include "solid_tags.hpp"
#include "layer_3d_document.hpp"
#include "copied_graph_references.hpp"
#include "copied_custom_properties.hpp"
#include "vecto/core/attachment.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/property_address_remap.hpp"
#include "vecto/core/swatch.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
namespace vecto::core {

#include "copy_translation_space.inc"

std::vector<Uuid> Document::copy_hierarchy_into(Document& destination,
    const std::vector<Uuid>& ids, const HierarchyTarget& target,
    std::string* transfer_error, bool link_audio_chains, const CopyIds* bindings, CopyIds* copied,
    std::vector<Uuid>* missing, bool retain_bound_sources) const {
  const auto roots = hierarchy_roots(ids);
  const auto* target_board = destination.find_artboard(target.artboard);
  if (roots.empty() || !target_board || !destination.mutable_children(target) ||
      target.index > destination.mutable_children(target)->size()) return {};
  if (target_board->locks.contains(LockScope::hierarchy) ||
      (target.parent && destination.effective_lock(*target.parent, LockScope::hierarchy, true))) return {};
  if (target.parent) {
    if (destination.find_instance(*target.parent) &&
        std::ranges::any_of(roots, [&](const Uuid& root) {
          return !find_bend(root) && !find_generate_modifier(root);
        }))
      return {};
  }
  Document candidate = destination;
  std::vector<Uuid> created;
  std::unordered_map<std::string, Uuid> cloned;
  std::vector<std::pair<std::string, Uuid>> tag_renames;  // every copied constraint tag, target and pose id
  std::unordered_map<std::string, Uuid> renewed;  // a duplicate's renewed component ids, for `copied`
  std::unordered_map<std::string, std::unordered_map<std::string, Uuid>> renewed_components;  // per copy
  auto clone = [&](auto&& self, const Uuid& source, const HierarchyTarget& where,
                   TransformIntent transform) -> Uuid {
    // A bound node is supplied by the destination: its subtree is not copied.
    if (bindings && !retain_bound_sources)
      if (const auto bound = bindings->find(source.text()); bound != bindings->end()) return bound->second;
    Uuid id;
    std::unordered_map<std::string,Uuid> profile_ids;
    std::unordered_map<std::string,Uuid> prefix_ids;
    for (auto& prefix : transform.prefixes) {
      const auto old = prefix.id; prefix.id = make_uuid_v7();
      prefix_ids.emplace(old.text(), prefix.id);
    }
    const auto renew_profile=[&](auto& points) {
      for(auto& point:points) {
        const auto next=make_uuid_v7();
        profile_ids.emplace(point.id.text(),next); point.id=next;
      }
    };
    const bool cloned_node = visit_node(source, [&]<class T>(const T& original) {
      if constexpr (std::is_same_v<T, PhysicsForceIntent>) {
        auto copy=original;copy.id=make_uuid_v7();copy.children.clear();copy.parent.reset();
        copy.transform=transform;candidate.append(candidate.physics_forces_, copy);id=copy.id;
      } else if constexpr (std::is_same_v<T, MaskObjectIntent>) {
        auto copy = original; copy.id = make_uuid_v7(); copy.children.clear(); copy.parent.reset();
        copy.transform = transform;
        // A component of a copied parent follows that parent's copied Style.
        const auto parent = original.parent ? cloned.find(original.parent->text()) : cloned.end();
        if (copy.component && parent != cloned.end() && where.parent == parent->second)
          copy.component = corresponding_style_component(*this, *original.parent, candidate, parent->second,
                                                         *copy.component).value_or(*copy.component);
        candidate.append(candidate.masks_, copy); id = copy.id;
      } else if constexpr (std::is_same_v<T, PhysicsConstraintIntent>) {
        auto copy = original; copy.id = make_uuid_v7(); copy.children.clear(); copy.parent.reset();
        copy.transform = transform; candidate.append(candidate.physics_constraints_, copy); id = copy.id;
      } else if constexpr (std::is_same_v<T, ImageIntent>) {
        auto copy = original; copy.id = make_uuid_v7(); copy.children.clear(); copy.parent.reset();
        for (auto& probe : copy.audio_probes) {
          const auto old = probe.id; probe.id = make_uuid_v7(); cloned.emplace(old.text(), probe.id);
        }
        if (transfer_error) {
          // Each insertion owns its resource identity; instances within this
          // transfer still share the same collected source bytes.
          const auto [asset, inserted] = cloned.try_emplace(original.asset.text(), make_uuid_v7());
          (void)inserted; copy.asset = asset->second;
        }
        copy.transform = transform; candidate.append(candidate.images_, copy); id = copy.id;
      } else if constexpr (std::is_same_v<T, PaintLayerIntent>) {
        // Tiles are shared copy-on-write; the duplicate edits independently.
        auto copy = original; copy.id = make_uuid_v7(); copy.children.clear(); copy.parent.reset();
        copy.transform = transform; candidate.append(candidate.paint_layers_, copy); id = copy.id;
      } else if constexpr (std::is_same_v<T, TextIntent>) {
        auto copy = original;
        copy.id = make_uuid_v7();
        copy.children.clear(); copy.parent.reset(); copy.transform = transform;
        candidate.append(candidate.texts_, copy); id = copy.id;
      } else if constexpr (std::is_same_v<T, GroupIntent>) {
        auto copy = original;
        copy.id = make_uuid_v7(); copy.children.clear(); copy.parent.reset();
        copy.transform = transform; candidate.append(candidate.groups_, copy); id = copy.id;
      } else if constexpr (std::is_same_v<T, InstanceIntent>) {
        auto copy = original;
        copy.id = make_uuid_v7(); copy.children.clear(); copy.parent.reset();
        copy.transform = transform;
        candidate.append(candidate.instances_, copy); id = copy.id;
      } else if constexpr (std::is_same_v<T, BendIntent>) {
        auto copy = original;
        copy.id = make_uuid_v7(); copy.children.clear(); copy.parent.reset();
        copy.transform = transform;
        renew_profile(copy.grid_knots);
        renew_profile(copy.noise.remap);
        renew_profile(copy.radial_scale_profile);
        renew_profile(copy.radial_rotation_profile);
        renew_profile(copy.spline_scale_profile);
        renew_profile(copy.spline_rotation_profile);
        renew_profile(copy.spirograph.radius_profile);
        candidate.append(candidate.bends_, copy); id = copy.id;
      } else if constexpr (std::is_same_v<T, BooleanIntent>) {
        auto copy = original;
        copy.id = make_uuid_v7();
        copy.children.clear(); copy.parent.reset(); copy.transform = transform;
        candidate.append(candidate.booleans_, copy); id = copy.id;
      } else if constexpr (std::is_same_v<T, BlendIntent>) {
        auto copy = original;
        copy.id = make_uuid_v7(); copy.children.clear(); copy.parent.reset();
        copy.transform = transform;
        renew_profile(copy.fill_profile);
        renew_profile(copy.stroke_profile);
        renew_profile(copy.shape_profile);
        candidate.append(candidate.blends_, copy); id = copy.id;
      } else if constexpr (std::is_same_v<T, GenerateModifierIntent>) {
        auto copy = original;
        renew_profile(copy.trim.count_profile);
        renew_profile(copy.trim.length_profile);
        renew_profile(copy.trim.speed_profile);
        renew_profile(copy.halftone.remap);
        for (auto& burst : copy.particles.bursts) {
          const auto replacement = make_uuid_v7(); cloned.emplace(burst.id.text(), replacement); burst.id = replacement;
        }
        copy.id = make_uuid_v7();
        copy.primary_fill.id = make_uuid_v7();
        copy.secondary_fill.id = make_uuid_v7();
        copy.tertiary_fill.id = make_uuid_v7();
        copy.children.clear(); copy.parent.reset(); copy.transform = transform;
        std::unordered_map<std::string, Uuid> resources;
        for (auto& resource : copy.cloner_components) {
          const Uuid replacement = make_uuid_v7(); resources.emplace(resource.id.text(), replacement);
          cloned.emplace(resource.id.text(), replacement);
          resource.id = replacement;
        }
        for (auto& assignment : copy.cloner_effectors) {
          if (assignment.selection_id) assignment.selection_id = resources.at(assignment.selection_id->text());
          if (assignment.weight_map_id) assignment.weight_map_id = resources.at(assignment.weight_map_id->text());
        }
        candidate.append(candidate.generate_modifiers_, copy); id = copy.id;
      } else if constexpr (std::is_same_v<T, EffectorIntent>) {
        auto copy = original;
        copy.id = make_uuid_v7(); copy.children.clear(); copy.parent.reset(); copy.transform = transform;
        renew_profile(copy.step_progress_remap);
        renew_profile(copy.shader_noise.remap);
        renew_profile(copy.sampler_remap);
        renew_profile(copy.sound_envelope);
        renew_profile(copy.sound_response);
        renew_profile(copy.sound_beats);
        candidate.append(candidate.effectors_, copy); id = copy.id;
      } else if constexpr (std::is_same_v<T, FieldIntent>) {
        auto copy = original;
        copy.id = make_uuid_v7(); copy.children.clear(); copy.parent.reset(); copy.transform = transform;
        renew_profile(copy.remap);
        renew_profile(copy.path_along_remap);
        renew_profile(copy.noise.remap);
        renew_profile(copy.sound_envelope);
        renew_profile(copy.sound_response);
        renew_profile(copy.sound_beats);
        candidate.append(candidate.fields_, copy); id = copy.id;
      } else if constexpr (std::is_same_v<T, PrimitiveIntent>) {
        auto copy = original;
        copy.id = make_uuid_v7();
        copy.children.clear(); copy.parent.reset();
        copy.transform = transform; candidate.append(candidate.primitives_, copy); id = copy.id;
      } else if constexpr (std::is_same_v<T, PointGeneratorIntent>) {
        auto copy = original;
        copy.id = make_uuid_v7(); copy.children.clear(); copy.parent.reset(); copy.transform = transform;
        candidate.append(candidate.point_generators_, copy); id = copy.id;
      } else if constexpr (std::is_same_v<T, PointCloudIntent>) {
        auto copy = original;
        copy.id = make_uuid_v7();
        for (auto& point : copy.points) point.id = make_uuid_v7();
        copy.children.clear(); copy.parent.reset(); copy.transform = transform;
        candidate.append(candidate.point_clouds_, copy); id = copy.id;
      } else if constexpr (std::is_same_v<T, PathIntent> || std::is_same_v<T, Spline3DIntent>) {
        auto copy = original;
        copy.id = make_uuid_v7();
        for (auto& contour : copy.contours) {
          const Uuid old_contour = contour.id;
          contour.id = make_uuid_v7();
          cloned.emplace(old_contour.text(), contour.id);
          for (auto& anchor : contour.anchors) {
            const Uuid old_anchor = anchor.id;
            anchor.id = make_uuid_v7();
            cloned.emplace(old_anchor.text(), anchor.id);
          }
          for (auto& segment : contour.segments) {
            const Uuid old_segment = segment;
            segment = make_uuid_v7();
            cloned.emplace(old_segment.text(), segment);
          }
        }
        copy.children.clear(); copy.parent.reset();
        for (auto& tag : copy.point_selection_tags) {
          const auto old_tag = tag.id; tag.id = make_uuid_v7();
          cloned.emplace(old_tag.text(), tag.id);
          for (auto& member : tag.members) member = cloned.at(member.text());
          std::ranges::sort(tag.members, {}, &Uuid::text);
        }
        copy.transform = transform;
        if constexpr (std::is_same_v<T, Spline3DIntent>) {
          // Local Z names the anchor, which the copy renewed.
          for (auto& record : copy.depth) record.anchor = cloned.at(record.anchor.text());
          candidate.append(candidate.splines_3d_, copy);
        } else {
          candidate.append(candidate.paths_, copy);
        }
        id = copy.id;
      }
    });
    if (!cloned_node) return {};
    cloned.emplace(source.text(), id);
    std::unordered_map<std::string, Uuid> graph_ids;
    if (auto* object = candidate.mutable_object_of(id)) {
      for (auto& graph : object->node_graphs) {
        const auto old = graph.id; graph.id = make_uuid_v7(); graph_ids.emplace(old.text(), graph.id);
        for (auto& node : graph.nodes) {
          const auto previous = node.id; node.id = make_uuid_v7(); graph_ids.emplace(previous.text(), node.id);
          for (auto& point : node.noise.remap) {
            const auto previous_point = point.id; point.id = make_uuid_v7(); graph_ids.emplace(previous_point.text(), point.id);
          }
          for (auto& profile : node.trim_profiles) for (auto& point : profile) {
            const auto previous_point = point.id; point.id = make_uuid_v7(); graph_ids.emplace(previous_point.text(), point.id);
          }
          for (auto& point : node.shape_profile) {
            const auto previous_point = point.id; point.id = make_uuid_v7(); graph_ids.emplace(previous_point.text(), point.id);
          }
          for (auto& profile : node.field_profiles) for (auto& point : profile) {
            const auto previous_point = point.id; point.id = make_uuid_v7(); graph_ids.emplace(previous_point.text(), point.id);
          }
        }
        for (auto& node : graph.nodes) {
          if (const auto linked = graph_ids.find(node.settings_source.text()); linked != graph_ids.end()) node.settings_source = linked->second;
          if (const auto partner = graph_ids.find(node.loop_partner.text()); partner != graph_ids.end()) node.loop_partner = partner->second;
          for (auto& input : node.inputs) if (input) input = graph_ids.at(input->text());
        }
        // FX node members follow their nodes (graph_effects.hpp).
        remap_graph_effects(graph, graph_ids);
      }
    }
    // Constraint tags and targets get new identities; the record's Field layers
    // are renewed below with the owner's other Field lists.
    std::vector<std::pair<std::string, Uuid>> constraint_ids;
    if (const auto* stack = object_constraints.find(source)) {
      auto copy = *stack; copy.owner = id;
      renew_constraint_identities(copy.tags, constraint_ids);
      tag_renames.insert(tag_renames.end(), constraint_ids.begin(), constraint_ids.end());
      candidate.object_constraints_.push_back(std::move(copy));
    }
    // Custom properties keep their ids, so copies edit and drive together.
    if (const auto* record = custom_properties.of(source)) {
      auto copy = *record; copy.owner = id;
      candidate.custom_properties_.push_back(std::move(copy));
    }
    // Component tracks use their renewed identities, never positional addresses.
    std::unordered_map<std::string, Uuid> layer_ids;
    if (auto* layers = mutable_field_layers(candidate, id)) {
      for (auto& layer : *layers) {
        const auto next = make_uuid_v7(); layer_ids.emplace(layer.id.text(), next); layer.id = next;
        for (auto& point : layer.remap) {
          const auto replacement = make_uuid_v7(); layer_ids.emplace(point.id.text(), replacement); point.id = replacement;
        }
      }
      for (auto& layer : *layers) {
        if (layer.parent_id) layer.parent_id = layer_ids.at(layer.parent_id->text());
        for (auto& property : layer.target_properties)
          if (constraint_tag_property(property))
            for (const auto& [old, replacement] : constraint_ids)
              if (const auto offset = property.find(old); offset != std::string::npos)
                property.replace(offset, old.size(), replacement.text());
      }
    }
    // A transfer resolves them through `cloned`; a duplicate only reports them through `copied`.
    auto& component_ids = transfer_error ? cloned : renewed;
    component_ids.insert(profile_ids.begin(), profile_ids.end());
    component_ids.insert(prefix_ids.begin(), prefix_ids.end());
    component_ids.insert(graph_ids.begin(), graph_ids.end());
    component_ids.insert(layer_ids.begin(), layer_ids.end());
    if(!profile_ids.empty()) candidate.clone_appearance_animation(source,id,profile_ids,false,true,this);
    if (!candidate.attach(id, where)) return {};
    if (const auto* body = physics.rigid_body(source)) {
      auto copy = *body; copy.owner = id; copy.settings_link.reset();
      if (!candidate.physics.set_rigid_body(copy)) return {};
      candidate.physics.clone_physics_bake(source,id);
    }
    if (!copy_3d_tags(*this, source, candidate, id)) return {};
    auto& appearance_ids = renewed_components[id.text()];  // the copy's renewed effect ids (graph remap)
    if (this->appearance.appearance_of(source) &&
        !candidate.clone_appearance(source, id, false, this, transfer_error ? &cloned : &appearance_ids, link_audio_chains)) return {};
    // A Rasterize or Set Appearance node's fills and strokes are appearance entries of the copy:
    // they get their own ids, and their tracks follow them.
    std::unordered_map<std::string, Uuid> node_entry_ids;
    if (auto* copied = candidate.mutable_object_of(id)) {
      const auto renew = [&](Uuid& value) {
        const auto next = make_uuid_v7();
        node_entry_ids.emplace(value.text(), next);
        value = next;
      };
      for (auto& graph : copied->node_graphs) {
        if (std::ranges::none_of(graph_effects(graph), [](const EffectEntry& effect) {
              return !effect.rasterize_appearance.empty();
            })) continue;
        for (auto& effect : graph.effects.write()) renew_graph_appearance_ids(effect, renew);
      }
    }
    if (!node_entry_ids.empty()) candidate.clone_appearance_animation(source, id, node_entry_ids, false, true, this);
    // Read original tracks, not the candidate's growing collection. Component
    // channels are handled by their ID remappers above; only supported node
    // properties may keep an unchanged address on the new owner.
    for (const auto& track : base_animation_tracks()) {
      if(const auto* bake=physics.physics_bake(source);bake&&physics_bake_channel(*bake,track.property))continue;
      // An object's effect.<member>.* tracks are its graph FX; they follow the renewed members.
      if (track.owner != source || track.property.starts_with("appearance.") ||
          (track.property.starts_with("effect.") && !graph_ids.contains(track.property.substr(7, 36))) ||
          track.property.starts_with("profile.") ||
          track.property.starts_with(kSoundBeatPrefix) ||
          track.property.starts_with("noise.remap.") ||
          track.property.starts_with(kTrackingTrackPrefix)) continue; // remapped with the tracker below
      auto property = track.property;
      if (property.starts_with("particle.burst.") || property.starts_with("audio_probe.")) {
        const auto offset = property.starts_with("audio_probe.") ? 12U : 15U;
        if (const auto at = cloned.find(property.substr(offset, 36)); at != cloned.end()) property.replace(offset, 36, at->second.text());
      }
      // Curve point channels name the anchor, which the copy renewed.
      if (property.starts_with(kPathPointAnimationPrefix)) {
        const auto offset = kPathPointAnimationPrefix.size();
        if (const auto at = cloned.find(property.substr(offset, 36)); at != cloned.end()) property.replace(offset, 36, at->second.text());
      }
      // Graph parameters, graph Primitive node Field layers (graph_node.<node>.) and graph FX
      // members (effect.<member>.) name graph nodes.
      if (property.starts_with("graph.") || property.starts_with(kGraphNodeFieldPrefix) ||
          property.starts_with("effect."))
        for (const auto& [old, replacement] : graph_ids)
          if (const auto offset = property.find(old); offset != std::string::npos) property.replace(offset, old.size(), replacement.text());
      if (constraint_tag_property(property))
        for (const auto& [old, replacement] : constraint_ids)
          if (const auto offset = property.find(old); offset != std::string::npos) property.replace(offset, old.size(), replacement.text());
      if (property.starts_with("field.layer."))
        for (const auto& [old, replacement] : layer_ids)
          if (const auto offset = property.find(old); offset != std::string::npos) property.replace(offset, old.size(), replacement.text());
      if (property.starts_with(kTransformPrefix)) {
        const auto tail = std::string_view(track.property).substr(kTransformPrefix.size());
        const auto found = prefix_ids.find(std::string(tail.substr(0, 36)));
        if (found == prefix_ids.end() || tail.size() <= 37) return {};
        property = transform_prefix_property(found->second, tail.substr(37));
      }
      const auto type = animatable_property_type(*this, source, track.property);
      if (!type || *type != track.value_type ||
          animatable_property_type(candidate, id, property) != type) continue;
      auto copy = track;
      copy.owner = id;
      copy.property = std::move(property);
      copy.id = make_uuid_v7();
      for (auto& key : copy.keys) key.id = make_uuid_v7();
      candidate.mutable_animation_tracks().push_back(std::move(copy));
    }
    if (const auto* children = children_of(source)) {
      for (const auto& child : *children) {
        const auto* child_transform = transform_of(child);
        const auto* target_children = candidate.children_of(id);
        if (!target_children || self(self, child,
                {where.artboard, id, target_children->size()},
                child_transform ? *child_transform : TransformIntent{}).text().empty()) {
          return {};
        }
      }
    }
    return id;
  };
  AffineTransform parent_world = affine_from(target_board->transform);
  if (target.parent) {
    const auto value = destination.world_matrix(*target.parent);
    if (!value) return {};
    parent_world = *value;
  }
  const auto parent_inverse = inverse(parent_world);
  if (!parent_inverse) return {};
  for (std::size_t index = 0; index < roots.size(); ++index) {
    if (bindings && !retain_bound_sources && bindings->contains(roots[index].text())) continue;
    auto world = world_matrix(roots[index]);
    const auto* transform = transform_of(roots[index]);
    const auto* source_board = owning_artboard(roots[index]);
    AffineTransform transfer;
    if(source_board && source_board->id!=target.artboard && target.preserve_artboard_coordinates) {
      const auto from=inverse(affine_from(source_board->transform));
      if(!from) return {};
      transfer=compose(affine_from(target_board->transform),*from);
      if(world) world=compose(transfer,*world);
    }
    const bool same_parent = (transfer_error && !target.preserve_artboard_coordinates) || (source_board && parent_of(roots[index]) == target.parent &&
        (source_board->id == target.artboard || (target.preserve_artboard_coordinates && !target.parent &&
         timeline(source_board->id).fps == destination.timeline(target.artboard).fps)));
    std::optional<Point> translation_delta;
    std::optional<AffineTransform> prefix_conversion;
    double value_scale = 1.0;
    const bool keyed_transform = std::ranges::any_of(base_animation_tracks(), [&](const auto& track) {
      return track.owner == roots[index] && track.property.starts_with("transform.");
    });
    if (!same_parent) {
      // A static input-space conversion cannot preserve a time-varying ancestor
      // or solver placement. This applies even when the copied root has no keys;
      // retained disabled ancestor tracks must remain safe to re-enable later.
      if (!source_board || physics.rigid_body(roots[index]) || physics.rope(roots[index]) ||
          physics.physics_bake(roots[index]) || attachments.attachment_tag(roots[index])) return {};
      auto from = static_copy_parent_space(*this, source_board->id,
                                                  parent_of(roots[index]));
      const auto to = static_copy_parent_space(destination, target.artboard, target.parent);
      if (!from || !to) return {};
      if (keyed_transform) {
      // Out of a Layout, the copied root's own slot input is part of its placement P * L * C(t).
      // A copy into a Layout takes a slot of its own there, so slot spaces correspond.
      if (!(target.parent && layout_of(destination, *target.parent)))
        from=compose(*from,layout_input_matrix(*this,roots[index]));
      from=compose(transfer,*from);
      const auto uniform = [](AffineTransform value) {
        return value.a > 0.0 && value.a == value.d && value.b == 0.0 && value.c == 0.0;
      };
      if (!transfer_error && uniform(*from) && uniform(*to) && transform &&
          !transform->animation_space && transform->prefixes.empty()) {
        value_scale = from->a / to->a;
        translation_delta = Point{(from->tx - to->tx) / to->a, (from->ty - to->ty) / to->a};
        if (!(value_scale > 0.0) || !std::isfinite(value_scale) ||
            !std::isfinite(translation_delta->x) || !std::isfinite(translation_delta->y)) return {};
      } else {
        // Q * (inverse(Q) * P) * local(t) == P * local(t), for every subframe.
        // Keep complete channel curves (including disabled tracks) in their
        // authored input space instead of decomposing a sampled affine matrix.
        const auto to_inverse = inverse(*to);
        if (!to_inverse) return {};
        prefix_conversion = compose(*to_inverse, *from);
      }
      }
    }
    if (!same_parent && !keyed_transform && transform && !transform->prefixes.empty()) {
      const auto source_parent = parent_of(roots[index]);
      const auto from = source_parent ? world_matrix(*source_parent)
          : source_board ? std::optional{affine_from(source_board->transform)} : std::nullopt;
      if (!from) return {};
      prefix_conversion = compose(*parent_inverse, compose(transfer,*from));
    }
    auto converted = (same_parent || translation_delta || prefix_conversion) && transform
        ? std::optional<TransformIntent>{*transform}
        : world && transform
            ? decompose(compose(*parent_inverse, *world), transform->origin) : std::nullopt;
    if (converted && prefix_conversion) {
      auto matrix = *prefix_conversion;
      if (converted->animation_space) {
        const auto& p = *converted->animation_space;
        matrix = compose(matrix, {p[0], p[1], p[2], p[3], p[4], p[5]});
      }
      converted->animation_space = std::array<double, 6>{matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty};
    }
    if (converted && translation_delta) {
      converted->position.x = value_scale * converted->position.x + translation_delta->x;
      converted->position.y = value_scale * converted->position.y + translation_delta->y;
      converted->scale.x *= value_scale;
      converted->scale.y *= value_scale;
      if (converted->affine) {
        for (auto& coefficient : *converted->affine) coefficient *= value_scale;
        (*converted->affine)[4] += translation_delta->x;
        (*converted->affine)[5] += translation_delta->y;
      }
    }
    if (!converted) return {};
    const auto id = clone(clone, roots[index],
        {target.artboard, target.parent, target.index + created.size()}, *converted);
    if (id.text().empty()) return {};
    if (translation_delta) {
      for (auto& track : candidate.mutable_animation_tracks()) {
        if (track.owner != id || (track.property != kTransformPositionX &&
            track.property != kTransformPositionY && track.property != kTransformScaleX &&
            track.property != kTransformScaleY)) continue;
        const auto delta = track.property == kTransformPositionX ? translation_delta->x
            : track.property == kTransformPositionY ? translation_delta->y : 0.0;
        for (auto& key : track.keys) {
          auto* value = std::get_if<double>(&key.value);
          if (!value || !std::isfinite(value_scale * *value + delta)) return {};
          *value = value_scale * *value + delta;
          key.tangents.incoming *= value_scale;
          key.tangents.outgoing *= value_scale;
          if (key.tangents.incoming_control) key.tangents.incoming_control->y *= value_scale;
          if (key.tangents.outgoing_control) key.tangents.outgoing_control->y *= value_scale;
          // Time reach and normalized procedures are unchanged by positive value-affine maps.
        }
      }
    }
    created.push_back(id);
  }
  std::unordered_set<std::string> imported_ids;
  if (!remap_copied_fx_branch_sources(candidate,*this,cloned,renewed_components)) return {};
  if (transfer_error || missing) for (const auto& [from, to] : cloned) { (void)from; imported_ids.insert(to.text()); }
  const auto mapped = [&](const Uuid& id) {
    if (retain_bound_sources && bindings && contains_node(id) && bindings->contains(id.text())) return bindings->at(id.text());
    const auto found = cloned.find(id.text());
    if (found != cloned.end()) return found->second;
    if (bindings)
      if (const auto bound = bindings->find(id.text()); bound != bindings->end()) return bound->second;
    if (missing && !id.text().empty() && !imported_ids.contains(id.text()) && contains_node(id)) missing->push_back(id);
    else if (transfer_error && !id.text().empty() && !imported_ids.contains(id.text()) && transfer_error->empty())
      *transfer_error = "Include referenced dependency '" +
          (contains_node(id) ? std::string(name_of(id)) : id.text()) + "' in the saved selection";
    return id;
  };
  const auto mapped_optional = [&](std::optional<Uuid>& id) { if (id) *id = mapped(*id); };
  // An effect's object references, for copied Style definitions and copied objects' graph FX.
  const auto remap_effect_references = [&](EffectEntry& effect) {
    mapped_optional(effect.path_blur_source);
    mapped_optional(effect.lens_source);
    mapped_optional(effect.keyer_clean_plate);
    mapped_optional(effect.keyer_solid_source);
    mapped_optional(effect.keyer_garbage_source);
    mapped_optional(effect.fx_reference_source);
    mapped_optional(effect.st_map_source);
    mapped_optional(effect.texture_source);
    mapped_optional(effect.focus_blur_source);
    mapped_optional(effect.surface_source); mapped_optional(effect.surface_reflection_source);
    mapped_optional(effect.light_wrap_source); mapped_optional(effect.light_wrap_point);
    mapped_optional(effect.tone_matte_source); mapped_optional(effect.tone_light_point);
    mapped_optional(effect.refine_matte_keep); mapped_optional(effect.refine_matte_remove);
    mapped_optional(effect.speed_lines_center); mapped_optional(effect.speed_lines_path);
    for (auto& shape : effect.halftone_shapes) shape = mapped(shape);
    mapped_optional(effect.lens_flare_light);
    mapped_optional(effect.lens_flare_dirt_image);
    mapped_optional(effect.vignette_source);
    for (auto& occluder : effect.lens_flare_occluders) mapped_optional(occluder.object);
    for (auto& element : effect.lens_flare.elements) mapped_optional(element.image);
    mapped_optional(effect.transition_shape_source);
    mapped_optional(effect.slice_source);
    mapped_optional(effect.coordinate_space_source);
    mapped_optional(effect.transition_luma_source);
    mapped_optional(effect.mask_source); mapped_optional(effect.mask_target);
  };
  for (const auto& [source, replacement] : cloned) {
    if (auto* image = candidate.mutable_find<ImageIntent>(replacement)) {
      for (auto& probe : image->audio_probes) { mapped_optional(probe.curve); mapped_optional(probe.beat_source); }
      for (auto& layer : image->field_assignments) layer.field_id = mapped(layer.field_id);
    }
    if (auto* group = candidate.mutable_find<GroupIntent>(replacement); group && group->dimension)
      for (auto* point : {&group->dimension->start, &group->dimension->end}) {
        point->object = mapped(point->object);
        if (!point->anchor.empty()) point->anchor = mapped(point->anchor);
      }
    // Copied tags keep following external targets; copied targets follow the copy.
    for (std::size_t index = 0; index < candidate.object_constraints_.size(); ++index)
      if (std::as_const(candidate.object_constraints_)[index].owner == replacement) {
        for (auto& layer : candidate.object_constraints_[index].fields) layer.field_id = mapped(layer.field_id);
        for (auto& tag : candidate.object_constraints_[index].tags) {
          for (auto& link : tag.targets) {
            if (!link.object.empty() && !candidate.contains_node(link.object = mapped(link.object))) link.object = {};
            if (link.pin && (link.object.empty() || !candidate.contains_node(link.pin->part = mapped(link.pin->part))))
              link.pin.reset();
          }
          for (auto* object : {&tag.ik.end_bone, &tag.ik.end_target, &tag.ik.bend_target})
            if (!object->empty() && !candidate.contains_node(*object = mapped(*object))) *object = {};
          // Poses follow the copied hierarchy, including the drawings they show.
          const auto remap = [&](std::vector<RigPoseValue>& values) {
            std::erase_if(values, [&](RigPoseValue& value) {
              const auto found = cloned.find(value.owner.text());
              if (found == cloned.end()) return true;
              value.owner = found->second;
              // Path point channels name their anchor, which the copy renews.
              if (value.property.starts_with(kPathPointAnimationPrefix)) {
                const auto anchor = cloned.find(value.property.substr(kPathPointAnimationPrefix.size(), 36));
                if (anchor == cloned.end()) return true;
                value.property.replace(kPathPointAnimationPrefix.size(), 36, anchor->second.text());
              }
              if (auto* shown = std::get_if<std::string>(&value.value); shown && value.property == kDrawingShow && !shown->empty()) {
                const auto drawing = cloned.find(*shown);
                if (drawing == cloned.end()) return true;
                *shown = drawing->second.text();
              }
              return false;
            });
          };
          remap(tag.poses.neutral);
          for (auto& pose : tag.poses.poses) remap(pose.values);
        }
      }
    if (const auto* tracker = motion_tracking.find(Uuid{source})) {
      auto copy = *tracker; copy.owner = replacement;
      for (auto& mask : copy.masks) mask.shape = mapped(mask.shape); // copied masks follow the copy
      std::unordered_map<Uuid, Uuid> renewed_points;
      for (std::size_t i = 0; i < copy.points.size(); ++i) {
        auto& point = copy.points.write(i);
        const auto next = make_uuid_v7(); renewed_points.emplace(point.id, next); point.id = next;
      }
      if (!candidate.motion_tracking.set(std::move(copy))) return {};
      // Track channel animation (attach offset, Enabled) follows each track's renewed identity.
      for (const auto& track : base_animation_tracks()) {
        const auto channel = track.owner == tracker->owner ? tracking_channel_of_address(track.property) : std::nullopt;
        const auto found = channel ? renewed_points.find(channel->first) : renewed_points.end();
        if (found == renewed_points.end()) continue;
        auto track_copy = track; track_copy.owner = replacement; track_copy.property = tracking_channel_address(found->second, channel->second);
        track_copy.id = make_uuid_v7();
        for (auto& key : track_copy.keys) key.id = make_uuid_v7();
        candidate.mutable_animation_tracks().push_back(std::move(track_copy));
      }
    }
    if (const auto* layer = candidate.layers_3d.find(replacement)) {
      auto copy = *layer; mapped_optional(copy.environment_image);
      if (!candidate.layers_3d.set(copy)) return {};
    }
    if (auto* group = candidate.mutable_find<GroupIntent>(replacement); group && group->alembic_proxy)
      group->alembic_proxy->reference = mapped(group->alembic_proxy->reference);
    if (auto* group = candidate.mutable_find<GroupIntent>(replacement); group && group->gltf_proxy)
      group->gltf_proxy->reference = mapped(group->gltf_proxy->reference);
    if (auto* group = candidate.mutable_find<GroupIntent>(replacement); group && group->particles_3d)  // Particle references
      for (auto* reference : {&group->particles_3d->target, &group->particles_3d->condition, &group->particles_3d->source}) *reference = mapped(*reference);
    if (auto* group = candidate.mutable_find<GroupIntent>(replacement); group && group->particles_3d)  // Avoided and followed objects
      for (auto* objects : {&group->particles_3d->avoid_objects, &group->particles_3d->surface_objects, &group->particles_3d->form_objects})
        for (auto& object : *objects) object = mapped(object);
    if (auto* path = candidate.mutable_find<PathIntent>(replacement))
      for (auto& contour : path->contours) for (auto& anchor : contour.anchors)
        if (anchor.binding) anchor.binding->controller = mapped(anchor.binding->controller);
    for (auto& custom : candidate.custom_properties_) if (custom.owner == replacement) remap_copied_custom_properties(custom, mapped, cloned);
    if (auto* object = candidate.mutable_object_of(replacement)) {
      const std::unordered_map<std::string, Uuid> no_components;
      const auto graph_components = [&](const GraphObjectReference& reference)
          -> const std::unordered_map<std::string, Uuid>& {
        if (transfer_error) return cloned;
        const auto owner = resolve_graph_reference(candidate, replacement, reference);
        if (owner) {
          const auto found = renewed_components.find(owner->text());
          if (found != renewed_components.end()) return found->second;
        }
        return no_components;
      };
      remap_copied_graph_references(object->node_graphs, mapped, tag_renames, graph_components, bindings);
      // Object Image sources copied along follow the copy (procedural-materials.md 4.1).
      for (auto& graph : object->node_graphs) {
        if (graph_effects(graph).empty()) continue;
        for (auto& effect : graph.effects.write()) {
          mapped_optional(effect.object_image_source);
          remap_effect_references(effect);
        }
      }
    }
    if(const auto* r=physics.rope(Uuid{source})) {
      auto copy=*r;copy.owner=replacement;copy.settings_link.reset();for(auto& tag:copy.pin_tags)tag=mapped(tag);
      for(auto& a:copy.attachments) {
        a.id=make_uuid_v7();a.source_tag=mapped(a.source_tag);
        a.target.external=a.target.owner&&!cloned.contains(a.target.owner->text());
        mapped_optional(a.target.owner);mapped_optional(a.target.tag);mapped_optional(a.target.location);
        for(auto& m:a.members){m.anchor=mapped(m.anchor);mapped_optional(m.segment);}
      }
      if(!candidate.physics.set_rope(copy))return {};
    }
    if(const auto* tag=physics.fluid(Uuid{source})) {
      auto copy=*tag;copy.owner=replacement;mapped_optional(copy.source);
      if(!candidate.physics.set_fluid(copy))return {};
    }
    if(const auto* tag=attachments.attachment_tag(Uuid{source})) {
      auto copy=*tag;copy.id=make_uuid_v7();copy.owner=replacement;
      if(std::ranges::find(roots,Uuid{source})!=roots.end())copy.parent_bounds.reset();
      candidate.attachment_tags_.push_back(copy);
    }
    if(auto* f=candidate.mutable_find<PhysicsForceIntent>(replacement)) {
      for(auto& t:f->targets){t.owner=mapped(t.owner);mapped_optional(t.tag);}
      for(auto& id:f->exclusions)id=mapped(id);
      for(auto& a:f->fields)a.field_id=mapped(a.field_id);
      for(auto& p:f->noise.remap)p.id=make_uuid_v7();
    }
    if (auto* instance = candidate.mutable_find<InstanceIntent>(replacement)) {
      instance->source = mapped(instance->source);
      // Override paths follow a copied source; dormant nodes are not dependencies.
      for (auto& value : instance->overrides) {
        for (auto& node : value.path)
          if (const auto found = cloned.find(node.text()); found != cloned.end()) node = found->second;
        // A copied target renewed its appearance components; the address follows them.
        if (value.path.empty()) continue;
        const auto renewed_entry = renewed_components.find(value.path.back().text());
        const auto* components = transfer_error ? &cloned
            : renewed_entry != renewed_components.end() ? &renewed_entry->second : nullptr;
        if (components) value.property = remap_property_address(std::move(value.property), *components);
      }
    }
    if (auto* group = candidate.mutable_find<GroupIntent>(replacement); group && group->recording)
      group->recording->video = mapped(group->recording->video);
    if (auto* group = candidate.mutable_find<GroupIntent>(replacement); group && group->drawing_sheet) {
      remap_drawing_sheet(*group->drawing_sheet, mapped);
      if (auto& chart = group->drawing_sheet->mouth_chart) {
        for (auto& phoneme : chart->phonemes)
          if (!phoneme.drawing.text().empty()) phoneme.drawing = mapped(phoneme.drawing);
        if (const auto dialogue = cloned.find(chart->dialogue.text()); dialogue != cloned.end()) chart->dialogue = dialogue->second;
      }
    }
    if (auto* points = point_source_in(candidate, replacement))
      for (auto& a : points->effectors) a.effector_id = mapped(a.effector_id);
    if (auto* generator = candidate.mutable_find<PointGeneratorIntent>(replacement))
      for(auto* ref : {&generator->cloner_area_reference,&generator->cloner_path_reference,&generator->cloner_point_cloud_reference})mapped_optional(*ref);
    (void)source;
    if (auto* hinge = candidate.mutable_find<PhysicsConstraintIntent>(replacement)) {
      for(auto& a:hinge->fields)a.field_id=mapped(a.field_id);
      mapped_optional(hinge->cloner);
      mapped_optional(hinge->a.location);mapped_optional(hinge->b.location);
      const auto* old_board=owning_artboard(Uuid{source});
      const auto* new_board=candidate.owning_artboard(replacement);
      for (auto* endpoint : {&hinge->a, &hinge->b}) {
        endpoint->external=endpoint->owner && !cloned.contains(endpoint->owner->text());
        mapped_optional(endpoint->owner); mapped_optional(endpoint->tag);
        if(!endpoint->owner && old_board && new_board && old_board->id!=new_board->id) {
          const auto inv=inverse(affine_from(new_board->transform));if(!inv)return {};
          endpoint->offset=transform_point(compose(*inv,affine_from(old_board->transform)),endpoint->offset);
        }
      }
    } else if (candidate.find_group(replacement) || candidate.find_primitive(replacement)) {
      if (auto* layers = mutable_field_layers(candidate, replacement); layers && layers != candidate.object_constraints.mutable_fields(replacement))
        for (auto& layer : *layers) layer.field_id = mapped(layer.field_id);  // tag-only lists move with their stack
    } else if (auto* text = candidate.mutable_find<TextIntent>(replacement)) {
      for (auto& assignment : text->effectors) assignment.effector_id = mapped(assignment.effector_id);
      for (auto& layer : text->field_assignments) layer.field_id = mapped(layer.field_id);
      if (text->path_binding)
        text->path_binding->path = mapped(text->path_binding->path);
    } else if (auto* generate = candidate.mutable_find<GenerateModifierIntent>(replacement)) {
      for (auto& assignment : generate->cloner_effectors)
        assignment.effector_id = mapped(assignment.effector_id);
      for (auto& assignment : generate->field_assignments)
        assignment.field_id = mapped(assignment.field_id);
      mapped_optional(generate->packing.scale_field);
      for (auto* ref : {&generate->halftone.source, &generate->halftone.custom_shape, &generate->circle_packing.target,
           &generate->maze.cutters, &generate->maze.solution_source, &generate->puzzle.outline_shape,
           &generate->puzzle.cut_lines, &generate->puzzle.tab_profile}) mapped_optional(*ref);
      for (auto& shape : generate->halftone.shapes) shape = mapped(shape);
      for (auto& emitter : generate->particles.emitters) emitter = mapped(emitter);
      mapped_optional(generate->particles.prototypes);
      for (auto& binding : generate->particles.prototype_bindings) {
        binding.prototype = mapped(binding.prototype); mapped_optional(binding.collision_proxy);
      }
      mapped_optional(generate->packing.mask_field);
      for (auto* ref : {&generate->cloner_area_reference, &generate->cloner_path_reference, &generate->cloner_point_cloud_reference}) mapped_optional(*ref);
    } else if (auto* effector = candidate.mutable_find<EffectorIntent>(replacement)) {
      for (auto& ref : effector->text_selections) ref.owner = mapped(ref.owner);
      for (auto& assignment : effector->fields) assignment.field_id = mapped(assignment.field_id);
      mapped_optional(effector->target_node_id); mapped_optional(effector->spline_path_id);
    } else if (auto* mask = candidate.mutable_find<MaskObjectIntent>(replacement)) {
      // Copied sources, masters and owner components follow the copy; others stay shared.
      mapped_optional(mask->source); mapped_optional(mask->link); mapped_optional(mask->component);
    } else if (auto* field = candidate.mutable_find<FieldIntent>(replacement)) {
        mapped_optional(field->path_reference);
        mapped_optional(field->point_reference);
      mapped_optional(field->image_reference);
      for (auto& assignment : field->fields) assignment.field_id = mapped(assignment.field_id);
      for (auto& object : field->object_sources) object = mapped(object);
      for (auto* list : {&field->curvature_sources, &field->curvature_occluders,
                         &field->growth_sources, &field->growth_seeds, &field->growth_bridges})
        for (auto& id : *list) id = mapped(id);
    } else if (auto* bend = candidate.mutable_find<BendIntent>(replacement)) {
      for (auto& assignment : bend->field_assignments) assignment.field_id = mapped(assignment.field_id);
      mapped_optional(bend->spline); mapped_optional(bend->rail);
      mapped_optional(bend->slice_extend.cutters);
      mapped_optional(bend->fit_curve.boundary);
      // Bone influence tracks name their Bone; they follow it to the copy.
      for (auto& bone : bend->rig_binding.route) {
        const auto source_bone = bone.bone;
        bone.bone = mapped(source_bone);
        if (bone.bone == source_bone) continue;
        const auto from = rig_binding_bone_influence_property(source_bone);
        for (auto& track : candidate.mutable_animation_tracks())
          if (track.owner == replacement && track.property == from)
            track.property = rig_binding_bone_influence_property(bone.bone);
      }
      // Weighted parts follow the copied artwork; the grids stay shared.
      if (const auto& weights = bend->rig_binding.weights;
          weights && std::ranges::any_of(weights->parts, [&](const auto& part) { return mapped(part.part) != part.part; })) {
        auto parts = weights->parts;
        for (auto& part : parts) part.part = mapped(part.part);
        bend->rig_binding.weights = make_rig_binding_weights(std::move(parts));
      }
      if (const auto& cage = bend->rig_binding.cage;
          cage && std::ranges::any_of(cage->parts, [&](const auto& part) { return mapped(part.part) != part.part; })) {
        auto parts = cage->parts;
        for (auto& part : parts) part.part = mapped(part.part);
        bend->rig_binding.cage = make_rig_binding_cage(std::move(parts));
      }
    } else if (auto* blend = candidate.mutable_find<BlendIntent>(replacement)) {
      for (auto& assignment : blend->effectors)
        assignment.effector_id = mapped(assignment.effector_id);
      mapped_optional(blend->source_a); mapped_optional(blend->source_b);
      mapped_optional(blend->spine);
      mapped_optional(blend->start_anchor_a); mapped_optional(blend->start_anchor_b);
      for (auto& pair : blend->segment_pairs) {
        pair.source_a = mapped(pair.source_a);
        pair.source_b = mapped(pair.source_b);
      }
    }
  }
  remap_copied_track_targets(candidate, *this, cloned);  // Track tags follow copied trackers' renewed tracks
  // Component addresses follow copied internal references; external ones stay.
  for (auto& track : candidate.mutable_animation_tracks()) {
    const std::string_view prefix=track.property.starts_with("effector.assignment.")?"effector.assignment.":
      track.property.starts_with("particle.prototype.")?"particle.prototype.":
      track.property.starts_with("physics.force.target.")?"physics.force.target.":"";
    if (prefix.empty() || !std::ranges::any_of(cloned, [&](const auto& pair) { return pair.second == track.owner; })) continue;
    const auto old_id = track.property.substr(prefix.size(), 36);
    if (const auto found = cloned.find(old_id); found != cloned.end())
      track.property.replace(prefix.size(), 36, found->second.text());
  }
  // References can point forward or across selected roots. Resolve them only
  // after the complete node map exists, and only on newly copied intent: shared
  // source definitions and external users must not be retargeted by duplication.
  for (std::size_t i = destination.appearances_.size(); i < candidate.appearances_.size(); ++i) {
    auto& record = candidate.appearances_[i];
    for (auto& entry : record.base_entries) {
      mapped_optional(entry.material.sdf_source); mapped_optional(entry.material.pattern_source);
      mapped_optional(entry.material.curvature_source); mapped_optional(entry.material.thickness_source);
      for (auto& id : entry.material.curvature_occluders) id = mapped(id);
      for (auto& knot : entry.stroke_width_profile) knot.contour = mapped(knot.contour);
    }
  }
  for (std::size_t i = destination.style_definitions_.size(); i < candidate.style_definitions_.size(); ++i) {
    auto& definition = candidate.style_definitions_[i];
    for (auto& entry : definition.entries) {
      mapped_optional(entry.material.sdf_source); mapped_optional(entry.material.pattern_source);
      mapped_optional(entry.material.curvature_source); mapped_optional(entry.material.thickness_source);
      for (auto& id : entry.material.curvature_occluders) id = mapped(id);
      for (auto& knot : entry.stroke_width_profile) knot.contour = mapped(knot.contour);
    }
    for (auto& effect : definition.effects) {
      remap_effect_references(effect);
      for (auto& layer : effect.fields) if (layer.kind == FieldLayerKind::source) layer.field_id = mapped(layer.field_id);
    }
  }
  for (std::size_t i = destination.base_animation_tracks().size(); i < candidate.base_animation_tracks().size(); ++i) {
    auto& track = candidate.mutable_animation_tracks()[i];
    constexpr std::string_view prefix="physics.constraint.field.";
    if(track.property.starts_with(prefix)) {
      const auto end=track.property.find('.',prefix.size());
      if(end!=std::string::npos)track.property=std::string(prefix)+mapped(Uuid{track.property.substr(prefix.size(),end-prefix.size())}).text()+track.property.substr(end);
    }
    if (!reference_animation_type(track.value_type)) continue;
    for (auto& key : track.keys) {
      auto* value = std::get_if<std::string>(&key.value);
      if (!value) return {};
      if (!value->empty()) *value = mapped(Uuid{*value}).text();
    }
  }
  // Same-document copies keep their swatch links on the copied owners and their
  // renewed appearance entries. Cross-document transfer remaps swatches itself.
  if (!transfer_error) {
    const auto copy_links = [&](const auto& from, auto& to) {
      for (const auto& link : from) {
        const auto owner = cloned.find(link.target.owner.text());
        if (owner == cloned.end() || !candidate.swatches.find_swatch(link.swatch)) continue;
        auto copy = link;
        copy.target.owner = owner->second;
        if (const auto renewed = renewed_components.find(owner->second.text()); renewed != renewed_components.end())
          copy.target.property = remap_property_address(std::move(copy.target.property), renewed->second);
        copy.target.property = remap_property_address(std::move(copy.target.property), cloned);
        to.push_back(std::move(copy));
      }
    };
    copy_links(swatches.swatches().links, candidate.swatches_->links);
    copy_links(swatches.swatches().gradient_links, candidate.swatches_->gradient_links);
  }
  if (transfer_error && (!transfer_error->empty() || !candidate.finish_hierarchy_transfer(*this, cloned,
          timeline(owning_artboard(roots.front())->id).fps, target_board->timeline.fps, *transfer_error, bindings))) return {};
  for (const auto& pair : rig_symmetry.all())
    if (const auto a = cloned.find(pair.first.text()), b = cloned.find(pair.second.text()); a != cloned.end() && b != cloned.end())
      candidate.rig_symmetry_.push_back({a->second, b->second, pair.kind, pair.reflection});
  // A copied character brings its definition, naming the copied parts (rigging section 10.1).
  for (auto definition : characters.all()) {
    const auto owner = cloned.find(definition.owner.text());
    if (owner == cloned.end()) continue;
    const auto copy = [&](const Uuid& id) -> std::optional<Uuid> {
      const auto found = cloned.find(id.text());
      return found == cloned.end() ? std::nullopt : std::optional<Uuid>{found->second};
    };
    definition.owner = owner->second;
    if (!definition.root_part.empty()) definition.root_part = copy(definition.root_part).value_or(Uuid{});
    for (auto& chain : definition.chains) {
      std::vector<Uuid> parts;
      for (const auto& part : chain.parts)
        if (const auto mapped_part = copy(part)) parts.push_back(*mapped_part);
      chain.parts = std::move(parts);
    }
    std::vector<CharacterPoseValue> pose;
    for (auto value : definition.retarget_pose)
      if (const auto mapped_part = copy(value.part)) {
        value.part = *mapped_part;
        pose.push_back(std::move(value));
      }
    definition.retarget_pose = std::move(pose);
    // GAME-032: a Skin's pairs name the copied layers and drawings; pairs outside the copy go.
    for (auto& skin : definition.game_export.skins) {
      std::vector<GameCharacterSkinEntry> entries;
      for (const auto& entry : skin.entries)
        if (const auto layer = copy(entry.layer), drawing = copy(entry.drawing); layer && drawing)
          entries.push_back({*layer, *drawing});
      skin.entries = std::move(entries);
    }
    candidate.characters_.push_back(std::move(definition));
  }
  if(!candidate.surface_materials.copy_tags(*this,cloned))return {};
  // Copied 3D colors and keys must fit the destination's rendering space (cross-document paste).
  if (!candidate.finite() || !rendering_colors_fit(candidate, candidate.color.rendering_space())) return {};
  destination = std::move(candidate);
  destination.mark_changed(created, true);
  if (copied) {
    *copied = std::move(cloned);
    // Every renewed identity, so clips on the copy can map the IDs inside their addresses.
    if (!transfer_error) {
      for (const auto& [old, replacement] : tag_renames) copied->emplace(old, replacement);
      for (const auto& entry : renewed_components) copied->insert(entry.second.begin(), entry.second.end());
      copied->insert(renewed.begin(), renewed.end());
    }
  }
  return created;
}

#include "linked_instance_creation.inc"
}  // namespace vecto::core
