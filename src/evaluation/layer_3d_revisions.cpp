#include "layer_3d_revisions.hpp"
#include "vecto/core/gaussian_splat_source.hpp"
#include "vecto/core/gltf_frame.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/particles_3d_object.hpp"

#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/shader_program.hpp"

#include <algorithm>
#include <unordered_map>

namespace vecto::core {
namespace {
void color(ContentHasher& hash, Color value) {
  hash << value.red << value.green << value.blue << value.alpha << value.space << value.black << value.ink.text();
}
void material(ContentHasher& hash, const SolidMaterialIntent& value) {
  color(hash, value.base_color);
  hash << value.roughness << value.metalness << value.coat << value.transmission << value.ior
       << value.subsurface_weight << value.subsurface_radius;
}
void ray_visibility(ContentHasher& hash, const RayVisibilityIntent& value) {
  for (const auto& flag : kRayVisibilityFlags) hash << bool(value.*flag.member);
}
// A 3D primitive's sampled Material look: its factors, its graph program and the files its
// texture slots read. Frames evaluated apart (the playback cache fill) then differ when only a
// keyed or time-driven Material does, such as an Image Texture frame range.
void texture(ContentHasher& hash, const GltfTextureBinding& binding) {
  hash << binding.image_revision << binding.artboard << binding.material_object.text() << binding.material_channel
       << (binding.texture ? std::int64_t(*binding.texture) : std::int64_t{-1});
}
void surface(ContentHasher& hash, const ResolvedSurfaceMaterial& value) {
  const auto& look = value.surface;
  hash << value.material.text() << value.tag.text();
  for (const auto channel : look.base_color) hash << channel;
  for (const auto channel : look.emissive) hash << channel;
  hash << look.metallic << look.roughness << look.alpha_cutoff << look.double_sided << look.unlit << look.alpha
       << look.coat << look.transmission << look.ior << look.subsurface_weight << look.subsurface_radius
       << look.displacement_scale << look.displacement_midlevel << look.displacement_offset << look.occlusion_strength
       << look.shadow_catcher << look.shadows_on_transparent;
  hash << look.diffuse_roughness << look.specular << look.coat_roughness << look.coat_ior << look.coat_darkening
       << look.transmission_depth << look.thin_film << look.thin_film_thickness << look.thin_film_ior;
  for (const auto* rgb : {&look.specular_color, &look.coat_color, &look.transmission_color}) {
    for (const auto channel : *rgb) hash << channel;
  }
  // Embedded glTF textures are read from this file (binding.texture indexes it).
  if (value.texture_source) hash << value.texture_source->fingerprint;
  if (value.program) hash << value.program.program->structure_hash << value.program.program->values_hash;
  for (const auto& slot : value.program_textures) {
    texture(hash, slot.binding);
    hash << slot.color;
  }
}
void identity(ContentHasher& hash, const Layer3DParticipantId& id) {
  hash << id.kind << id.intent_owner.text();
  const auto& occurrence = id.occurrence;
  hash << occurrence.solid_owner.text() << occurrence.owner.text() << occurrence.source.text()
       << occurrence.source_root.text() << occurrence.instance << occurrence.member;
  for (const auto& clone : occurrence.clones) hash << clone.owner.text() << clone.source.text() << clone.instance;
  for (const auto& edge : occurrence.expansion_path)
    hash << edge.kind << edge.owner.text() << edge.source_root.text() << edge.index;
}
bool same_image(const std::shared_ptr<const ImagePixels>& a, const std::shared_ptr<const ImagePixels>& b) {
  if (a == b) return true;
  if (!a || !b || a->status != b->status) return false;
  const auto* first = dynamic_cast<const GltfFrame*>(a->external.get());
  const auto* second = dynamic_cast<const GltfFrame*>(b->external.get());
  // glTF evaluation republishes a wrapper and sampled pose even when its inputs
  // are unchanged. Ordinary decoded raster images still invalidate by identity.
  return first && second && same_gltf_frame(*first, *second);
}
bool same_surface(const std::shared_ptr<const ResolvedSurfaceMaterial>& a,
                  const std::shared_ptr<const ResolvedSurfaceMaterial>& b) {
  return a == b || (a && b && *a == *b);
}
bool artwork_equal(const DrawItem& a, const DrawItem& b) {
  // Layer/enclosing appearance is held in the outer scope program, separately.
  // A 3D primitive's Material tag is sampled into its item, as a glTF frame's tags are.
  return same_surface(a.surface_material, b.surface_material) && a.color == b.color && a.appearance_layers == b.appearance_layers &&
      a.appearance_program == b.appearance_program && a.style_program == b.style_program &&
      a.image_key == b.image_key && same_image(a.image_pixels, b.image_pixels) && a.paint_raster == b.paint_raster &&
      same_raster_warp(a.raster_warp, b.raster_warp) && same_data_gradient_field(a.data_field, b.data_field) &&
      a.filter_input == b.filter_input && a.local_clip == b.local_clip && a.local_clip_path == b.local_clip_path;
}
bool same_scope_appearance(const EvaluatedPaintScope& a, const EvaluatedPaintScope& b) {
  return a.opacity == b.opacity && a.blend_mode == b.blend_mode && a.filters == b.filters &&
      a.clip == b.clip && a.clip_to_world == b.clip_to_world && a.shape_clip == b.shape_clip;
}
template <class Range> void values(ContentHasher& hash, const Range& range) {
  for (const auto value : range) hash << value;
}
// Full chunks hash once into a cached fingerprint; frames sharing a history prefix
// then hash only the chunks they do not share.
template <class T, class F> void history(ContentHasher& hash, const ChunkedHistory<T>& values, F element) {
  hash << values.size();
  for (std::size_t c = 0; c < values.chunk_count(); ++c) {
    const auto& chunk = values.chunk(c); const auto used = values.chunk_used(c);
    if (used < ChunkedHistory<T>::kChunk) {
      for (std::size_t i = 0; i < used; ++i) element(hash, chunk.values[i]);
      continue;
    }
    ContentFingerprint summary;
    if (!chunk.summary(summary.low, summary.high)) {
      ContentHasher part;
      for (std::size_t i = 0; i < used; ++i) element(part, chunk.values[i]);
      summary = part.finish(); chunk.set_summary(summary.low, summary.high);
    }
    hash << summary;
  }
}
// A step's Field stacks, Grid Flow, Avoid, Follow Surface and Form operators: each decides where particles go, so
// an edit of one must give the body a new identity at the same frame.
void step_fields(ContentHasher& hash, const Particle3DStepFields& fields) {
  hash << fields.programs().size();
  for (const auto& program : fields.programs()) {
    hash << (program.words ? program.words->size() : 0U);
    if (program.words) values(hash, *program.words);
    hash << program.paths.size();
    for (const auto& [word, path] : program.paths)
      hash << word << (path ? path->digest : 0U) << (path ? path->words.size() : 0U);
  }
  hash << fields.force_programs().size();
  values(hash, fields.force_programs());
  hash << fields.grid_flows().size();
  for (const auto& flow : fields.grid_flows()) {
    hash << flow.change << flow.plane << flow.turn << flow.snap << flow.distance << flow.time << flow.variation
         << flow.heading << flow.heading_variation << flow.heading_chance
         << flow.pitch << flow.pitch_variation << flow.pitch_chance
         << flow.constrain << flow.cell << flow.seed << flow.condition;
    values(hash, flow.start_from_world);
    values(hash, flow.world_from_start);
    hash << flow.populations.size();
    values(hash, flow.populations);
  }
  hash << fields.avoids().size();
  for (const auto& avoid : fields.avoids()) {
    hash << avoid.response << avoid.blocked << avoid.own << avoid.trails << avoid.distance << avoid.variation
         << avoid.thickness << avoid.turn_angle << avoid.margin << avoid.tries << avoid.seed << avoid.condition;
    hash << avoid.populations.size();
    values(hash, avoid.populations);
    hash << avoid.surfaces.size();
    for (const auto& surface : avoid.surfaces) {
      // A grid's digest names its geometry inputs; equal inputs bake equal grids.
      hash << (surface.grid ? surface.grid->digest : 0U) << (surface.grid ? surface.grid->words.size() : 0U)
           << surface.scale;
      // A posable grid's digest names only its rig: the step's pose shapes it.
      hash << (surface.pose ? surface.pose->words.size() : 0U);
      if (surface.pose) values(hash, surface.pose->words);
      values(hash, surface.start_from_world);
      values(hash, surface.end_from_world);
      values(hash, surface.world_from_start);
    }
  }
  hash << fields.surface_follows().size();
  for (const auto& follow : fields.surface_follows()) {
    hash << follow.movement << follow.distance << follow.pull << follow.pull_variation << follow.offset
         << follow.offset_variation << follow.friction << follow.separate << follow.adhesion
         << follow.adhesion_variation << follow.seed << follow.condition;
    hash << follow.populations.size();
    values(hash, follow.populations);
    hash << follow.surfaces.size();
    for (const auto& surface : follow.surfaces) {
      hash << (surface.grid ? surface.grid->digest : 0U) << (surface.grid ? surface.grid->words.size() : 0U)
           << surface.scale;
      hash << (surface.pose ? surface.pose->words.size() : 0U);
      if (surface.pose) values(hash, surface.pose->words);
      values(hash, surface.start_from_world);
      values(hash, surface.end_from_world);
      values(hash, surface.world_from_end);
    }
  }
  hash << fields.forms().size();
  for (const auto& form : fields.forms()) {
    hash << form.operation << form.distribution << form.approach << form.arrival << form.braking << form.align
         << form.time << form.time_variation << form.min_speed << form.brake_distance << form.strength << form.tolerance
         << form.offset << form.offset_variation << form.color << form.align_distance << form.align_strength << form.seed
         << form.index << form.condition;
    hash << form.targets.size();
    for (const auto& target : form.targets) {
      hash << (target.table ? target.table->digest : 0U) << (target.table ? target.table->words.size() : 0U);
      hash << (target.pose ? target.pose->words.size() : 0U);
      if (target.pose) values(hash, target.pose->words);
      hash << target.weight << target.entries;
      values(hash, target.world_from_start);
      values(hash, target.world_from_end);
    }
    hash << form.populations.size();
    values(hash, form.populations);
  }
}
void particle_body(ContentHasher& hash, const Particle3DFrame& frame) {
  // Body identity includes sampled simulation inputs and current presentation.
  // GPU history admission stays separate, so look/camera edits can reuse state.
  hash << frame.owner.text() << frame.artboard.text() << frame.seconds << frame.simulation_start
       << frame.size << frame.intensity << frame.capacity << frame.completed_ticks << frame.oriented;
  hash << frame.looks.size();
  for(const auto& look:frame.looks) {
    hash << look.size << look.size_variation << look.opacity_variation << look.hue_variation << look.intensity << look.opacity << look.shape << look.blend;color(hash,look.color);
    hash << look.visibility << look.motion_blur;for(double depth:look.visibility_depths)hash << depth;
    for(const auto& sample:look.life) {hash << sample.size << sample.opacity;for(float value:sample.color)hash << value;}
    hash << look.sprites.size() << look.sprite_pick << look.sprite_seed;
    for(const auto& sprite:look.sprites)hash << (sprite.sprite?sprite.sprite->serial:0) << sprite.timing << sprite.rate;
    hash << look.objects.size();
    for(const auto& object:look.objects)hash << (object?object->serial:0);
    hash << look.streak_length << look.streak_max_length;
    hash << look.light_response << look.roundness << look.translucency;
    hash << look.cast_shadows << look.receive_shadows << look.shadow_density;
  }
  hash << frame.trails.size();
  for(const auto& trail:frame.trails) {
    hash << trail.id.text() << trail.ring << trail.populations.size();for(float value:trail.populations)hash << value;
    hash << trail.ticks.size();for(const auto& tick:trail.ticks)hash << tick.length << tick.interval << tick.points;
    hash << trail.length << trail.width << trail.opacity << trail.intensity << trail.points << trail.blend << trail.color;
    for(const auto& sample:trail.along) {hash << sample.width << sample.opacity;for(float value:sample.color)hash << value;}
  }
  hash << frame.connects.size();
  for(const auto& connect:frame.connects) {
    hash << connect.id.text() << connect.populations.size();for(float value:connect.populations)hash << value;
    hash << connect.distance << connect.min_distance << connect.maximum << connect.width << connect.opacity << connect.intensity
         << connect.fade << connect.fade_start << connect.blend << connect.color_mode;
    for(float value:connect.color)hash << value;
  }
  hash << frame.kaleidoscopes.size();
  for(const auto& kaleidoscope:frame.kaleidoscopes) {
    hash << kaleidoscope.id.text() << kaleidoscope.populations.size();for(float value:kaleidoscope.populations)hash << value;
    values(hash, kaleidoscope.output_from_object.m);
    for(const auto mirror:kaleidoscope.mirror)hash << mirror;
    hash << kaleidoscope.radial << kaleidoscope.axis << kaleidoscope.sectors << kaleidoscope.alternate;
  }
  hash << frame.origin.x << frame.origin.y << frame.origin.z;
  const auto& board = frame.board_to_world;
  hash << board.a << board.b << board.c << board.d << board.tx << board.ty;
  values(hash, frame.output_from_world.m); values(hash, frame.output_from_local.m);
  const auto& camera = frame.camera;
  const auto lens = camera_intrinsics(camera);
  hash << camera.width << camera.height << camera.clip_depth << camera.near_depth() << camera.far_depth()
       << lens.orthographic << lens.fx << lens.fy << lens.cx << lens.cy;
  values(hash, camera.world_to_view.m);
  hash << frame.shutter << frame.shutter_offset << frame.output_samples << frame.soft_intersection;
  hash << frame.fog_near << frame.fog_far << frame.fog_amount << frame.fog_color.red << frame.fog_color.green << frame.fog_color.blue << frame.fog_color.alpha;
  if (frame.splats) {
    // A Gaussian Splat body: its decoded capture and every authored setting it draws with.
    const auto& settings = frame.splats->settings;
    hash << (frame.splats->source ? frame.splats->source->fingerprint : std::string{});
    hash << settings.opacity << settings.size << settings.view_dependence << settings.input_space
         << settings.blend_space << settings.min_opacity << settings.max_size << settings.offset << settings.crop
         << settings.invert_crop << settings.light_response << settings.delight << settings.captured_specular
         << settings.normals << settings.cast_shadows << settings.receive_shadows;
    // Field targets (section 8): the compiled programs and the curve tables they read.
    for (const auto& program : frame.splats->fields) {
      hash << (program.words ? program.words->size() : 0U);
      if (program.words) values(hash, *program.words);
      for (const auto& [word, path] : program.paths) {
        hash << word << (path ? path->words.size() : 0U);
        if (path) values(hash, path->words);
      }
    }
    for (std::size_t axis = 0; axis < 3; ++axis) hash << settings.crop_center[axis] << settings.crop_size[axis];
  }
  // The 3D Layer's lights a lit body reads (gathered only while it is lit).
  hash << frame.lights.size();
  for (const auto& light : frame.lights) {
    values(hash, light.world_from_local.m);
    hash << light.width << light.height << light.spread << light.flux[0] << light.flux[1] << light.flux[2];
  }
  // Its environment light: the source's identity (an Image's file bytes), gain and rotation.
  hash << frame.lit << frame.shadow_columns << frame.environment.has_value();
  if (frame.environment) {
    hash << static_cast<int>(frame.environment->kind) << frame.environment->gain << frame.environment->rotation;
    hash << reinterpret_cast<std::uintptr_t>(frame.environment->image.get());
  }
  hash << frame.catchers.size();
  for (const auto& catcher : frame.catchers) {
    values(hash, catcher.world_from_local.m);
    hash << catcher.width << catcher.height << catcher.opacity;
  }
  if (frame.shutter > 0) for (std::size_t side = 0; side < 2; ++side) {
    const auto& open = frame.shutter_cameras[side];const auto intrinsics = camera_intrinsics(open);
    hash << open.width << open.height << intrinsics.orthographic << intrinsics.fx << intrinsics.fy << intrinsics.cx << intrinsics.cy;
    values(hash, open.world_to_view.m);
    values(hash, frame.shutter_output_from_world[side].m); values(hash, frame.shutter_output_from_local[side].m);
  }
  history(hash, frame.force_ticks, [](ContentHasher& hash, const Particle3DForceTick& tick) {
    hash << tick.start << tick.end << tick.space << tick.maximum << bool(tick.coordinates);
    if (tick.coordinates) {
      values(hash, tick.coordinates->world_from_local.m); values(hash, tick.coordinates->local_from_world.m);
      hash << tick.coordinates->conditions.size();
      for (const auto& condition : tick.coordinates->conditions) {
        hash << condition.property << condition.extract << condition.comparison << condition.combine << condition.bypass
             << condition.value << condition.value_2 << condition.tolerance << condition.chance << condition.seed;
        values(hash, condition.start_from_world); hash << condition.chain.size(); values(hash, condition.chain);
      }
      hash << tick.coordinates->colliders.size();
      for (const auto& collider : tick.coordinates->colliders) {
        hash << collider.shape << collider.side << collider.response << collider.bounce << collider.friction << collider.radius;
        values(hash, collider.half_extent);
        for (const auto* pose : {&collider.start_from_world, &collider.end_from_world, &collider.world_from_start, &collider.world_from_end})
          values(hash, *pose);
        hash << collider.populations.size(); values(hash, collider.populations);
      }
      hash << tick.coordinates->speeds.size();
      for (const auto& speed : tick.coordinates->speeds) {
        hash << speed.mode << speed.first << speed.second << speed.populations.size(); values(hash, speed.populations);
      }
      hash << tick.coordinates->kills.size();
      for (const auto& kill : tick.coordinates->kills) {
        const auto& region = kill.region;
        hash << kill.mode << kill.first << kill.second << region.shape << region.side << region.radius;
        values(hash, region.half_extent);
        for (const auto* pose : {&region.start_from_world, &region.end_from_world}) values(hash, *pose);
        hash << kill.populations.size(); values(hash, kill.populations);
      }
      hash << tick.coordinates->turns.size();
      for (const auto& turn : tick.coordinates->turns) {
        hash << turn.role << turn.spin_axis << turn.align_axis << turn.rate << turn.variation << turn.strength << turn.seed;
        values(hash, turn.axis); hash << turn.populations.size(); values(hash, turn.populations);
      }
      hash << tick.coordinates->follows.size();
      for (const auto& follow : tick.coordinates->follows) {
        hash << follow.end << follow.speed << follow.strength << follow.radius << follow.range;
        for (const auto* pose : {&follow.start_from_world, &follow.world_from_start, &follow.world_from_end}) values(hash, *pose);
        hash << (follow.path ? follow.path->digest : 0U) << (follow.path ? follow.path->words.size() : 0U);
        hash << follow.populations.size(); values(hash, follow.populations);
      }
      hash << tick.coordinates->neighbours.size();
      for (const auto& neighbour : tick.coordinates->neighbours) {
        hash << neighbour.role << neighbour.mode << neighbour.neighbours << neighbour.radius << neighbour.first << neighbour.second
             << neighbour.third << neighbour.populations.size();
        values(hash, neighbour.populations);
      }
      hash << tick.coordinates->changes.size();
      for (const auto& change : tick.coordinates->changes) {
        hash << change.condition << change.targets.size();
        values(hash, change.targets);
      }
      step_fields(hash, tick.coordinates->fields);
    }
    hash << tick.forces.size();
    for (const auto& force : tick.forces) {
      for (const auto* array : {&force.vector, &force.parameters, &force.center,
          &force.noise, &force.evolution, &force.domain_x, &force.domain_y, &force.domain_z,
          &force.shape}) values(hash, *array);
      values(hash, force.radial); hash << force.condition;
      values(hash, force.signal); hash << force.noise_seed;
      values(hash, force.family_settings);
      hash << force.group_weights.size();values(hash,force.group_weights);
      hash << force.remap.size();
      for (const auto& knot : force.remap) values(hash, knot);
    }
  });
  hash << frame.groups.size();
  for (const auto& group : frame.groups) hash << group.text();
  hash << frame.emitters.size();
  for (const auto& emitter : frame.emitters) hash << emitter.text();
  history(hash, frame.runs, [](ContentHasher& hash, const Particle3DRun& run) {
    hash << run.start << run.interval << run.lifetime << run.radius << run.speed << run.width << run.height << run.depth
         << run.group << run.emitter << run.tick << run.seed << run.shape << run.emit_from
         << run.direction << run.spread << run.speed_variation << run.lifetime_variation << run.inherit_velocity
         << run.rotation_variation;
    values(hash, run.increment); values(hash, run.artboard_from_emitter.m);
    // A source's digest names its geometry inputs; equal inputs build equal tables.
    hash << bool(run.source);
    if (run.source) hash << run.source->digest << run.source->words.size();
    hash << bool(run.pose());
    if (run.pose()) hash << run.pose()->digest << run.pose()->words.size();
    hash << bool(run.branching());
    if (const auto* branching = run.branching()) {
      hash << branching->even << branching->branches << branching->points << branching->spacing << branching->jitter
           << branching->angle << branching->angle_variation << branching->roll << branching->roll_variation;
    }
    hash << bool(run.motion);
    if (run.motion) {
      hash << run.motion->segments.size();
      for (const auto& segment : run.motion->segments) {
        hash << segment.start << segment.end << segment.operations.size();
        for (const auto& operation : segment.operations) {
          hash << operation.kind; values(hash, operation.first); values(hash, operation.last);
        }
      }
    }
  });
}
}  // namespace

Layer3DRevisionHistory::Layer3DRevisionHistory(const EvaluatedScene* previous) {
  if (!previous) return;
  if (previous->layers_3d) for (const auto& layer : previous->layers_3d->layers) layers.emplace(layer.key, &layer);
  for (const auto& scope : previous->paint_scopes)
    scopes.emplace(Layer3DPaintScopeId{scope.owner, scope.occurrence, scope.filter_layer}, &scope);
}
void update_layer_3d_revisions(const Document& document, const EvaluatedScene& scene,
    Layer3DScope& layer, const EvaluatedScene* previous, const Layer3DRevisionHistory& history) {
  const auto old_entry = history.layers.find(layer.key);
  const auto* old = old_entry == history.layers.end() ? nullptr : old_entry->second;
  const auto appearance_changed = [&](const EvaluatedPaintScope& scope) {
    const auto prior = history.scopes.find({scope.owner, scope.occurrence, scope.filter_layer});
    return prior == history.scopes.end() || !same_scope_appearance(*prior->second, scope);
  };
  std::vector<std::size_t> physical_items;
  for (const auto& participant : layer.participants)
    physical_items.insert(physical_items.end(), participant.items.begin(), participant.items.end());
  std::ranges::sort(physical_items);
  ContentHasher membership, geometry, transport, composition, sampling, routing;
  std::vector<std::uint64_t> members;
  std::unordered_map<SolidFrameOccurrence, const Layer3DParticipant*, SolidFrameOccurrenceHash> previous_participants;
  if (old) for (const auto& participant : old->participants)
    previous_participants.emplace(participant.id.occurrence, &participant);
  // Depth-ordered participant scopes are consumed by primary composition rather
  // than emitted as body enter_scope commands. Include their effective opacity
  // and blend even when a default-valued scope disappears from the next frame.
  std::unordered_map<std::size_t, const EvaluatedPaintScope*> primary_scopes;
  for (const auto& scope : scene.paint_scopes)
    if (scope.depth_ordered_card) primary_scopes.try_emplace(scope.begin, &scope);
  bool artwork_changed = !old;
  bool body_appearance_changed = !old;
  for (const auto& participant : layer.participants) {
    ContentHasher member; identity(member, participant.id); members.push_back(member.finish().low);
    identity(geometry, participant.id);
    const auto scope = participant.items.empty() ? primary_scopes.end() : primary_scopes.find(participant.items.front());
    composition << (scope == primary_scopes.end() ? 1. : scope->second->opacity)
                << (scope == primary_scopes.end() ? BlendMode::normal : scope->second->blend_mode);
    for (const auto value : participant.artboard_from_local.m) geometry << value;
    const Layer3DParticipant* prior{};
    if (const auto found = previous_participants.find(participant.id.occurrence);
        found != previous_participants.end() && found->second->id == participant.id) prior = found->second;
    if (!prior || prior->items.size() != participant.items.size()) artwork_changed = true;
    for (std::size_t i = 0; i < participant.items.size(); ++i) {
      const auto& item = scene.items[participant.items[i]];
      if (item.path) geometry << path_fingerprint(*item.path);
      if (item.parametric_3d) {
        geometry << item.parametric_3d->kind << item.parametric_3d->edges << item.parametric_3d->variant;
        for (const auto& spec : parametric_3d_numbers()) geometry << (*item.parametric_3d).*spec.member;
      }
      if (item.surface_material) surface(transport, *item.surface_material);
      // Clone Info values reach the Material programs like surface values.
      if (const auto& clone = item.clone_shading) {
        color(transport, clone->color);
        transport << clone->hue << clone->saturation << clone->lightness << clone->value << clone->opacity
                  << clone->index << clone->member << clone->count << clone->random;
        for (std::size_t axis = 0; axis < 3; ++axis)
          transport << clone->position[axis] << clone->rotation[axis] << clone->scale[axis];
      }
      if (item.image_pixels) if (const auto* frame=dynamic_cast<const GltfFrame*>(item.image_pixels->external.get())) {
        geometry << frame->source->fingerprint << frame->settings.scene << frame->settings.clip << frame->seconds;
        for (const bool visible:frame->node_visibility) geometry << visible;
        transport << frame->source->fingerprint << frame->settings.receive_shadows;
        ray_visibility(transport, frame->settings.visibility);
      }
      if (prior && i < prior->items.size() && prior->items[i] < previous->items.size())
        artwork_changed |= !artwork_equal(item, previous->items[prior->items[i]]);
    }
    const auto owner = participant.id.intent_owner;
    if (const auto* solid = document.solids.solid(owner); participant.id.kind == Layer3DParticipantKind::solid && solid) {
      geometry << solid->mode << solid->direction << solid->depth << solid->bevel_radius << solid->inflate_amount
               << solid->smoothing << solid->angle_limit << solid->smoothing_angle;
      material(transport, solid->material); transport << solid->ao.strength << solid->ao.radius << solid->receive_shadows;
      ray_visibility(transport, solid->visibility);
    } else if (const auto* plane = document.planes.plane(owner); participant.id.kind == Layer3DParticipantKind::catcher && plane) {
      geometry << plane->width << plane->height;
      material(transport, plane->material);
      transport << plane->opacity << plane->shadows_on_transparent << plane->ao.strength << plane->ao.radius;
    } else if (const auto* light = document.area_lights.area_light(owner); participant.id.kind == Layer3DParticipantKind::area_light && light) {
      geometry << light->width << light->height;
      color(transport, light->color);
      transport << light->power << light->spread << light->scrim << light->feather
                << light->tilt_horizontal << light->tilt_vertical;
    }
  }
  std::ranges::sort(members);
  for (const auto member : members) membership << member;
  layer.revisions.membership = membership.finish().low;
  layer.revisions.geometry = geometry.finish().low;
  layer.revisions.artwork = old ? old->revisions.artwork + artwork_changed : 1;
  for (const auto& command : layer.body_program) {
    composition << command.operation;
    composition << bool(command.particles);
    if (command.particles) particle_body(composition, *command.particles);
    if (command.operation == Layer3DPaintOperation::draw_item) {
      const auto& item = scene.items[command.index];
      identity(composition, {Layer3DParticipantKind::artwork, item.source.empty() ? item.owner : item.source,
          make_frame_occurrence({}, item)});
      composition << item.role;
    } else if (command.operation == Layer3DPaintOperation::replace_region) {
      const auto& region = layer.regions[command.index];
      for (const auto p : region.primary_participants) {
        identity(routing, layer.participants[p].id);
        identity(composition, layer.participants[p].id);
      }
      routing << region.kind;
      for (const auto& scope : region.key.scopes) {
        identity(routing, {Layer3DParticipantKind::artwork, scope.owner, scope.occurrence});
        routing << scope.filter_layer;
      }
    } else if (command.operation == Layer3DPaintOperation::draw_layer && scene.layers_3d &&
               command.index < scene.layers_3d->layers.size()) {
      const auto& child = scene.layers_3d->layers[command.index];
      identity(composition, {Layer3DParticipantKind::artwork, child.key.owner, child.key.occurrence});
      composition << child.revisions.transport << child.revisions.composition << child.revisions.post_appearance;
    }
    if (command.operation == Layer3DPaintOperation::enter_scope) {
      const auto& scope = scene.paint_scopes[command.index];
      const auto owner = scope.owner;
      composition << owner.text() << scope.blend_mode << scope.filter_layer << bool(scope.clip) << bool(scope.shape_clip);
      identity(composition, {Layer3DParticipantKind::artwork, owner, scope.occurrence});
      if (old && previous) {
        const bool changed = appearance_changed(scope);
        body_appearance_changed |= changed;
        // Child boundaries affect body composition only. Their appearance never
        // changes the parent's physical artwork or transport scene.
        const auto item = std::ranges::lower_bound(physical_items, scope.begin);
        const bool physical = item != physical_items.end() && *item < scope.end;
        artwork_changed |= changed && physical;
      }
    }
  }
  layer.revisions.artwork = old ? old->revisions.artwork + artwork_changed : 1;
  layer.revisions.body_appearance = old ? old->revisions.body_appearance + body_appearance_changed : 1;
  composition << layer.revisions.body_appearance;
  layer.revisions.composition = composition.finish().low;
  layer.revisions.primary_routing = routing.finish().low;
  const auto& settings = layer.settings;
  transport << settings.diffuse_bounces << settings.reflection_bounces << settings.refraction_bounces
            << settings.volume_bounces << settings.environment << settings.environment_exposure << settings.environment_rotation
            << settings.dicing_rate
            << (settings.environment_image ? settings.environment_image->text() : std::string{})
            << layer.revisions.membership << layer.revisions.geometry << layer.revisions.artwork;
  layer.revisions.transport = transport.finish().low;
  sampling << settings.samples << settings.adaptive_threshold << settings.adaptive_min_samples << settings.denoise;
  layer.revisions.sampling = sampling.finish().low;
  const bool post_changed = !old || appearance_changed(scene.paint_scopes[layer.boundary_scope]);
  layer.revisions.post_appearance = old ? old->revisions.post_appearance + post_changed : 1;
  for (auto& region : layer.regions) {
    region.id.program_revision = layer.revisions.composition;
    region.receiver_prefix.revision = layer.revisions.artwork ^ layer.revisions.composition;
  }
}
}  // namespace vecto::core
