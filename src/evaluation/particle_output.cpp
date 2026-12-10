#include "vecto/core/particle_output.hpp"
#include "vecto/core/graph_particles.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "effector_field_evaluator.hpp"
#include "vecto/core/work_pool.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_map>

namespace vecto::core {
namespace {
std::uint32_t random_identity(std::uint32_t hash, std::uint64_t ordinal) {
  for (unsigned shift = 0; shift < 64; shift += 8)
    hash = (hash ^ static_cast<std::uint8_t>(ordinal >> shift)) * 16777619u;
  return hash;
}
bool alive(const Particle& particle, double time) {
  return particle.lifetime > 0 && time >= particle.birth_time &&
      time < particle.birth_time + particle.lifetime;
}
struct StyleKey final {
  const ParticlePrototype* prototype{};
  double opacity{1}, hue{}, saturation{}, lightness{};
  Color color{255,255,255,255};
  bool operator==(const StyleKey&) const = default;
};
struct StyleHash final {
  std::size_t operator()(const StyleKey& key) const noexcept {
    auto hash = std::hash<const void*>{}(key.prototype);
    const auto mix = [&](std::size_t value) { hash ^= value + 0x9e3779b9 + (hash << 6) + (hash >> 2); };
    for (const auto value : {key.opacity,key.hue,key.saturation,key.lightness}) mix(std::hash<double>{}(value));
    for (const auto value : {key.color.red,key.color.green,key.color.blue,key.color.alpha,key.color.black})
      mix(std::hash<double>{}(value));
    mix(static_cast<std::size_t>(key.color.space));
    mix(key.color.ink.handle());
    return hash;
  }
};
bool shared_solid_paint(const DrawItem& item) {
  if (item.image_pixels || item.text_paint_plan || item.filter_input || item.particle_paint ||
      item.continuous_blend_owner) return false;
  const auto solid = [](const auto& entry) {
    return entry.material.type == FillMaterialType::solid && entry.sdf_sources.empty() && !entry.material_mesh;
  };
  const auto simple = [&](const auto& entry) {
    return solid(entry) && !entry.blend_paint && !entry.path_length_material &&
        !entry.perspective_stroke && entry.brush_family == BrushFamily::none &&
        !entry.brush_coverage && entry.stroke_width_profile.empty() &&
        entry.stroke_width_modulations.empty() && entry.source_pressure_profile.empty();
  };
  return std::ranges::all_of(item.appearance_program, simple) &&
      std::ranges::all_of(item.appearance_layers, solid) &&
      std::ranges::all_of(item.style_program, [&](const auto& style) {
        return style.effects.empty() && std::ranges::all_of(style.entries, simple);
      });
}
struct BirthTemplate {
  std::shared_ptr<const std::vector<DrawItem>> items;
  bool shared_solid{}, batchable{}, has_bounds{};
  Rect visual_bounds{};
};
std::shared_ptr<const std::vector<DrawItem>> circle_template(
    const Document& document, const Uuid& owner, double radius) {
  if (!std::isfinite(radius) || !(radius > 0)) throw std::runtime_error("Particle prototype is unavailable");
  constexpr double k = .5522847498307936;
  CanonicalPath path;
  path.bounds = {-radius,-radius,2*radius,2*radius};
  path.elements = {{PathVerb::move, {{{radius,0},{},{}}}},
      {PathVerb::cubic, {{{radius,k*radius},{k*radius,radius},{0,radius}}}},
      {PathVerb::cubic, {{{-k*radius,radius},{-radius,k*radius},{-radius,0}}}},
      {PathVerb::cubic, {{{-radius,-k*radius},{-k*radius,-radius},{0,-radius}}}},
      {PathVerb::cubic, {{{k*radius,-radius},{radius,-k*radius},{radius,0}}}},
      {PathVerb::close,{}}};
  DrawItem item;
  item.owner = owner; item.local_bounds = item.transformed_bounds = path.bounds;
  item.path = std::make_shared<const CanonicalPath>(std::move(path));
  apply_appearance_program(document, owner, item);
  return std::make_shared<const std::vector<DrawItem>>(std::vector<DrawItem>{std::move(item)});
}
void move_paint(DrawItem& item, AffineTransform placement, std::string_view identity) {
  // Solid styles have no world mapping: preserve their shared immutable batch.
  const auto move_entries = [&](EvaluatedAppearanceProgram& entries) {
    if (std::ranges::none_of(entries.view(), [](const auto& entry) {
          return entry.material.type != FillMaterialType::solid || entry.blend_paint.has_value();
        })) return;
    for (auto& entry : entries) {
      entry.mapping_world = compose(placement, entry.mapping_world);
      if (entry.blend_paint) {
        entry.blend_paint->source_a.mapping_world = compose(placement, entry.blend_paint->source_a.mapping_world);
        entry.blend_paint->source_b.mapping_world = compose(placement, entry.blend_paint->source_b.mapping_world);
      }
    }
  };
  move_entries(item.appearance_program);
  if (std::ranges::any_of(item.appearance_layers.view(), [](const auto& layer) {
        return layer.material.type != FillMaterialType::solid;
      })) for (auto& layer : item.appearance_layers) layer.mapping_world = compose(placement, layer.mapping_world);
  if (std::ranges::any_of(item.style_program.view(), [](const auto& style) {
        return std::ranges::any_of(style.entries.view(), [](const auto& entry) {
          return entry.material.type != FillMaterialType::solid || entry.blend_paint.has_value();
        });
      })) for (auto& style : item.style_program) move_entries(style.entries);
  for (auto& scope : item.composite_scopes) {
    // A prototype's isolated group is isolated per particle, not across all births.
    scope.object = Uuid{scope.object.text() + '/' + std::string(identity)};
    scope.particle_source_plane = true;
    if (scope.clip || scope.shape_clip) scope.clip_to_world = compose(placement, scope.clip_to_world);
  }
}
// Splits independent per-particle work across the shared geometry pool;
// small populations, cache workers and nested batches stay serial.
void particle_ranges(std::size_t count, const std::function<void(std::size_t,std::size_t)>& body) {
  constexpr std::size_t grain = 4096;
  const auto tasks = (count + grain - 1) / grain;
  parallel_work(tasks, count * 16, [&](std::size_t task) {
    body(task * grain, std::min(count, (task + 1) * grain));
  }, WorkOrder::stable);
}
// Per-thread scratch reused across frames: large populations would otherwise
// fault in tens of megabytes of fresh pages every evaluation.
// Distinct templates per batch; the renderer packs one stamp each into an atlas.
constexpr std::size_t kMaximumBatchTemplates = 16;
struct BatchSlot final {
  std::size_t occurrence; ParticleInstanceBatch* batch; std::size_t instance; const struct BirthTemplate* source;
};
struct OutputScratch final {
  std::vector<AffineTransform> positions;
  std::vector<std::uint32_t> identities, members;
  std::vector<EffectorOccurrence> occurrences;
  std::vector<BatchSlot> slots;
  std::vector<Rect> slot_bounds;
  template<class T> static void fit(std::vector<T>& values, std::size_t count) {
    if (values.capacity() > 4 * count + 4096) std::vector<T>{}.swap(values); // release after a large population
    values.resize(count);
  }
};
// A camera-facing spatial batch is depth-sorted on its own. Other 3D content on
// the board, or a depth-of-field camera, needs the general per-card pipeline.
bool spatial_batch_allowed(const Document& document, const ArtboardIntent& board, const Uuid& system) {
  std::string error;
  const auto camera = output_camera_view(document, board, &error);
  if (!camera || camera->lens.depth_of_field) return false;
  std::vector<Uuid> pending(board.children.begin(), board.children.end());
  while (!pending.empty()) {
    const auto node = pending.back(); pending.pop_back();
    if (node == system || camera_of(document, node)) continue; // own sources are consumed; cameras are not drawn
    if (const auto* generate = document.find_generate_modifier(node);
        generate && generate->kind == GenerateModifierKind::particle_system && generate->enabled &&
        generate->particles.dimension == ParticleDimension::spatial) return false;
    if (const auto* object = document.object_of(node); object && object->transform.spatial.enabled) return false;
    if (const auto* children = document.children_of(node)) pending.insert(pending.end(), children->begin(), children->end());
  }
  return true;
}
struct InstanceFrame final {
  const Uuid* owner{};
  const Uuid* prototype_source{};
  const Uuid* board{};
  const TransformIntent* board_transform{};
  std::uint32_t member_count{};
  bool visible{true};
};
// The single construction of a published particle member, shared by the direct
// output path and batch expansion so both publish identical items.
DrawItem make_instance(const DrawItem& source_item, const InstanceFrame& frame, AffineTransform placement,
    std::shared_ptr<const ParticlePaint> paint, std::uint32_t instance, std::uint32_t member,
    std::shared_ptr<const ParticleSpatialPose> pose, std::string_view identity) {
  auto item = source_item;
  item.owner = *frame.owner; item.source = source_item.source.text().empty() ? *frame.prototype_source : source_item.source;
  item.artboard_owner = *frame.board; item.artboard_transform = *frame.board_transform;
  item.world_matrix = compose(placement,source_item.world_matrix);
  item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
  item.generated_instance = item.particle_instance = true;
  item.particle_paint = std::move(paint);
  if (item.particle_paint) item.halftone_mark = false; // The atlas batch stores untinted paint.
  item.instance_index = instance; item.member_index = member; item.member_count = frame.member_count;
  item.paint_visible = frame.visible && source_item.paint_visible;
  item.spatial_card.reset(); item.particle_pose = std::move(pose);
  item.clone_occurrences.clear(); item.instance_show_index = false;
  item.transformed_bounds = transformed_bounds(item.local_bounds,item.world_matrix);
  move_paint(item,placement,identity);
  update_appearance_visual_bounds(item);
  return item;
}
// Batched members render from one stamp of the template: only normal-blend solid
// paint without isolation, clips or effects composes identically per instance.
bool batchable_template_item(const DrawItem& item) {
  const auto normal = [](const auto& entry) { return entry.blend_mode == BlendMode::normal; };
  return item.path && item.composite_scopes.empty() && !item.local_clip && !item.local_clip_path &&
      std::ranges::all_of(item.appearance_program.view(), normal) &&
      std::ranges::all_of(item.appearance_layers.view(), normal) &&
      std::ranges::all_of(item.style_program.view(), [&](const auto& style) {
        return style.effects.empty() && std::ranges::all_of(style.entries.view(), normal);
      });
}
std::size_t instance_bytes(const DrawItem& item) {
  std::size_t bytes = 2*sizeof(DrawItem) + sizeof(ParticleSpatialPose) + 256;
  bytes += item.composite_scopes.size()*(sizeof(ObjectCompositeScope)+256);
  bytes += item.modifiers.size()*sizeof(Uuid) + item.modifier_mappings.size()*sizeof(ModifierMapping);
  for (const auto& mapping : item.modifier_mappings) if (mapping.attachment_points)
    bytes += sizeof(*mapping.attachment_points) + mapping.attachment_points->capacity()*sizeof(AttachmentPoint);
  bytes += item.instance_selections.size()*sizeof(SelectionSetRef);
  return bytes;
}
std::size_t paint_bytes(const DrawItem& item) {
  std::size_t bytes = item.style_program.size()*sizeof(EvaluatedStyleProgram);
  bytes += item.appearance_program.size()*sizeof(EvaluatedAppearanceEntry);
  bytes += item.appearance_layers.size()*sizeof(EvaluatedAppearanceLayer);
  for (const auto& style : item.style_program)
    bytes += style.entries.size()*sizeof(EvaluatedAppearanceEntry) + style.effects.size()*sizeof(EvaluatedEffect);
  return bytes;
}
} // namespace

Color particle_paint_color(const DrawItem& item, Color base) {
  return item.particle_paint ? particle_paint_color(*item.particle_paint, base) : base;
}

Color particle_paint_color(const ParticlePaint& paint, Color base) {
  PointCloudPoint point;
  point.color = paint.color; point.hue = paint.hue;
  point.saturation = paint.saturation; point.lightness = paint.lightness;
  return point_display_color(base,point);
}

void materialize_particle_paint(DrawItem& item) {
  if (!item.particle_paint) return;
  const auto paint = *item.particle_paint;
  EffectorOccurrence appearance;
  appearance.opacity = paint.opacity; appearance.color = paint.color;
  appearance.hue = paint.hue; appearance.saturation = paint.saturation; appearance.lightness = paint.lightness;
  apply_effector_appearance(item,appearance);
  item.particle_paint.reset();
}

std::shared_ptr<const std::vector<DrawItem>> particle_circle_items(
    const Document& document, const Uuid& owner, double radius) {
  return circle_template(document,owner,radius);
}

ParticleDrawOutput particle_draw_items(const Document& document,
    const GenerateModifierIntent& system, const ParticleFrame& frame,
    const Uuid& owner, bool visible, const GraphParticleRecipe* recipe, bool batch_instances) {
  ParticleDrawOutput result;
  if (!system.enabled) return result;
  try {
    const auto* board = document.find_artboard(frame.artboard);
    if (!board || !std::isfinite(frame.units_per_meter) || frame.units_per_meter <= 0 ||
        !std::isfinite(frame.time))
      throw std::runtime_error("Particle output has an invalid artboard, clock or metric scale");
    const auto board_matrix = affine_from(board->transform);
    const auto board_inverse = inverse(board_matrix);
    if (!board_inverse) throw std::runtime_error("Particle output artboard transform is singular");
    const auto charge = [&](std::size_t bytes) {
      if (bytes > kParticleRenderBudget - result.retained_bytes)
        throw std::runtime_error("Particle output exceeded its complete 1 GiB render-instance budget");
      result.retained_bytes += bytes;
    };
    const auto& settings = recipe ? recipe->settings : system.particles;
    std::vector<Particle> render_particles;
    std::span<const Particle> particles = frame.particles;
    if (recipe && recipe->appearance) {
      charge(frame.particles.size()*sizeof(Particle));
      render_particles = frame.particles;
      for (auto& particle : render_particles) recipe->appearance(particle,frame.time);
      particles = render_particles;
    }
    charge(frame.particles.size()*(sizeof(AffineTransform)+2*sizeof(std::uint32_t)+sizeof(EffectorOccurrence)));
    thread_local OutputScratch scratch;
    auto& positions = scratch.positions;
    // Lanes must use these references: naming the thread_local inside a task
    // would resolve to that worker's own empty scratch.
    auto& identities = scratch.identities; auto& members = scratch.members;
    auto& direct_occurrences = scratch.occurrences;
    OutputScratch::fit(positions, particles.size());
    OutputScratch::fit(identities, particles.size()); OutputScratch::fit(members, particles.size());
    OutputScratch::fit(direct_occurrences, particles.size());
    particle_ranges(particles.size(),[&](std::size_t begin,std::size_t end) {
      for (auto index = begin; index < end; ++index) {
        const auto& particle = particles[index];
        const auto prefix = particle.id.origin ? particle.id.origin->render_prefix : 2166136261u;
        const double x = frame.origin.x+particle.position.x*frame.units_per_meter;
        const double y = frame.origin.y+particle.position.y*frame.units_per_meter;
        positions[index] = {1,0,0,1,x,y};
        identities[index] = random_identity(prefix,particle.id.ordinal);
        members[index] = static_cast<std::uint32_t>(std::min<std::uint64_t>(particle.id.ordinal,std::numeric_limits<std::uint32_t>::max()));
        direct_occurrences[index] = {static_cast<std::uint32_t>(index), 0, positions[index], particle.opacity,
            particle.hue, particle.saturation, particle.lightness, PointCloudPoint{}.value, particle.color};
      }
    });
    const auto member_count = static_cast<std::uint32_t>(std::max(1.0,settings.count_limit));
    const std::span<const EffectorOccurrence> occurrences = direct_occurrences;
    const auto* rigid_body = document.physics.rigid_body(system.id);
    const bool align_velocity = frame.dimension == ParticleDimension::planar &&
        settings.orientation == ParticleOrientation::velocity && !(rigid_body && rigid_body->enabled);
    std::unordered_map<StyleKey,std::shared_ptr<const std::vector<DrawItem>>,StyleHash> styles;
    std::unordered_map<const ParticlePrototype*,BirthTemplate> templates;
    const auto* object = document.object_of(system.id);
    const bool spatial_batch = frame.dimension == ParticleDimension::spatial &&
        settings.orientation != ParticleOrientation::world && batch_instances &&
        spatial_batch_allowed(document, *board, system.id);
    const bool batching = batch_instances && (frame.dimension == ParticleDimension::planar || spatial_batch) &&
        !(object && object->enabled && object->geometry_output == GeometryOutput::points_only);
    InstanceFrame instance_frame{&owner, nullptr, &board->id, &board->transform,
        member_count, visible};
    // Consecutive instances of one solid template share a batch, preserving painter order.
    std::shared_ptr<ParticleInstanceBatch> open;
    std::vector<const BirthTemplate*> open_templates;
    // Batched members are planned serially (order, runs, templates) and filled in
    // parallel afterwards; each published batch item receives its bounds then.
    auto& slots = scratch.slots; slots.clear();
    std::vector<std::pair<std::size_t, ParticleInstanceBatch*>> published;
    const auto flush = [&] {
      if (!open) return;
      published.emplace_back(result.items.size(), open.get());
      DrawItem item;
      const auto& first = open->templates.front();
      item.owner = owner; item.source = first.artwork->front().source.text().empty()
          ? first.prototype_source : first.artwork->front().source;
      item.artboard_owner = board->id; item.artboard_transform = board->transform;
      item.generated_instance = item.particle_instance = true;
      item.paint_visible = visible; item.member_count = member_count;
      item.particle_batch = std::move(open);
      result.items.push_back(std::move(item));
      open_templates.clear();
    };
    // Avoid repeatedly moving the large DrawItems while growing a particle batch.
    if (!batching) result.items.reserve(std::min(occurrences.size(),
        (kParticleRenderBudget-result.retained_bytes)/(2*sizeof(DrawItem))));
    // Consecutive particles usually share a prototype: skip the map probe and
    // its temporary shared_ptr copy for them.
    const ParticlePrototype* last_prototype{};
    decltype(templates)::iterator last_source{};
    std::size_t last_template{};
    slots.reserve(occurrences.size());
    for (std::size_t ordinal = 0; ordinal < occurrences.size(); ++ordinal) {
      const auto& occurrence = occurrences[ordinal];
      const auto index = occurrence.occurrence_index;
      const auto& particle = particles[index];
      if (!alive(particle,frame.time)) continue; // Birth/age use the simulation clock, not scene start offset.
      if (!particle.prototype) throw std::runtime_error("Particle birth template is unavailable");
      if (!std::isfinite(particle.scale) || !std::isfinite(particle.rotation))
        throw std::runtime_error("Particle output has a non-finite solved pose");
      if (particle.scale == 0) continue;
      auto source = last_source;
      bool inserted{};
      if (particle.prototype.get() != last_prototype) {
        std::tie(source, inserted) = templates.try_emplace(particle.prototype.get(),BirthTemplate{particle.prototype->items});
        last_prototype = particle.prototype.get(); last_source = source; last_template = std::numeric_limits<std::size_t>::max();
      }
      if (inserted) {
        charge(particle.prototype->retained_bytes);
        if (!source->second.items || source->second.items->empty()) source->second.items = particle_circle_items(document,system.id,particle.prototype->circle_radius);
        source->second.shared_solid = std::ranges::all_of(*source->second.items,shared_solid_paint);
        source->second.batchable = batching && source->second.shared_solid &&
            std::ranges::all_of(*source->second.items,batchable_template_item);
        if (source->second.batchable) {
          // Template-frame visual bounds; each instance maps them by its placement.
          instance_frame.prototype_source = &particle.prototype->source;
          for (const auto& item : *source->second.items) {
            const auto probe = make_instance(item,instance_frame,{},nullptr,0,0,nullptr,{});
            if (probe.visual_bounds.empty()) continue;
            source->second.visual_bounds = source->second.has_bounds
                ? united(source->second.visual_bounds,probe.visual_bounds) : probe.visual_bounds;
            source->second.has_bounds = true;
          }
        }
      }
      if (source->second.batchable) {
        if (!open) {
          open = std::make_shared<ParticleInstanceBatch>();
          open->artboard = board->id; open->artboard_transform = board->transform;
          open->member_count = member_count;
          charge(sizeof(ParticleInstanceBatch)+sizeof(DrawItem));
        }
        // Mixed prototypes share the run; each instance names its template.
        auto found = last_template < open_templates.size() && open_templates[last_template] == &source->second
            ? open_templates.begin() + static_cast<std::ptrdiff_t>(last_template)
            : std::ranges::find(open_templates, &source->second);
        if (found == open_templates.end()) {
          if (open_templates.size() >= kMaximumBatchTemplates) {
            flush();
            open = std::make_shared<ParticleInstanceBatch>();
            open->artboard = board->id; open->artboard_transform = board->transform;
            open->member_count = member_count;
            charge(sizeof(ParticleInstanceBatch)+sizeof(DrawItem));
          }
          open->templates.push_back({source->second.items, particle.prototype->source, source->second.visual_bounds});
          open_templates.push_back(&source->second);
          found = std::prev(open_templates.end());
        }
        last_template = static_cast<std::size_t>(found - open_templates.begin());
        open->instances.emplace_back().template_index = static_cast<std::uint32_t>(last_template);
        slots.push_back({ordinal, open.get(), open->instances.size()-1, &source->second});
        continue;
      }
      auto appearance = occurrence;
      appearance.opacity = std::clamp(appearance.opacity*(particle.mapped_opacity?1:settings.opacity),0.0,1.0);
      if (!particle.mapped_color) appearance.color = modulate_color(appearance.color,settings.color);
      const StyleKey key{particle.prototype.get(),appearance.opacity,appearance.hue,appearance.saturation,appearance.lightness,appearance.color};
      auto artwork = source->second.items;
      const bool tinted = key.opacity != 1 || key.hue != 0 || key.saturation != 0 || key.lightness != 0 || key.color != Color{255,255,255,255};
      double angle = particle.rotation;
      if (align_velocity && std::hypot(particle.velocity.x,particle.velocity.y)>1e-12)
        angle += std::atan2(particle.velocity.y,particle.velocity.x);
      const double c = std::cos(angle)*particle.scale, s = std::sin(angle)*particle.scale;
      const auto placement = compose(board_matrix,AffineTransform{c,s,-s,c,positions[index].tx,positions[index].ty});
      flush();
      std::shared_ptr<const ParticlePaint> paint;
      if (tinted) {
        if (source->second.shared_solid) {
          charge(sizeof(ParticlePaint)+32);
          paint = std::make_shared<const ParticlePaint>(ParticlePaint{key.opacity,key.hue,key.saturation,key.lightness,key.color});
        } else {
          auto [style, fresh] = styles.try_emplace(key,artwork);
          if (fresh) {
            for (const auto& item : *artwork) charge(instance_bytes(item)+paint_bytes(item));
            auto batch = std::make_shared<std::vector<DrawItem>>(*artwork);
            for (auto& item : *batch) apply_effector_appearance(item,appearance);
            style->second = std::move(batch);
          }
          artwork = style->second;
        }
      }
      std::shared_ptr<const ParticleSpatialPose> pose;
      if (frame.dimension == ParticleDimension::spatial) {
        const auto undo = inverse(placement);
        if (!undo) throw std::runtime_error("Particle instance pose is singular");
        pose = std::make_shared<const ParticleSpatialPose>(ParticleSpatialPose{
            {positions[index].tx,positions[index].ty,particle.position.z*frame.units_per_meter},
            particle.velocity,*undo,particle.scale,particle.rotation,settings.orientation});
      }
      // Only isolated prototype scopes need a per-particle identity string.
      std::string identity;
      if (std::ranges::any_of(*artwork, [](const auto& item) { return !item.composite_scopes.empty(); }))
        identity = particle.id.system().text()+'/'+particle.id.stream().text()+'/'+std::to_string(particle.id.ordinal);
      instance_frame.prototype_source = &particle.prototype->source;
      for (const auto& source_item : *artwork) {
        charge(instance_bytes(source_item));
        auto item = make_instance(source_item,instance_frame,placement,paint,identities[index],members[index],pose,identity);
        if (item.appearance_program.data()!=source_item.appearance_program.data() ||
            item.appearance_layers.data()!=source_item.appearance_layers.data() ||
            item.style_program.data()!=source_item.style_program.data()) charge(paint_bytes(item));
        result.items.push_back(std::move(item));
      }
    }
    flush();
    charge(slots.size()*sizeof(ParticleInstance));
    auto& slot_bounds = scratch.slot_bounds; OutputScratch::fit(slot_bounds, slots.size());
    const auto member_paint = [&](const EffectorOccurrence& occurrence, const Particle& particle) {
      auto appearance = occurrence;
      appearance.opacity = std::clamp(appearance.opacity*(particle.mapped_opacity?1:settings.opacity),0.0,1.0);
      if (!particle.mapped_color) appearance.color = modulate_color(appearance.color,settings.color);
      return ParticlePaint{appearance.opacity,appearance.hue,appearance.saturation,appearance.lightness,appearance.color};
    };
    if (spatial_batch) for (auto& published_batch : published)
      published_batch.second->poses.resize(published_batch.second->instances.size());
    particle_ranges(slots.size(),[&](std::size_t begin,std::size_t end) {
      for (auto at = begin; at < end; ++at) {
        const auto& slot = slots[at];
        const auto& occurrence = occurrences[slot.occurrence];
        const auto index = occurrence.occurrence_index;
        const auto& particle = particles[index];
        const auto paint = member_paint(occurrence,particle);
        double angle = particle.rotation;
        if (align_velocity && std::hypot(particle.velocity.x,particle.velocity.y)>1e-12)
          angle += std::atan2(particle.velocity.y,particle.velocity.x);
        const double c = std::cos(angle)*particle.scale, s = std::sin(angle)*particle.scale;
        auto& instance = slot.batch->instances[slot.instance];
        instance.placement = compose(board_matrix,AffineTransform{c,s,-s,c,positions[index].tx,positions[index].ty});
        instance.instance_index = identities[index]; instance.member_index = members[index];
        if (paint.opacity != 1 || paint.hue != 0 || paint.saturation != 0 || paint.lightness != 0 ||
            paint.color != Color{255,255,255,255}) instance.paint = paint;
        if (slot.source->has_bounds) slot_bounds[at] = transformed_bounds(slot.source->visual_bounds,instance.placement);
        if (spatial_batch) {
          const auto undo = inverse(instance.placement);
          if (!undo) throw std::runtime_error("Particle instance pose is singular");
          slot.batch->poses[slot.instance] = {{positions[index].tx,positions[index].ty,particle.position.z*frame.units_per_meter},
              particle.velocity,*undo,particle.scale,particle.rotation,settings.orientation};
        }
      }
    });
    for (std::size_t at = 0, item = 0; item < published.size(); ++item) {
      auto& output = result.items[published[item].first];
      std::optional<Rect> bounds;
      for (; at < slots.size() && slots[at].batch == published[item].second; ++at)
        if (slots[at].source->has_bounds) bounds = bounds ? united(*bounds,slot_bounds[at]) : slot_bounds[at];
      output.local_bounds = output.transformed_bounds = output.visual_bounds = bounds.value_or(Rect{});
    }
  } catch (const std::exception& error) {
    result.items = std::vector<DrawItem>{}; result.retained_bytes = 0; result.complete = false; result.warning = error.what();
  }
  return result;
}
DrawItem particle_instance_item(const DrawItem& batch, const ParticleInstance& instance,
                                const DrawItem& template_item) {
  const auto& data = *batch.particle_batch;
  const InstanceFrame frame{&batch.owner, &data.templates[instance.template_index].prototype_source,
      &data.artboard, &data.artboard_transform,
      data.member_count, batch.paint_visible};
  auto item = make_instance(template_item, frame, instance.placement,
      instance.paint ? std::make_shared<const ParticlePaint>(*instance.paint) : nullptr,
      instance.instance_index, instance.member_index, nullptr, {});
  // Ancestors annotate the batch item exactly as they would each member.
  item.stale = item.stale || batch.stale;
  item.composite_scopes.insert(item.composite_scopes.end(), batch.composite_scopes.begin(), batch.composite_scopes.end());
  for (const auto& selection : batch.instance_selections)
    if (std::ranges::find(item.instance_selections, selection) == item.instance_selections.end())
      item.instance_selections.push_back(selection);
  item.modifiers.insert(item.modifiers.end(), batch.modifiers.begin(), batch.modifiers.end());
  item.modifier_mappings.insert(item.modifier_mappings.end(), batch.modifier_mappings.begin(), batch.modifier_mappings.end());
  return item;
}

void append_particle_instances(const DrawItem& batch, std::vector<DrawItem>& output) {
  if (!batch.particle_batch) return;
  // Projected batches publish the members of their unprojected source.
  auto source = batch;
  if (batch.particle_batch->source) source.particle_batch = batch.particle_batch->source;
  const auto& data = *source.particle_batch;
  output.reserve(output.size() + data.instances.size());
  for (std::size_t index = 0; index < data.instances.size(); ++index) {
    const auto pose = index < data.poses.size()
        ? std::make_shared<const ParticleSpatialPose>(data.poses[index]) : nullptr;
    for (const auto& template_item : *data.templates[data.instances[index].template_index].artwork) {
      auto member = particle_instance_item(source, data.instances[index], template_item);
      member.particle_pose = pose;
      output.push_back(std::move(member));
    }
  }
}

bool expand_particle_batches(std::vector<DrawItem>& items) {
  if (std::ranges::none_of(items, [](const auto& item) { return static_cast<bool>(item.particle_batch); })) return false;
  std::vector<DrawItem> expanded;
  for (auto& item : items) {
    if (item.particle_batch) append_particle_instances(item, expanded);
    else expanded.push_back(std::move(item));
  }
  items = std::move(expanded);
  return true;
}
} // namespace vecto::core
