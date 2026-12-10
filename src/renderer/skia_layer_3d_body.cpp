#include "skia_layer_3d_body.hpp"
#include "skia_layer_3d_sources.hpp"
#include "skia_scope_draw.hpp"
#include "skia_scene_draw.hpp"
#include "skia_render_caches.hpp"
#include "particles_3d_draw.hpp"
#include "particles_3d_solid_casters.hpp"
#include "solid/render/solid_frame_input.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "skia_working_color.hpp"
#include "solid/render/host_artwork.hpp"
#include "solid/render/color.hpp"
#include "solid/render/artwork_raster.hpp"
#include "solid/render/external_artwork.hpp"
#include "solid/render/interaction_quality.hpp"
#include "include/core/SkSurface.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkBlender.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <bit>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace vecto::renderer {
namespace {
void draw_snapshot(SkCanvas& canvas,const sk_sp<SkImage>& image,core::Rect world) {
  SkAutoCanvasRestore restore(&canvas,true);
  canvas.translate(float(world.x),float(world.y));
  canvas.scale(float(world.width/image->width()),float(world.height/image->height()));
  SkPaint paint;paint.setShader(image->makeRawShader(SkSamplingOptions(SkFilterMode::kNearest)));
  canvas.drawRect(SkRect::MakeIWH(image->width(),image->height()),paint);
}

// The frames of 3D Particle Systems as a body's camera sees them, kept in the body's render
// caches. The particle draw recognises a repeated request by its frame object. Every build of
// a body is a new builder, so a copy made per builder made each refinement round a new
// request: the round found the image its predecessor had started, then rendered it again, and
// a body whose draws never wait for the GPU (the playback cache fill) settled only by chance.
struct BodyParticleFrames final {
  struct Entry final {
    std::weak_ptr<const core::Particle3DFrame> source;
    std::shared_ptr<const core::Particle3DFrame> frame;
  };
  std::vector<Entry> entries;
};

bool same_camera(const core::CameraView& a,const core::CameraView& b) {
  return a.lens==b.lens && a.world_to_view==b.world_to_view && a.width==b.width && a.height==b.height &&
      a.clip_depth==b.clip_depth;
}

}

std::shared_ptr<const core::Particle3DFrame> body_particle_frame(RenderCaches& caches,
    const std::shared_ptr<const core::Particle3DFrame>& source,const core::CameraView& camera,bool traced) {
  auto& entries=caches.get<BodyParticleFrames>().entries;
  std::erase_if(entries,[](const BodyParticleFrames::Entry& entry) {
    return entry.source.expired();
  });
  const auto found=std::ranges::find_if(entries,[&](const BodyParticleFrames::Entry& entry) {
    return entry.source.lock()==source;
  });
  // The path tracer renders Object particles: the body's particle image leaves them out.
  const bool objects_traced=traced && std::ranges::any_of(source->looks,core::particle_3d_object_look);
  if (found!=entries.end() && same_camera(found->frame->camera,camera) &&
      found->frame->objects_traced==objects_traced) {
    return found->frame;
  }
  auto copy=std::make_shared<core::Particle3DFrame>(*source);
  copy->camera=camera;
  copy->objects_traced=objects_traced;
  // A body has one camera at a time: a moved camera replaces the copy of the old one.
  if (found!=entries.end()) {
    found->frame=copy;
  } else {
    entries.push_back({source,copy});
  }
  return copy;
}

void replace_region_prefix(SkSurface& surface,const sk_sp<SkImage>& image) {
  const auto previews=[&](unsigned divisor) {
    return std::pair{unsigned(image->width()),unsigned(image->height())}==
        solid::preview_dimensions(unsigned(surface.width()),unsigned(surface.height()),divisor);
  };
  if (!image || !(previews(1) || previews(2) || previews(4)))
    throw std::runtime_error("3D region replacement does not match its accumulator");
  auto& canvas=*surface.getCanvas();SkAutoCanvasRestore restore(&canvas,true);canvas.resetMatrix();
  // An interactive coarse frame spans the whole film extent at a fraction of its pixels.
  const bool exact=image->width()==surface.width() && image->height()==surface.height();
  canvas.scale(float(surface.width())/float(image->width()),float(surface.height())/float(image->height()));
  SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(image->makeRawShader(SkSamplingOptions(exact ? SkFilterMode::kNearest : SkFilterMode::kLinear)));
  canvas.drawRect(SkRect::MakeIWH(image->width(),image->height()),paint);
}
struct Layer3DBodyBuilder::Impl final {
  std::shared_ptr<const Layer3DSourceSet> sources;
  core::Layer3DScope layer;
  std::shared_ptr<const solid::PrimaryCompositionProgram> program;
  struct Accumulator final {
    std::size_t scope;sk_sp<SkSurface> surface;bool isolated;
    std::shared_ptr<solid::RenderBudget::Reservation> reservation;
  };
  std::shared_ptr<solid::RenderBudget> budget;
  std::vector<Accumulator> stack;
  core::Rect world;
  solid::FilmMapping mapping;
  std::uint64_t generation{},retirement{},session{};
  std::uint64_t film_epoch{};
  std::vector<PreparedLayer3DBody> children;
  std::vector<solid::LayerBodyDependency> dependencies;
  std::size_t command{};
  std::optional<solid::PrimaryRegionInput> pending;
  std::size_t pending_region{};  // The pending region's index in `layer.regions`.
  Layer3DPrefixExport export_prefix;
  bool raster_receivers{};
  Layer3DRegionMode mode{Layer3DRegionMode::traced_replacement};
  std::optional<core::CameraView> particle_camera;
  // 3D Particle Systems beside the pending raster region merge with its surfaces by depth
  // (particles-3d-gltf.md 4.1); the first `leading_particles` preceded it in paint order.
  // Each keeps the pass-through paint scope wrapping its system (kLayer3DNoIndex: none).
  struct RegionParticles final {std::shared_ptr<const core::Particle3DFrame> frame;std::size_t scope{core::kLayer3DNoIndex};};
  std::vector<RegionParticles> region_particles;
  std::size_t leading_particles{};
  // The layer's particle shadow pass (particles-3d.md 8.6), prepared before the first draw.
  std::shared_ptr<ParticleShadows> particle_shadows;
  bool particle_shadows_prepared{};
  // The layer's solids and glTF primitives, which shadow its lit particles (P3D-006 C).
  std::vector<solid::SolidFrameObject> solid_objects;
  // Catcher shadows applied to the accumulated artwork so far (accept_raster_region).
  std::vector<Layer3DCatcherShadow> catcher_shadows;
  // Darkens every distinct accumulator under the catcher, each once: the active scope
  // and the scopes it will composite into.
  void apply_catcher_shadow(const Layer3DCatcherShadow& shadow) {
    const SkSurface* previous=nullptr;
    for (const auto& accumulator:stack) {
      if (accumulator.surface.get()==previous) continue;
      previous=accumulator.surface.get();
      draw_layer_3d_catcher_shadow(*accumulator.surface->getCanvas(),shadow,true);
    }
    catcher_shadows.push_back(shadow);
  }
  bool final_quality() const {return sources->index->scene.quality==core::EvaluationQuality::final;}
  void prepare_particle_shadows_once() {
    if (particle_shadows_prepared) return;
    particle_shadows_prepared=true;
    std::vector<std::shared_ptr<const core::Particle3DFrame>> frames;
    for (const auto& paint:layer.body_program)
      if (paint.operation==core::Layer3DPaintOperation::draw_particles) frames.push_back(particle_frame(paint));
    // Shadow Catchers and meshes the layer's particle shadows may darken (particles-3d.md 8.6).
    const bool surfaces=std::ranges::any_of(layer.participants,[](const auto& participant){
      return participant.id.kind!=core::Layer3DParticipantKind::area_light;});
    // Solids shadow only systems reading the layer's shadows (lit, inside the layer's lights).
    std::shared_ptr<const ParticleSolidCasters> solids;
    if (std::ranges::any_of(frames,[](const auto& frame){return frame && frame->lit && frame->shadow_columns && !frame->lights.empty();}))
      solids=particle_solid_casters(solid_objects);
    particle_shadows=prepare_particle_shadows(frames,metrics,final_quality(),surfaces,solids);
  }
  // One frame per system and body: the shadow pass matches a system's staged simulation to its
  // draw by this frame object (particles-3d.md 8.6). The body's later builds get the same one
  // (body_particle_frame).
  mutable std::unordered_map<const core::Particle3DFrame*,std::shared_ptr<const core::Particle3DFrame>> sampled_frames;
  std::shared_ptr<const core::Particle3DFrame> particle_frame(const core::Layer3DPaintCommand& paint) const {
    if (!paint.particles || paint.particles->artboard!=layer.key.artboard)
      throw std::runtime_error("3D Layer particle command has no matching artboard frame");
    if (!particle_camera) return paint.particles;
    auto& sampled=sampled_frames[paint.particles.get()];
    if (!sampled) {
      sampled=body_particle_frame(*caches,paint.particles,*particle_camera,mode==Layer3DRegionMode::traced_replacement);
    }
    return sampled;
  }
  void draw_particles(const std::shared_ptr<const core::Particle3DFrame>& frame,const ParticleSurfaceDepth* surface=nullptr) {
    if (!draw_particles_3d(*stack.back().surface->getCanvas(),frame,metrics,final_quality(),surface,
        particle_shadows.get()))
      throw std::runtime_error("3D Layer particle GPU body could not be rendered");
  }
  // A deferred system is drawn later, outside its pass-through scope: restore that scope's clip.
  void draw_particles(const RegionParticles& particles,const ParticleSurfaceDepth* surface=nullptr) {
    auto& canvas=*stack.back().surface->getCanvas();SkAutoCanvasRestore restore(&canvas,true);
    if (particles.scope!=core::kLayer3DNoIndex)
      apply_paint_scope_clip(canvas,sources->index->scene.paint_scopes.at(particles.scope),metrics);
    draw_particles(particles.frame,surface);
  }
  bool isolated(std::size_t scope_index) const {
    const auto& scope=sources->index->scene.paint_scopes.at(scope_index);
    return scope.filter_layer || scope.opacity!=1 || scope.blend_mode!=core::BlendMode::pass_through;
  }
  // A system's unit in the body program: its bare draw command, or the command inside the paint
  // scope that wraps only it ([begin, end), and that scope; evaluation keeps either in its run).
  struct ParticleUnit final {std::size_t begin{},end{},scope{core::kLayer3DNoIndex};};
  std::optional<ParticleUnit> unit_at(std::size_t index) const {
    using Op=core::Layer3DPaintOperation;const auto& program_commands=layer.body_program;
    if (index>=program_commands.size()) return std::nullopt;
    if (program_commands[index].operation==Op::draw_particles) {
      if (index>0 && index+1<program_commands.size() && program_commands[index-1].operation==Op::enter_scope &&
          program_commands[index+1].operation==Op::leave_scope && program_commands[index+1].index==program_commands[index-1].index)
        return ParticleUnit{index-1,index+2,program_commands[index-1].index};
      return ParticleUnit{index,index+1};
    }
    if (program_commands[index].operation==Op::enter_scope && index+1<program_commands.size() &&
        program_commands[index+1].operation==Op::draw_particles) {
      const auto unit=unit_at(index+1);
      if (unit && unit->begin==index) return unit;
    }
    if (program_commands[index].operation==Op::leave_scope && index>0 &&
        program_commands[index-1].operation==Op::draw_particles) {
      const auto unit=unit_at(index-1);
      if (unit && unit->end==index+1) return unit;
    }
    return std::nullopt;
  }
  // A raster region with a nonlinear participant resolves against its accumulated prefix
  // (LayerParticipantResolve). Shadow catchers are not raster participants.
  bool receiver(std::size_t index) const {
    const auto& region=layer.regions.at(index);
    return raster_receivers && std::ranges::any_of(region.primary_participants,[&](auto participant_index){
      const auto& participant=program->participants.at(participant_index);
      if (participant.id.kind==core::Layer3DParticipantKind::catcher) return false;
      return participant.blend!=core::BlendMode::normal ||
          (participant.id.kind!=core::Layer3DParticipantKind::artwork && participant.opacity!=1);
    });
  }
  // A path-traced region's solids and glTF meshes (P3D-006 C): the particles beside it merge
  // with them by depth, rasterized from the particles' camera; null when it has none.
  mutable std::unordered_map<std::size_t,std::shared_ptr<const ParticleSolidCasters>> region_solids;
  std::shared_ptr<const ParticleSolidCasters> traced_solids(std::size_t region) const {
    const auto found=region_solids.find(region);
    if (found!=region_solids.end()) return found->second;
    const auto& members=layer.regions.at(region).primary_participants;
    std::vector<solid::SolidFrameObject> objects;
    for (const auto& object:solid_objects)
      if (std::ranges::find(members,std::size_t(object.participant))!=members.end()) objects.push_back(object);
    return region_solids[region]=particle_solid_casters(objects);
  }
  // A plain raster region returns its surface depth beside its colour; a traced region merges
  // through its solids.
  bool merges(std::size_t region) const {
    if (mode==Layer3DRegionMode::raster_foreground) return !receiver(region);
    return particle_camera && traced_solids(region)!=nullptr;
  }
  // The region a particle command at program `index` is drawn beside (evaluation keeps systems
  // next to their spatial run's region): its program index, and whether the systems lead it.
  std::optional<std::pair<std::size_t,bool>> particle_region(std::size_t index) const {
    using Op=core::Layer3DPaintOperation;const auto& program_commands=layer.body_program;
    const auto unit=unit_at(index);if (!unit) return std::nullopt;
    auto next=unit->end;while (const auto following=unit_at(next)) next=following->end;
    if (next<program_commands.size() && program_commands[next].operation==Op::replace_region) return std::pair{next,true};
    auto previous=unit->begin;while (previous>0) {const auto before=unit_at(previous-1);if (!before) break;previous=before->begin;}
    if (previous>0 && program_commands[previous-1].operation==Op::replace_region) return std::pair{previous-1,false};
    return std::nullopt;
  }
  // Whether the system at `index` merges with the region beside it; a system whose own scope
  // isolates (opacity, blend, FX) stays one flat boundary (particles-3d.md section 9).
  std::optional<RegionParticles> deferred(std::size_t index) const {
    const auto unit=unit_at(index);const auto member=particle_region(index);
    if (!unit || !member || !merges(layer.body_program[member->first].index)) return std::nullopt;
    // A system with nothing to draw this frame needs no surface depth (the extra Filament pass);
    // a Gaussian Splat capture always draws and merges with meshes per pixel (5.3).
    const auto& drawn=layer.body_program[index].particles;
    if (!drawn || (drawn->runs.empty() && !drawn->splats)) return std::nullopt;
    if (unit->scope!=core::kLayer3DNoIndex && isolated(layer.body_program[unit->begin].index)) return std::nullopt;
    return RegionParticles{particle_frame(layer.body_program[index]),
        unit->scope==core::kLayer3DNoIndex?core::kLayer3DNoIndex:layer.body_program[unit->begin].index};
  }
  void validate(const solid::PrimaryRegionInput& b) const {
    if (!pending) throw std::runtime_error("No pending 3D region");
    const auto& a=*pending;
    if (a.id!=b.id || a.generation!=b.generation || a.retirement!=b.retirement || a.session!=b.session ||
        a.program_revision!=b.program_revision || a.artwork_revision!=b.artwork_revision || a.prefix_revision!=b.prefix_revision ||
        a.key!=b.key || a.film_epoch!=b.film_epoch || a.dependencies!=b.dependencies || a.program!=b.program ||
        a.prefix!=b.prefix || a.receiver_backdrop!=b.receiver_backdrop || a.width!=b.width || a.height!=b.height || !(a.mapping==b.mapping))
      throw std::runtime_error("3D region completion belongs to an obsolete prefix");
  }
  Layer3DBodyStats stats;
  std::shared_ptr<RenderCaches> caches;
  SceneDrawMetrics metrics;
  void setup(SkSurface& surface) const {
    auto& canvas=*surface.getCanvas();canvas.clear(SK_ColorTRANSPARENT);
    canvas.scale(float(surface.width()/world.width),float(surface.height()/world.height));
    canvas.translate(float(-world.x),float(-world.y));
  }
  std::size_t bytes() const {return stack.front().surface->imageInfo().computeMinByteSize();}
  void draw_item(std::size_t index) {
    auto scene=layer_3d_source_scene(*sources,std::span<const std::size_t>(&index,1),false);
    scene.layers_3d.reset();scene.paint_scopes.clear();
    scene.full_redraw=false;scene.dirty_region.reset();scene.dirty_item_indices.clear();
    for (auto& item:scene.items) item.composite_scopes.clear();
    const core::CanvasProjection grid{1,{},1};
    SceneDrawOverrides overrides;overrides.artboard_color=core::Color{0,0,0,0};
    overrides.source_raster_layer=layer.key;
    auto& surface=*stack.back().surface;
    const auto drawn=draw_evaluated_scene(*surface.getCanvas(),scene,surface.width(),surface.height(),
        {},surface.width(),surface.height(),1,nullptr,nullptr,nullptr,false,&grid,&overrides);
    if (drawn.effect_surface_failures || drawn.image_surface_failures || drawn.material_mapping_fallbacks)
      throw std::runtime_error("3D Layer source appearance could not be rendered");
  }
  std::shared_ptr<const solid::CanvasTexture> prefix(SkSurface& surface) {
    auto image=surface.makeImageSnapshot();
    if (!image) throw std::runtime_error("3D Layer prefix snapshot failed");
    auto reservation=budget->reserve(solid::RenderAllocation::textures,
        solid::artwork_chain_texels(unsigned(image->width()),unsigned(image->height()))*sizeof(solid::Pixel));
    if (export_prefix) {
      auto texture=std::make_shared<solid::CanvasTexture>(*export_prefix(image,program->rendering_space));
      reservation->resize(texture->external->bytes);texture->reservation=std::move(reservation);return texture;
    }
    const auto began=std::chrono::steady_clock::now();
    const auto width=unsigned(image->width()),height=unsigned(image->height());
    const auto space=program->rendering_space;
    solid::HostArtworkLevels levels(width,height,space,true);
    const auto rows=std::min(height,std::max(1u,262144u/width));
    auto staging=budget->reserve(solid::RenderAllocation::staging,std::size_t(width)*rows*16);
    std::vector<std::array<float,4>> strip(std::size_t(width)*rows);
    for (unsigned y=0;y<height;y+=rows) {
      const auto count=std::min(rows,height-y);
      const auto info=SkImageInfo::Make(width,count,kRGBA_F32_SkColorType,kPremul_SkAlphaType);
      if (!surface.readPixels(SkPixmap(info,strip.data(),width*sizeof(strip.front())),0,y))
        throw std::runtime_error("CPU 3D Layer prefix readback failed");
      levels.rows(y,std::span<const std::array<float,4>>(strip.data(),std::size_t(width)*count));
    }
    auto texture=std::make_shared<solid::CanvasTexture>();texture->width=width;texture->height=height;
    texture->rendering_space=space;texture->pixels=std::move(levels).finish();
    reservation->resize(texture->pixels.capacity()*sizeof(solid::Pixel));texture->reservation=std::move(reservation);
    ++stats.readbacks;stats.readback_bytes+=std::size_t(width)*height*16;
    stats.readback_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-began).count();
    return texture;
  }
  std::shared_ptr<const solid::CanvasTexture> backdrop() {
    const auto* active=stack.back().surface.get();
    if (active==stack.front().surface.get()) return {};
    auto reservation=budget->reserve(solid::RenderAllocation::bodies,bytes());
    auto surface=stack.front().surface->makeSurface(stack.front().surface->imageInfo());
    if (!surface) throw std::runtime_error("3D receiver backdrop allocation failed");
    setup(*surface);
    const SkSurface* previous=nullptr;
    for (const auto& accumulator:stack) {
      if (accumulator.surface.get()==active) break;
      if (accumulator.surface.get()==previous) continue;
      previous=accumulator.surface.get();
      draw_snapshot(*surface->getCanvas(),accumulator.surface->makeImageSnapshot(),world);
    }
    return prefix(*surface);
  }

};
Layer3DBodyBuilder::Layer3DBodyBuilder(std::shared_ptr<const Layer3DSourceSet> sources,core::Layer3DScope layer,
    std::shared_ptr<const solid::PrimaryCompositionProgram> program,sk_sp<SkSurface> surface,core::Rect world,
    std::uint64_t generation,std::uint64_t retirement,std::uint64_t session,Layer3DPrefixExport exporter,
    std::optional<solid::FilmMapping> mapping, std::span<const PreparedLayer3DBody> children, std::uint64_t film_epoch,
    std::shared_ptr<solid::RenderBudget> budget,Layer3DRegionMode mode,std::optional<core::CameraView> particle_camera,bool raster_receivers,
    std::shared_ptr<RenderCaches> caches)
    : impl_(std::make_unique<Impl>()) {
  if (!sources || !surface || world.empty() || !program || program->layer!=layer.key)
    throw std::runtime_error("Invalid 3D Layer body request");
  auto& i=*impl_;i.sources=std::move(sources);i.layer=std::move(layer);i.program=std::move(program);i.world=world;
  i.generation=generation;i.retirement=retirement;i.session=session;i.export_prefix=std::move(exporter);
  i.mode=mode;i.particle_camera=std::move(particle_camera);i.raster_receivers=raster_receivers;
  i.caches=caches?std::move(caches):std::make_shared<RenderCaches>();
  if(raster_receivers && !i.export_prefix)throw std::runtime_error("Raster receiver composition requires GPU prefix export");
  i.mapping=mapping.value_or(solid::film_for_region(world));
  i.children.assign(children.begin(),children.end());i.film_epoch=film_epoch;
  i.budget=budget ? std::move(budget) : std::make_shared<solid::RenderBudget>();
  auto reservation=i.budget->reserve(solid::RenderAllocation::bodies,surface->imageInfo().computeMinByteSize());
  i.stack.push_back({core::kLayer3DNoIndex,std::move(surface),true,std::move(reservation)});
  i.stats.surface_bytes=i.stats.peak_surface_bytes=i.bytes();
  i.setup(*i.stack.front().surface);
}
Layer3DBodyBuilder::~Layer3DBodyBuilder()=default;
void Layer3DBodyBuilder::particle_solids(std::span<const solid::SolidFrameObject> objects) {
  if (impl_->particle_shadows_prepared) throw std::runtime_error("3D Layer solids arrive after the body began");
  impl_->solid_objects.assign(objects.begin(),objects.end());
}
std::optional<solid::PrimaryRegionInput> Layer3DBodyBuilder::advance() {
  auto& i=*impl_;if (i.pending) return i.pending;
  const RenderCacheScope cache(*i.caches,i.stack.back().surface->recordingContext());
  i.prepare_particle_shadows_once();
  using Op=core::Layer3DPaintOperation;
  while (i.command<i.layer.body_program.size()) {
    const auto command=i.layer.body_program[i.command++];
    if (command.operation==Op::enter_scope) {
      const auto& scope=i.sources->index->scene.paint_scopes.at(command.index);
      const bool isolated=scope.filter_layer || scope.opacity!=1 || scope.blend_mode!=core::BlendMode::pass_through;
      auto surface=i.stack.back().surface;
      auto reservation=i.stack.back().reservation;
      if (isolated) {
        reservation=i.budget->reserve(solid::RenderAllocation::bodies,i.bytes());
        surface=surface->makeSurface(surface->imageInfo());
        if (!surface) throw std::runtime_error("3D Layer scope surface allocation failed");
        i.setup(*surface);i.stats.surface_bytes+=i.bytes();
        i.stats.peak_surface_bytes=std::max(i.stats.peak_surface_bytes,i.stats.surface_bytes);
      } else {surface->getCanvas()->save();apply_paint_scope_clip(*surface->getCanvas(),scope,i.metrics);}
      i.stack.push_back({command.index,std::move(surface),isolated,std::move(reservation)});
    } else if (command.operation==Op::leave_scope) {
      if (i.stack.size()<2 || i.stack.back().scope!=command.index) throw std::runtime_error("Unbalanced 3D Layer scope program");
      auto closed=std::move(i.stack.back());i.stack.pop_back();
      if (closed.isolated) {
        const auto image=closed.surface->makeImageSnapshot();
        auto scope_scene=i.sources->index->raster_scene;
        scope_scene.paint_scopes.push_back(i.sources->index->scene.paint_scopes.at(command.index));
        scope_scene.paint_scopes.back().input_bounds=scope_scene.paint_scopes.back().visual_bounds=i.world;
        draw_paint_scope(*i.stack.back().surface->getCanvas(),scope_scene,0,i.metrics,nullptr,
            [&](SkCanvas& canvas) {draw_snapshot(canvas,image,i.world);});
        i.stats.surface_bytes-=i.bytes();
      } else closed.surface->getCanvas()->restore();
    } else if (command.operation==Op::draw_particles) {
      if (auto merged=i.deferred(i.command-1)) {
        // Leading systems wait for their region; trailing ones were drawn when it was accepted.
        if (i.particle_region(i.command-1)->second) i.region_particles.push_back(std::move(*merged));
        continue;
      }
      i.draw_particles(i.particle_frame(command));
    } else if (command.operation==Op::draw_item) i.draw_item(command.index);
    else if (command.operation==Op::replace_region) {
      const auto& region=i.layer.regions.at(command.index);
      if (region.receiver_prefix.accumulator_scope!=i.stack.back().scope || region.receiver_prefix.command_end!=i.command-1)
        throw std::runtime_error("3D region does not name the active prefix accumulator");
      solid::PrimaryRegionInput input;
      input.id=region.id;input.generation=i.generation;input.retirement=i.retirement;input.session=i.session;
      input.artwork_revision=i.layer.revisions.artwork;input.program_revision=i.layer.revisions.composition;
      input.prefix_revision=region.receiver_prefix.revision;input.program=i.program;
      const bool receiver=i.receiver(command.index);
      if (i.mode==Layer3DRegionMode::traced_replacement || receiver) input.prefix=i.prefix(*i.stack.back().surface);
      // Only the path tracer's catchers resolve against the backdrop beneath the prefix.
      if (i.mode==Layer3DRegionMode::traced_replacement) input.receiver_backdrop=i.backdrop();
      input.width=unsigned(i.stack.back().surface->width());input.height=unsigned(i.stack.back().surface->height());
      input.mapping=i.mapping;input.sample_target=unsigned(std::max(1.,i.layer.settings.samples));
      input.key=solid::primary_region_key(*i.program,command.index);input.film_epoch=i.film_epoch;
      input.dependencies={input.program_revision,input.artwork_revision,input.prefix_revision,i.dependencies};
      if (i.merges(command.index)) {
        i.leading_particles=i.region_particles.size();
        for (auto next=i.command;const auto unit=i.unit_at(next);next=unit->end) {
          const auto draw=unit->scope==core::kLayer3DNoIndex?unit->begin:unit->begin+1;
          if (auto merged=i.deferred(draw)) i.region_particles.push_back(std::move(*merged));
        }
      }
      i.pending_region=command.index;i.pending=std::move(input);return i.pending;
    } else if (command.operation==Op::draw_layer) {
      if (!i.sources->index->scene.layers_3d || command.index>=i.sources->index->scene.layers_3d->layers.size())
        throw std::runtime_error("Child 3D Layer reference is outside its publication");
      const auto& key=i.sources->index->scene.layers_3d->layers[command.index].key;
      const auto* child=Layer3DDrawProvider{i.children,0}.find(solid::LayerRenderKey{i.session,key});
      if (!child || child->state!=Layer3DBodyState::ready || !child->image)
        throw std::runtime_error("Child 3D Layer body is not ready");
      draw_layer_3d_body(*i.stack.back().surface->getCanvas(),*child);
      i.dependencies.push_back({{{child->session,child->key},child->generation,child->retirement},
          child->film_epoch,child->dependencies.program,child->presentation_revision});
    }
  }
  return {};
}
namespace {
// The surface depth's content identity: the layer's content revisions (hashes), the region and
// its film, and the camera. Equal across progressive refinements and playback revisits of equal
// content, so the split particle render and its playback cache are reused (particles-3d-gltf.md 4.1).
template<class Impl> std::uint64_t surface_identity(const Impl& i,const solid::PrimaryRegionInput& input) {
  std::uint64_t hash=1469598103934665603ULL;
  const auto mix=[&](std::uint64_t value){hash=(hash^value)*1099511628211ULL;};
  const auto& r=i.layer.revisions;
  for (const auto value:{r.membership,r.geometry,r.transport,r.artwork,r.composition,r.sampling,r.primary_routing})mix(value);
  mix(input.id.ordinal);mix(input.width);mix(input.height);
  for (const auto value:{input.mapping.xx,input.mapping.xy,input.mapping.x0,input.mapping.yx,input.mapping.yy,input.mapping.y0})
    mix(std::bit_cast<std::uint64_t>(value));
  if (i.particle_camera) for (const auto value:i.particle_camera->world_to_view.m) mix(std::bit_cast<std::uint64_t>(value));
  return hash|1;
}
}
void Layer3DBodyBuilder::accept_region(solid::PrimaryRegionResult result,sk_sp<SkImage> image) {
  auto& i=*impl_;
  if (i.mode!=Layer3DRegionMode::traced_replacement || !i.pending || !result.complete) throw std::runtime_error("Cannot adopt an incomplete 3D region");
  i.validate(result.input);
  const auto& a=*i.pending;
  if (!image) {
    if (result.pixels.size()!=std::size_t(a.width)*a.height) throw std::runtime_error("3D region has incomplete pixels");
    const SkPixmap pixels(SkImageInfo::Make(a.width,a.height,kRGBA_F32_SkColorType,kPremul_SkAlphaType),
        result.pixels.data(),a.width*sizeof(solid::Pixel));
    image=SkImages::RasterFromPixmapCopy(pixels);
  }
  replace_region_prefix(*i.stack.back().surface,image);
  if (!i.region_particles.empty()) {
    // Particles merging with the region's solids (P3D-006 C): their slab in front of the solids
    // over the traced result; the slab behind lies under opaque solids and is left out, so
    // particles do not show through transmissive solids.
    const RenderCacheScope cache(*i.caches,i.stack.back().surface->recordingContext());
    ParticleSurfaceDepth surface;
    surface.solids=i.traced_solids(i.pending_region);
    surface.identity=surface_identity(i,a);surface.size={int(a.width),int(a.height)};
    for (const auto& particles:i.region_particles) i.draw_particles(particles,&surface);
    i.region_particles.clear();i.leading_particles=0;
  }
  i.pending.reset();
}
sk_sp<SkImage> Layer3DBodyBuilder::raster_prefix_image() const {
  if(!impl_->pending)throw std::runtime_error("Raster prefix requested without a pending region");
  auto image=impl_->stack.back().surface->makeImageSnapshot();
  if(!image)throw std::runtime_error("Raster prefix snapshot unavailable");return image;
}
bool Layer3DBodyBuilder::pending_particle_depth() const {return impl_->pending && !impl_->region_particles.empty();}
void Layer3DBodyBuilder::accept_raster_region(const solid::PrimaryRegionInput& input,const sk_sp<SkImage>& image,bool signed_delta,
    std::span<const Layer3DCatcherShadow> shadows) {
  auto& i=*impl_;i.validate(input);
  // A depth image is twice as wide: the region, then its nearest surface depth (4.1).
  const bool depth=!i.region_particles.empty() && !signed_delta && image &&
      image->width()==int(2*input.width) && image->height()==int(input.height);
  if (i.mode!=Layer3DRegionMode::raster_foreground || !image ||
      (!depth && (image->width()!=int(input.width) || image->height()!=int(input.height))))
    throw std::runtime_error("Invalid 3D raster foreground");
  // Deferred systems draw here, outside advance(): give them its render caches and context.
  const RenderCacheScope cache(*i.caches,i.stack.back().surface->recordingContext());
  // A catcher of this region shadows the artwork painted before it, never what the region
  // itself draws in front of it.
  const auto& members=i.layer.regions.at(i.pending_region).primary_participants;
  for (const auto& shadow:shadows)
    if (std::ranges::find(members,std::size_t(shadow.participant))!=members.end()) i.apply_catcher_shadow(shadow);
  // Behind slabs (or, without depth, the systems painted before the region) go under it.
  ParticleSurfaceDepth surface{image,surface_identity(i,input),{int(input.width),0},{int(input.width),int(input.height)},true};
  for (std::size_t k=0;k<i.region_particles.size();++k)
    if (depth) i.draw_particles(i.region_particles[k],&surface);
    else if (k<i.leading_particles) i.draw_particles(i.region_particles[k]);
  {
    // Both images are untagged, premultiplied linear Rec.709. Rendering-space
    // conversion belongs to traced prefix export, not to this Skia composition.
    auto& canvas=*i.stack.back().surface->getCanvas();SkAutoCanvasRestore restore(&canvas,true);
    canvas.resetMatrix();SkPaint paint;paint.setBlendMode(SkBlendMode::kSrcOver);
    if(signed_delta) {
      // Delta includes alpha: Erase can subtract coverage. SkBlendMode::kPlus
      // clamps, so retain the signed F16 arithmetic until the complete result.
      static const auto effect=SkRuntimeEffect::MakeForBlender(SkString("half4 main(half4 s,half4 d){return s+d;}")).effect;
      if(!effect)throw std::runtime_error("Signed raster delta blender unavailable");
      paint.setBlender(SkRuntimeEffectBuilder(effect).makeBlender());
    }
    paint.setShader(image->makeRawShader(SkSamplingOptions(SkFilterMode::kNearest)));
    canvas.drawRect(SkRect::MakeIWH(int(input.width),int(input.height)),paint);
  }
  surface.behind=false;
  for (std::size_t k=0;k<i.region_particles.size();++k)
    if (depth) i.draw_particles(i.region_particles[k],&surface);
    else if (k>=i.leading_particles) i.draw_particles(i.region_particles[k]);
  i.region_particles.clear();i.leading_particles=0;
  i.pending.reset();
}
PreparedLayer3DBody Layer3DBodyBuilder::finish(bool host_pixels) {
  auto& i=*impl_;
  if (i.pending || i.command!=i.layer.body_program.size() || i.stack.size()!=1)
    throw std::runtime_error("3D Layer body still has pending regions or scopes");
  PreparedLayer3DBody result;
  result.key=i.layer.key;result.state=Layer3DBodyState::ready;result.generation=i.generation;result.retirement=i.retirement;
  result.presentation_revision=i.generation;result.world=i.world;result.image=i.stack.front().surface->makeImageSnapshot();
  result.session=i.session;result.film_epoch=i.film_epoch;result.mapping=i.mapping;
  result.reservation=i.stack.front().reservation;
  result.dependencies={i.layer.revisions.composition,i.layer.revisions.artwork,0,i.dependencies};
  result.catcher_shadows=i.catcher_shadows;
  if (!result.image) throw std::runtime_error("Completed 3D Layer body snapshot failed");
  if (host_pixels) {
    auto reservation=i.budget->reserve(solid::RenderAllocation::bodies,i.bytes());
    const auto began=std::chrono::steady_clock::now();
    const auto info=i.stack.front().surface->imageInfo();
    std::vector<std::byte> bytes(info.computeMinByteSize());
    const SkPixmap pixels(info,bytes.data(),info.minRowBytes());
    if (!i.stack.front().surface->readPixels(pixels,0,0)) throw std::runtime_error("CPU 3D Layer body readback failed");
    result.image=SkImages::RasterFromPixmapCopy(pixels);
    result.reservation=std::move(reservation);
    ++i.stats.readbacks;i.stats.readback_bytes+=bytes.size();
    i.stats.readback_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-began).count();
  }
  for (const auto& participant:i.layer.participants) {
    result.participants.push_back(participant.id);
    if ((participant.id.kind==core::Layer3DParticipantKind::solid || participant.id.kind==core::Layer3DParticipantKind::gltf_mesh)) result.represented_solids.push_back(participant.id.occurrence);
  }
  result.presentation_revision=result.image->uniqueID();
  return result;
}
Layer3DBodyStats Layer3DBodyBuilder::stats() const noexcept {return impl_->stats;}
bool Layer3DBodyBuilder::refine_pending() const noexcept {
  return impl_->metrics.paint_refine_pending || impl_->metrics.provisional_effect_stages!=0;
}
}
