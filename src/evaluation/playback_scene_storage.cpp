#include "vecto/core/playback_cache_scene.hpp"
#include "vecto/core/particle_output.hpp"
#include "vecto/core/spatial_scene.hpp"
#include "vecto/geometry/brush.hpp"
#include "curvature_analysis.hpp"
#include <memory_resource>
#include <unordered_set>

namespace vecto::core {
namespace {
struct Costs {
  std::vector<PlaybackAllocation> result;
  std::pmr::unordered_set<const void*> seen;
  explicit Costs(std::pmr::memory_resource* memory=std::pmr::get_default_resource()) : seen(memory) {}
  std::size_t group{};
  // Account owned allocations together. Shared immutable resources have their
  // own group, avoiding a global ledger node for every per-item UUID/vector.
  struct Group {
    Costs& costs; std::size_t previous;
    Group(Costs& c, const void* identity, std::size_t bytes) : costs(c), previous(c.group) {
      c.seen.insert(identity); c.group = c.result.size(); c.result.push_back({identity, bytes, false});
    }
    ~Group() { costs.group = previous; }
  };
  void add(const void* p, std::size_t bytes) {
    if (p && bytes && seen.insert(p).second) result[group].bytes += bytes;
  }
  template<class T> void vector(const std::vector<T>& values) { add(values.data(), values.capacity()*sizeof(T)); }
  template<class T> void vector(const EvaluatedSharedVector<T>& values) { vector(values.view()); }
  // Embedded brush images are shared across entries and masks: one group each.
  void pixels(const BrushImagePixels& value) {
    if (value.data() && !seen.contains(value.data())) Group g(*this, value.data(), value.size());
  }
  void text(const std::string& value) { if (value.capacity() >= sizeof(std::string)) add(value.data(), value.capacity()+1); }
  void material(const FillMaterialIntent& value) {
    text(value.type_discriminator); text(value.opaque_payload); vector(value.stops); vector(value.noise.remap);
    for (const auto& stop : value.stops) text(stop.id.text());
    vector(value.freeform_points);
    for (const auto& point : value.freeform_points) text(point.id.text());
    if (value.sampling) vector(value.sampling->raw_stops);
  }
  void art(const std::vector<BrushArtShape>& values) {
    vector(values); for (const auto& shape : values) { vector(shape.contours); for (const auto& contour : shape.contours) vector(contour); }
  }
  void mapping(const BrushMapping& value) { vector(value.curve); vector(value.noise.remap); vector(value.variation_noise.remap); }
  void mesh(const std::shared_ptr<const MaterialParameterMesh>& value) {
    if (value && !seen.contains(value.get())) { Group g(*this, value.get(), sizeof(*value)); vector(value->vertices); vector(value->indices); }
  }
  void appearance(const std::vector<EvaluatedAppearanceEntry>& values) {
    if (values.empty() || seen.contains(values.data())) return;
    Group g(*this, values.data(), values.capacity()*sizeof(EvaluatedAppearanceEntry) + 64);
    for (const auto& value : values) {
      text(value.entry.text()); text(value.definition.text()); material(value.material); mesh(value.material_mesh);
      vector(value.stroke_width_profile); vector(value.stroke_width_modulations);
      vector(value.source_pressure_profile); vector(value.dash_pattern); vector(value.sdf_sources);
      for (const auto& source : value.sdf_sources) path(source.path);
      for (const auto& modulation : value.stroke_width_modulations) if (modulation && !seen.contains(modulation.get())) {
        Group modulation_group(*this, modulation.get(), sizeof(*modulation)); vector(modulation->contours);
        for (const auto& contour : modulation->contours) vector(contour);
      }
      art(value.brush_art); art(value.brush_behavior.get().secondary.art);
      for (const auto& m : value.brush_behavior.get().mappings) mapping(m);
      vector(value.brush_behavior.get().textures);
      for (const auto& texture : value.brush_behavior.get().textures) {
        text(texture.name); text(texture.image.name); pixels(texture.image.pixels);
        mapping(texture.strength.mapping); mapping(texture.scale.mapping); mapping(texture.rotation.mapping);
      }
      text(value.brush_behavior.get().tip_image.name); pixels(value.brush_behavior.get().tip_image.pixels);
      if (value.brush_coverage && !seen.contains(value.brush_coverage.get())) {
        Group coverage_group(*this, value.brush_coverage.get(), sizeof(*value.brush_coverage)); vector(value.brush_coverage->marks);
        for (const auto& mark : value.brush_coverage->marks) { vector(mark.contours); for (const auto& contour : mark.contours) vector(contour); }
        pixels(value.brush_coverage->tip_image.pixels);
        for (const auto& texture : {value.brush_coverage->texture, value.brush_coverage->tip_texture}) if (texture) {
          vector(texture->field); vector(texture->parameters); vector(texture->layers);
          vector(texture->shading); vector(texture->half_widths); vector(texture->pressures); vector(texture->offsets);
          for (const auto& layer : texture->layers) pixels(layer.image.pixels);
        }
      }
      if (value.blend_paint) { material(value.blend_paint->source_a.material); material(value.blend_paint->source_b.material); }
      if (value.path_length_material) {
        vector(value.path_length_material->stops); text(value.path_length_material->opaque_payload);
        vector(value.path_length_material->noise.remap);
        if (value.path_length_material->sampling) vector(value.path_length_material->sampling->raw_stops);
      }
      if (value.path_length_table && !seen.contains(value.path_length_table.get())) {
        Group length_table_group(*this, value.path_length_table.get(), sizeof(*value.path_length_table)); vector(value.path_length_table->contours);
        for (const auto& contour : value.path_length_table->contours) {
          vector(contour.segments); for (const auto& segment : contour.segments) vector(segment.leaves);
        }
      }
    }
  }
  void path(const std::shared_ptr<const CanonicalPath>& p) {
    if (!p || seen.contains(p.get())) return;
    Group g(*this, p.get(), sizeof(*p)); vector(p->elements); vector(p->cubic_sources);
    vector(p->selections); vector(p->point_anchors); vector(p->contour_sources);
  }
  void provenance(const std::shared_ptr<const VideoProvenance>& value) {
    if (!value || seen.contains(value.get())) return;
    Group g(*this, value.get(), sizeof(*value)); vector(value->contributors);
    for (const auto& frame : value->contributors) text(frame.source);
  }
  void image(const std::shared_ptr<const ImagePixels>& pixels) {
    if (!pixels || seen.contains(pixels.get())) return;
    Group g(*this, pixels.get(), sizeof(ImagePixels)); vector(pixels->half_rgba);
    if (pixels->preview) image(pixels->preview);
    // External video planes charge the budget of the memory that holds them;
    // GPU pressure may evict scenes holding device-resident planes.
    if (pixels->external && seen.insert(pixels->external.get()).second)
      result.push_back({pixels->external.get(), pixels->external->byte_size(), pixels->external->device_memory()});
  }
  void style(const std::vector<EvaluatedStyleProgram>& styles) {
    if (styles.empty() || seen.contains(styles.data())) return;
    Group g(*this, styles.data(), styles.capacity()*sizeof(EvaluatedStyleProgram) + 64);
    for (const auto& style : styles) {
      appearance(style.entries); vector(style.effects); text(style.tag.text()); text(style.definition.text());
      for (const auto& effect : style.effects) {
        for (const auto* source : {&effect.mask_scene, &effect.lens_scene, &effect.st_map_scene, &effect.texture_scene, &effect.focus_blur_depth_scene, &effect.fx_reference_scene, &effect.surface_scene,
                 &effect.surface_reflection_scene, &effect.light_wrap_scene, &effect.tone_matte_scene,
                 &effect.refine_matte_keep_scene, &effect.refine_matte_remove_scene, &effect.keyer_plate_scene,
                 &effect.keyer_solid_scene, &effect.keyer_garbage_scene, &effect.transition_scene, &effect.lens_flare_dirt_scene})
          if (*source) scene(**source);
        vector(effect.parameter_maps);
        vector(effect.slices.samples);
        vector(effect.coordinate_mesh.vertices);
        if (effect.slices.regions && !seen.contains(effect.slices.regions.get())) {
          Group regions_group(*this, effect.slices.regions.get(), sizeof(*effect.slices.regions));
          vector(*effect.slices.regions);
          for (const auto& region : *effect.slices.regions) vector(region.boundary.elements);
        }
        for (const auto& map : effect.parameter_maps) {
          text(map.property);
          if (map.pixels && !seen.contains(map.pixels.get())) {
            Group pixels_group(*this, map.pixels.get(), sizeof(*map.pixels)); vector(*map.pixels);
          }
          if (map.color_range && !seen.contains(map.color_range.get())) {
            Group color_range_group(*this, map.color_range.get(), sizeof(*map.color_range)); vector(map.color_range->layers);
            for (const auto& layer : map.color_range->layers) image(layer.pixels);
          }
          if (map.optical_flow && map.optical_flow->grid && !seen.contains(map.optical_flow->grid.get())) {
            const auto& grid = *map.optical_flow->grid;
            Group grid_group(*this, &grid, sizeof(grid));
            vector(grid.motion); vector(grid.confidence); vector(grid.forward); vector(grid.inverse);
            vector(grid.forward_confidence); vector(grid.inverse_confidence);
          }
          if (map.curvature && !seen.contains(map.curvature.get())) {
            Group curvature_group(*this, map.curvature.get(), sizeof(*map.curvature));
            if (map.curvature->analysis) {
              add(map.curvature->analysis.get(), sizeof(CurvatureAnalysis));
              const auto& geometry = map.curvature->analysis->visibility();
              if (!seen.contains(&geometry)) { Group geometry_group(*this, &geometry, geometry.bytes()); }
            }
          }
          const auto pass_program = [&](auto&& self, const EvaluatedFieldPassProgram& program) -> void {
            if (seen.contains(&program)) return;
            Group g(*this, &program, sizeof(program));
            vector(program.layers); vector(program.procedurals); vector(program.luts); vector(program.iterations);
            for (const auto& operand : program.operands) vector(*operand);
            for (const auto& source : program.procedurals) {
              if (source.path && !seen.contains(source.path.get())) {
                Group path_group(*this, source.path.get(), sizeof(*source.path));
                vector(source.path->pieces);
                vector(source.path->regions);
                for (const auto& region : source.path->regions) vector(region);
              }
              vector(source.parameters);
              for (const auto& parameter : source.parameters) self(self, *parameter.program);
            }
          };
          if (map.pass_program) pass_program(pass_program, *map.pass_program);
        }
        path(effect.vignette_contour);
        vector(effect.noise_deform_noise.remap); vector(effect.path_blur_segments);
        vector(effect.noise_texture.noise.remap); vector(effect.noise_texture.stops);
        vector(effect.organic_flow.noise.remap); vector(effect.organic_flow.source_remap);
        vector(effect.contour.remap); vector(effect.contour.stops);
        for (const auto& profile : effect.echo_profiles) vector(profile);
        for (const auto& profile : effect.bevel_profiles) vector(profile);
        for (const auto& channel : effect.curves.channels) vector(channel);
        const auto samples = [&](const auto& values) {
          vector(values); for (const auto& sample : values) if (sample.item && !seen.contains(sample.item.get())) {
            Group g(*this, sample.item.get(), sizeof(DrawItem)); item(*sample.item);
          }
        };
        samples(effect.echo_samples); vector(effect.motion_blur_layers);
        for (const auto& layer : effect.motion_blur_layers) samples(layer);
        samples(effect.motion_blur_snapshots);
        vector(effect.temporal_samples); provenance(effect.denoise_input);
        if (effect.denoise_source && !seen.contains(effect.denoise_source.get())) {
          Group denoise_group(*this,effect.denoise_source.get(),sizeof(DrawItem)); item(*effect.denoise_source);
        }
        if (effect.datamosh_source && !seen.contains(effect.datamosh_source.get())) {
          const auto& source=*effect.datamosh_source;
          Group datamosh_group(*this,effect.datamosh_source.get(),sizeof(source));
          if (source.snapshot && !seen.contains(source.snapshot.get())) {
            Group snapshot(*this,source.snapshot.get(),sizeof(*source.snapshot)); text(*source.snapshot);
          }
        }
        vector(effect.temporal_motion);
        if (effect.temporal_geometry && !seen.contains(effect.temporal_geometry.get())) {
          const auto& geometry=*effect.temporal_geometry;
          Group geometry_group(*this,effect.temporal_geometry.get(),sizeof(geometry));
          vector(geometry.frames);vector(geometry.segment_bounds);
          if (geometry.input && !seen.contains(geometry.input.get())) {
            Group input(*this,geometry.input.get(),sizeof(DrawItem));item(*geometry.input);
          }
          for (const auto& frame:geometry.frames) if (frame && !seen.contains(frame.get())) {
            Group curves(*this,frame.get(),sizeof(*frame));vector(*frame);
          }
        }
        for (const auto& sample : effect.temporal_samples)
          if (sample.source.item && !seen.contains(sample.source.item.get())) {
            Group sample_group(*this, sample.source.item.get(), sizeof(DrawItem)); item(*sample.source.item);
          }
      }
    }
  }
  void item(const DrawItem& item) {
    if (item.particle_pose) add(item.particle_pose.get(), sizeof(ParticleSpatialPose));
    if (item.particle_paint) add(item.particle_paint.get(), sizeof(ParticlePaint)+32);
    if (item.particle_batch && !seen.contains(item.particle_batch.get())) {
      const auto& batch = *item.particle_batch;
      Group g(*this, item.particle_batch.get(),
          sizeof(ParticleInstanceBatch) + batch.instances.capacity()*sizeof(ParticleInstance));
      for (const auto& source : batch.templates) if (source.artwork && !seen.contains(source.artwork.get())) {
        Group artwork(*this, source.artwork.get(), source.artwork->capacity()*sizeof(DrawItem));
        for (const auto& member : *source.artwork) this->item(member);
      }
    }
    if (item.particle_instance && item.spatial_card && !seen.contains(item.spatial_card.get())) {
      Group g(*this,item.spatial_card.get(),sizeof(SpatialCard)); vector(item.spatial_card->clipped_polygon);
    }
    path(item.path); path(item.local_clip_path); path(item.continuous_blend_path); path(item.maze_solution);
    vector(item.modifiers); vector(item.modifier_mappings);
    for (const auto& mapping : item.modifier_mappings)
      if (mapping.attachment_points && !seen.contains(mapping.attachment_points.get())) {
        Group g(*this, mapping.attachment_points.get(), sizeof(*mapping.attachment_points));
        vector(*mapping.attachment_points);
      }
    vector(item.composite_scopes); vector(item.clone_occurrences); vector(item.instance_selections);
    vector(item.expansion_path);
    for (const auto& scope : item.composite_scopes) { vector(scope.occurrence.clones); vector(scope.occurrence.expansion_path); }
    appearance(item.appearance_program.view()); style(item.style_program);
    text(item.owner.text()); text(item.source.text());
    if (!item.appearance_layers.empty() && !seen.contains(item.appearance_layers.data())) {
      Group g(*this, item.appearance_layers.data(), item.appearance_layers.capacity()*sizeof(EvaluatedAppearanceLayer) + 64);
      for (const auto& layer : item.appearance_layers) {
        path(layer.path); material(layer.material); mesh(layer.material_mesh); vector(layer.sdf_sources);
        for (const auto& source : layer.sdf_sources) path(source.path);
      }
    }
    for (const auto& occurrence : item.clone_occurrences) add(occurrence.path.data(), occurrence.path.capacity());
    image(item.image_pixels); provenance(item.video_provenance);
    if (item.text_layout && !seen.contains(item.text_layout.get())) {
      Group g(*this, item.text_layout.get(), sizeof(EvaluatedTextLayout) + item.text_layout->byte_size);
    }
    if (item.text_paint_plan && !seen.contains(item.text_paint_plan.get())) {
      Group g(*this, item.text_paint_plan.get(), sizeof(TextPaintPlan)); vector(item.text_paint_plan->batches);
      for (const auto& batch : item.text_paint_plan->batches) path(batch.path);
    }
    if (item.filter_input) scene(*item.filter_input);
  }
  void scene(const EvaluatedScene& value) {
    if (seen.contains(&value)) return;
    Group g(*this, &value, sizeof(value)); vector(value.artboards);
    vector(value.paint_scopes); vector(value.manipulation_proxies); vector(value.dirty_item_indices);
    vector(value.occurrences);
    for (const auto& record : value.occurrences) {
      const auto* boundary = std::get_if<EvaluatedLayerBoundary>(&record);
      const auto* participant = std::get_if<EvaluatedParticipant>(&record);
      if (!boundary && !participant) continue;
      const auto& context = boundary ? boundary->context : participant->context;
      vector(context.occurrence.clones); vector(context.occurrence.expansion_path);
      if (participant) vector(participant->items);
    }
    if (value.layers_3d && !seen.contains(value.layers_3d.get())) {
      Group layers(*this, value.layers_3d.get(), sizeof(Layer3DScene));
      vector(value.layers_3d->layers); vector(value.layers_3d->outer_program);
      vector(value.layers_3d->support.offending_owners);
      for (const auto& layer : value.layers_3d->layers) {
        vector(layer.key.occurrence.clones); vector(layer.key.occurrence.expansion_path);
        vector(layer.participants); vector(layer.regions); vector(layer.body_program);
        for (const auto& participant : layer.participants) {
          vector(participant.items); vector(participant.id.occurrence.clones); vector(participant.id.occurrence.expansion_path);
        }
        for (const auto& region : layer.regions) {
          vector(region.primary_participants); vector(region.original_items); vector(region.key.participants); vector(region.key.scopes);
          for (const auto& participant : region.key.participants) { vector(participant.occurrence.clones); vector(participant.occurrence.expansion_path); }
          for (const auto& scope : region.key.scopes) { vector(scope.occurrence.clones); vector(scope.occurrence.expansion_path); }
        }
      }
    }
    if (value.items.capacity() && !seen.contains(value.items.data())) {
      Group items(*this, value.items.data(), value.items.capacity()*sizeof(DrawItem) + 64);
      for (const auto& draw : value.items) item(draw);
    }
    for (const auto& scope : value.paint_scopes) style(scope.filters);
    for (const auto& proxy : value.manipulation_proxies) vector(proxy.modifier_mappings);
    add(value.point_sources.bucket_count() ? &value.point_sources : nullptr,
        value.point_sources.bucket_count()*sizeof(void*) + value.point_sources.size()*128);
    for (const auto& entry : value.point_sources) {
      const auto& source = entry.second;
      if (source && !seen.contains(source.get())) {
        Group point_group(*this, source.get(), sizeof(EvaluatedPointSource)); vector(source->points);
      }
    }
  }
};
}
std::size_t particle_scene_retained_bytes(const EvaluatedScene& scene) {
  // This complete per-publication walk creates many short-lived identity nodes.
  // Reclaim them together; retain the same shared-resource/deduplication ledger.
  std::pmr::monotonic_buffer_resource scratch;
  Costs costs{&scratch};
  costs.seen.reserve(scene.items.size()*6);
  costs.result.reserve(scene.items.size()+1);
  Costs::Group scene_group(costs,&scene,0);
  for (const auto& item : scene.items.view()) if (item.particle_instance) {
    // Capacity growth and a complete replacement may retain a second instance
    // record, while immutable geometry/style allocations are counted only once.
    costs.result[costs.group].bytes += 2*sizeof(DrawItem);
    costs.item(item);
    for (const auto& scope : item.composite_scopes) costs.text(scope.object.text());
  }
  for (const auto& run : scene.spatial_runs) for (const auto& fragment : run.fragments)
    if (fragment.item < scene.items.size() && scene.items[fragment.item].particle_instance) {
      costs.result[costs.group].bytes += sizeof(SpatialFragment) + fragment.polygon.capacity()*sizeof(Point) + fragment.outer_edges.capacity()/8;
    }
  std::size_t bytes{};
  for (const auto& allocation : costs.result) bytes += allocation.bytes;
  return bytes;
}
std::size_t particle_artwork_retained_bytes(const std::vector<DrawItem>& items) {
  Costs costs;
  Costs::Group group(costs,&items,sizeof(items));
  costs.vector(items);
  for(const auto& item:items)costs.item(item);
  std::size_t bytes{};
  for(const auto& allocation:costs.result)bytes+=allocation.bytes;
  return bytes;
}
// Each retained interaction frame walks the whole scene twice (reservation, then ledger).
// Reclaim the short-lived identity nodes together, as particle_scene_retained_bytes does.
namespace {
struct SceneCosts final {
  std::pmr::monotonic_buffer_resource scratch;
  Costs costs{&scratch};
  explicit SceneCosts(const EvaluatedScene& scene) {
    costs.seen.reserve(scene.items.size()*6); costs.result.reserve(scene.items.size()+1); costs.scene(scene);
  }
};
}  // namespace
std::vector<PlaybackAllocation> playback_scene_allocations(const PlaybackScene& frame) {
  return std::move(SceneCosts(frame.scene).costs.result);
}
std::uint64_t playback_scene_size(const PlaybackScene& frame) {
  return playback_scene_size(frame.scene);
}
std::uint64_t playback_scene_size(const EvaluatedScene& scene) {
  const SceneCosts measured(scene);
  std::uint64_t result{}; for (const auto& cost : measured.costs.result) result += cost.bytes; return result;
}
namespace {
std::uint64_t copy_bytes(const EvaluatedScene& scene, const std::vector<PlaybackAllocation>& costs) {
  auto bytes = costs.front().bytes;
  // Interaction compaction writes the shared display list and must reserve its detachment.
  for (const auto& cost : costs) if (cost.identity == scene.items.data()) bytes += cost.bytes;
  return bytes;
}
}  // namespace
std::uint64_t playback_scene_copy_size(const EvaluatedScene& scene) {
  return copy_bytes(scene, SceneCosts(scene).costs.result);
}
PlaybackSceneCopyCosts playback_scene_copy_costs(const EvaluatedScene& source) {
  PlaybackSceneCopyCosts result{0, std::move(SceneCosts(source).costs.result)};
  result.copy_bytes = copy_bytes(source, result.allocations);
  return result;
}
namespace {
// Live handles read a Lens Flare's evaluated light and centre, and its data is small and
// shared, so a compacted frame keeps it. A frame the canvas stops or scrubs onto would
// otherwise show the generic effect handles until the next edit re-evaluates it.
std::vector<EvaluatedEffect> interaction_effects(const std::vector<EvaluatedEffect>& effects) {
  std::vector<EvaluatedEffect> kept;
  for (const auto& effect : effects) {
    if (effect.type != EffectType::lens_flare || !effect.lens_flare_render.data) continue;
    auto& handles = kept.emplace_back();
    handles.effect = effect.effect;
    handles.type = effect.type;
    handles.lens_flare_render = effect.lens_flare_render;
  }
  return kept;
}
} // namespace
void compact_playback_interaction(PlaybackScene& frame) {
  for (auto& item : frame.scene.items) {
    // Fill/stroke coverage and brush entries are interaction metadata: picking
    // must remain identical when the scene image is resident.
    for (auto& style : item.style_program) style.effects = interaction_effects(style.effects);
    item.appearance_layers = {};
    // The resident image shows these pixels: keep their source identity for canvas chrome.
    if (item.image_pixels && item.image_pixels->source_frame)
      item.image_plate = std::make_shared<const SourcePlate>(SourcePlate{*item.image_pixels->source_frame, tracking_image_domain(*item.image_pixels)});
    item.image_pixels.reset(); item.filter_input.reset();
  }
  // 3D Layer programs index these scopes (artboard extraction remaps them): keep
  // the ranges, drop their effect payloads like the items' above.
  for (auto& scope : frame.scene.paint_scopes) for (auto& style : scope.filters) style.effects = {};
  frame.scene.dirty_item_indices = {};
  // Only the cache fill's layer renderer reads the sampled document.
  frame.sampled.reset();
  frame.interaction_only = true;
}
} // namespace vecto::core
