#include "skia_datamosh_shaders.inc"
#include "skia_datamosh_cache.inc"
#include "skia_organic_flow.inc"
#include "skia_ink_bleed.inc"

ReactionDiffusionState reaction_diffusion_state(const DatamoshRaster& raster) {
  ReactionDiffusionState state;
  state.source = raster.source;
  state.state = raster.history;
  state.pigment = raster.pigment;
  state.bounds = raster.bounds;
  state.scale = raster.scale;
  state.steps = raster.steps;
  state.partial = raster.partial;
  return state;
}

// `inexact_input`: the live stage input holds a pending (held preview) video frame.
bool draw_datamosh_stage(SkSurface& destination,const core::EvaluatedEffect& effect,
    const sk_sp<SkImage>& input,bool inexact_input,core::Rect bounds,double scale,
    core::EvaluationQuality /*presentation tier: unused, see source_quality*/,SceneDrawMetrics& metrics) {
  const auto& recipe=effect.datamosh_source;
  if (!input || !recipe || !recipe->open) return false;
  const bool organic=effect.type==core::EffectType::organic_flow, ink=effect.type==core::EffectType::ink_bleed;
  // Grid simulations (Reaction Diffusion, Lenia) share the replay and their state type.
  const bool reaction=core::is_grid_simulation(effect.type);
  const bool lenia=effect.type==core::EffectType::lenia;
  const bool simulated=organic || ink || reaction;
  const auto motion_runtime=simulated ? nullptr : datamosh_motion_runtime();
  const auto feedback_runtime=simulated ? nullptr : datamosh_feedback_runtime();
  // Reaction Diffusion draws its own output from the simulated state.
  const auto output_runtime=reaction ? nullptr : organic ? organic_flow_output_runtime() :
      ink ? ink_bleed_output_runtime() : datamosh_output_runtime();
  if ((!simulated && (!motion_runtime || !feedback_runtime)) || (!reaction && !output_runtime)) return false;
  const auto backend=backend_identity(*destination.getCanvas());
  const double end=effect.temporal_frame, integral=recipe->start_frame+std::floor(end-recipe->start_frame);
  auto previous=datamosh_checkpoint(recipe,backend,integral);
  core::EvaluatedDatamoshSource::Sample sample;
  std::array<sk_sp<SkSurface>,2> sources,feedback;
  std::array<sk_sp<SkSurface>,2> organic_surfaces; std::size_t organic_cursor{};
  std::array<sk_sp<SkSurface>,9> ink_surfaces; // 4 window state targets, the baked paper, 4 stain targets.
  std::size_t stain_cursor{};
  ReactionDiffusionSurfaces reaction_surfaces;
  LeniaSurfaces lenia_surfaces;
  sk_sp<SkSurface> motion_surface,fine_motion_surface;
  std::size_t index{};
  std::size_t queued_bytes{};
  auto* direct=GrAsDirectContext(destination.recordingContext());
  const auto surface=[&](sk_sp<SkSurface>& target,int width,int height) {
    if (!target || target->width()!=width || target->height()!=height) {
      target=destination.makeSurface(working_surface_info(width,height));
      if (target) ++metrics.effect_surface_allocations;
    }
    return bool(target);
  };
  const auto paint_shader=[&](SkSurface& target,sk_sp<SkShader> shader) {
    if (!shader) return false;
    SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(std::move(shader));
    target.getCanvas()->drawPaint(paint); ++metrics.draw_calls; return true;
  };
  const auto render_step=[&](double time)->std::optional<DatamoshRaster> {
    // A cold seek can render hundreds of sources within one desktop frame.
    // Bound their in-flight allocations, not just the retained checkpoints.
    // Ordinary one-step playback keeps the presenter's normal submission path.
    if (queued_bytes>=kDatamoshHistoryBudget) {
      if (direct) {
        direct->flush();
        if (!direct->submit(GrSyncCpu::kYes) || direct->oomed()) return std::nullopt;
      }
      queued_bytes=0;
    }
    if (!sample) sample=recipe->open();
    if (!sample) return std::nullopt;
    auto step=sample(time); if (!step) return std::nullopt;
    const auto& capture=step->source.source;
    DatamoshRaster current; current.frame=time; current.bounds=capture.owner_bounds;
    if (reaction) {
      // Owner-local grid: the source is captured through the inverse owner transform.
      std::optional<ReactionDiffusionState> before;
      if (previous) before=reaction_diffusion_state(*previous);
      ReactionDiffusionState grid;
      if (!(lenia ? plan_lenia(*step,before ? &*before : nullptr,grid)
                  : plan_reaction_diffusion(*step,before ? &*before : nullptr,grid))) return std::nullopt;
      const auto to_grid=reaction_diffusion_capture_transform(*step,grid);
      if (!to_grid) return std::nullopt;
      const int width=std::max(1,int(std::lround(grid.bounds.width*grid.scale)));
      const int height=std::max(1,int(std::lround(grid.bounds.height*grid.scale)));
      auto& source=sources[index%2];
      ++index;
      if (!surface(source,width,height)) return std::nullopt;
      auto& canvas=*source->getCanvas();
      canvas.clear(SK_ColorTRANSPARENT);
      if (capture.item) {
        const PlaybackRenderSuspend history_capture;
        SkAutoCanvasRestore restore(&canvas,true);
        canvas.concat(sk_matrix(*to_grid));
        canvas.concat(sk_matrix(capture.to_owner));
        (void)draw_live_effect_item(canvas,*capture.item,recipe->source_quality,metrics,true);
      }
      grid.source=source->makeImageSnapshot();
      if (!grid.source) return std::nullopt;
      queued_bytes+=std::size_t(width)*std::size_t(height)*32U;
      const bool stepped=lenia
          ? step_lenia(destination,*step,grid,before ? &*before : nullptr,lenia_surfaces,
                datamosh_progressive_deadline,metrics)
          : step_reaction_diffusion(destination,*step,grid,before ? &*before : nullptr,reaction_surfaces,
                datamosh_progressive_deadline,metrics);
      if (!stepped) return std::nullopt;
      current.source=grid.source;
      current.history=grid.state;
      current.pigment=grid.pigment;
      current.bounds=grid.bounds;
      current.scale=grid.scale;
      current.steps=grid.steps;
      current.partial=grid.partial;
      return current;
    }
    core::Rect stain;
    if (ink) stain=ink_bleed_window(current,previous ? &*previous : nullptr,*step,*recipe);
    else {
      current.scale=datamosh_raster_scale(current.bounds,recipe->raster_scale);
      current.bounds=datamosh_aligned(current.bounds,current.scale);
    }
    const double left=std::round(current.bounds.x*current.scale),top=std::round(current.bounds.y*current.scale);
    const int width=int(std::lround(current.bounds.width*current.scale)),height=int(std::lround(current.bounds.height*current.scale));
    auto& source=sources[index%2]; auto& output=feedback[index%2]; ++index;
    if (!surface(source,width,height)) return std::nullopt;
    auto& canvas=*source->getCanvas(); canvas.clear(SK_ColorTRANSPARENT);
    if (capture.item) {
      const PlaybackRenderSuspend history_capture;
      SkAutoCanvasRestore restore(&canvas,true);
      canvas.scale(float(current.scale),float(current.scale));
      canvas.translate(float(-current.bounds.x),float(-current.bounds.y));
      canvas.concat(sk_matrix(capture.to_owner));
      // Simulation input is identical in every tier; see the evaluator's kDatamoshSimulationScale.
      (void)draw_live_effect_item(canvas,*capture.item,recipe->source_quality,metrics,true);
    }
    current.source=source->makeImageSnapshot(); if (!current.source) return std::nullopt;
    // Capturing allocates the source's own FX surfaces; an Ink Bleed window adds only clear pixels.
    const auto& own=capture.owner_bounds;
    queued_bytes+=ink ? std::size_t(std::max(1.,own.width*current.scale)*std::max(1.,own.height*current.scale)*32)
                      : std::size_t(width)*height*32U;
    if (organic) {
      if (!organic_flow_step(destination,*step,current,previous,recipe->fps,organic_surfaces,organic_cursor,queued_bytes,metrics)) return std::nullopt;
      return current;
    }
    if (ink) {
      if (!ink_bleed_step(destination,*step,current,stain,previous,recipe->fps,ink_surfaces,organic_cursor,stain_cursor,queued_bytes,metrics)) return std::nullopt;
      return current;
    }
    const auto& s=step->settings;
    if (!previous || !step->enabled || (step->parameter_maps.empty() &&
        (s.corruption==0 || s.persistence==0 || s.refresh_amount==1))) {
      current.history=current.source; return current;
    }
    const float block=float(s.block_size*current.scale);
    const SkV2 origin{float(left),float(top)};
    const SkV2 cell{float(std::floor(current.bounds.x/s.block_size)),float(std::floor(current.bounds.y/s.block_size))};
    const int columns=std::max(1,int(std::ceil((current.bounds.x+current.bounds.width)/s.block_size)-cell.x));
    const int rows=std::max(1,int(std::ceil((current.bounds.y+current.bounds.height)/s.block_size)-cell.y));
    if (!surface(motion_surface,columns,rows) || !surface(output,width,height)) return std::nullopt;
    auto fresh=datamosh_image_shader(current.source,current,current);
    SkRuntimeEffectBuilder motion(motion_runtime);
    motion.child("currentImage")=fresh;
    motion.child("previousImage")=datamosh_image_shader(previous->source,*previous,current);
    // Both block levels encode motion in the coarse range; subdivision refines within it.
    const float range=4*block;
    motion.child("parentMotion")=SkShaders::Color(SK_ColorBLACK);
    motion.uniform("block")=block; motion.uniform("range")=range; motion.uniform("parentBlock")=block;
    motion.uniform("refine")=0.F; motion.uniform("cellOrigin")=cell;
    motion.uniform("parentOrigin")=cell; motion.uniform("rasterOrigin")=origin;
    if (!paint_shader(*motion_surface,motion.makeShader())) return std::nullopt;
    auto motion_image=motion_surface->makeImageSnapshot(); if (!motion_image) return std::nullopt;
    const auto raw=[](const sk_sp<SkImage>& image) {
      return image->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions{});
    };
    auto fine_motion_image=motion_image;
    const double fine_size=s.block_size*.5;
    const SkV2 fine_cell{float(std::floor(current.bounds.x/fine_size)),float(std::floor(current.bounds.y/fine_size))};
    if (s.mixed_blocks>0) {
      const int fine_columns=std::max(1,int(std::ceil((current.bounds.x+current.bounds.width)/fine_size)-fine_cell.x));
      const int fine_rows=std::max(1,int(std::ceil((current.bounds.y+current.bounds.height)/fine_size)-fine_cell.y));
      if (!surface(fine_motion_surface,fine_columns,fine_rows)) return std::nullopt;
      motion.child("parentMotion")=raw(motion_image);
      motion.uniform("block")=block*.5F; motion.uniform("refine")=1.F; motion.uniform("cellOrigin")=fine_cell;
      if (!paint_shader(*fine_motion_surface,motion.makeShader())) return std::nullopt;
      fine_motion_image=fine_motion_surface->makeImageSnapshot(); if (!fine_motion_image) return std::nullopt;
    }
    SkRuntimeEffectBuilder builder(feedback_runtime);
    builder.child("currentImage")=std::move(fresh);
    builder.child("historyImage")=datamosh_image_shader(previous->history,*previous,current);
    builder.child("motionImage")=raw(motion_image); builder.child("fineMotion")=raw(fine_motion_image);
    core::EvaluatedEffect parameters; parameters.parameter_maps=std::move(step->parameter_maps);
    const auto bind=[&](const char* child,const char* property,double base) {
      auto field=effect_parameter(parameters,property,base,{},1);
      if (!field) return false;
      builder.child(child)=std::move(field); return true;
    };
    if (!bind("motionStrength","datamosh.motion_strength",s.motion_strength) ||
        !bind("persistence","datamosh.persistence",s.persistence) ||
        !bind("refreshAmount","datamosh.refresh_amount",s.refresh_amount) ||
        !bind("corruption","datamosh.corruption",s.corruption) ||
        !bind("gravitySpeed","datamosh.gravity_speed",s.gravity_speed) ||
        !bind("gravityDirection","datamosh.gravity_direction",s.gravity_direction) ||
        !bind("channelSplit","datamosh.channel_split",s.channel_split) ||
        !bind("hueShift","datamosh.hue_shift",s.hue_shift) ||
        !bind("saturationDecay","datamosh.saturation_decay",s.saturation_decay) ||
        !bind("quantization","datamosh.quantization",s.quantization)) return std::nullopt;
    const double elapsed=time-previous->frame;
    builder.uniform("block")=block; builder.uniform("range")=range; builder.uniform("rasterScale")=float(current.scale);
    builder.uniform("elapsed")=float(elapsed); builder.uniform("seconds")=float(elapsed/std::max(recipe->fps,1.));
    builder.uniform("seed")=float(s.seed);
    builder.uniform("mixed")=float(s.mixed_blocks); builder.uniform("variation")=float(s.gravity_variation);
    builder.uniform("cellOrigin")=cell; builder.uniform("fineOrigin")=fine_cell; builder.uniform("rasterOrigin")=origin;
    if (!paint_shader(*output,builder.makeShader())) return std::nullopt;
    current.history=output->makeImageSnapshot(); if (!current.history) return std::nullopt;
    return current;
  };
  if (!previous) {previous=render_step(recipe->start_frame); if (!previous) return false;}
  // A Reaction Diffusion frame stopped at an earlier deadline continues first.
  if (reaction && previous->partial) {
    previous=render_step(previous->frame);
    if (!previous) return false;
  }
  // Checkpoint cadence is ONLY a cache policy. Eviction, seeking and crossing a
  // checkpoint never refresh color. Fractional outputs never become history.
  // A live draw stops a cold replay at the shared frame deadline (after at least
  // one step), shows that provisional state and resumes from it on the next redraw.
  bool provisional=previous->partial;
  for (double time=previous->frame+1;!provisional && time<=integral;time+=1) {
    previous=render_step(time); if (!previous) return false;
    if (previous->partial) {
      provisional=true;
      break;
    }
    if (std::fmod(time-recipe->start_frame,datamosh_anchor_interval(*recipe,*previous))==0)
      retain_datamosh_checkpoint(recipe,backend,*previous,true);
    if (time<integral && datamosh_progressive_deadline &&
        std::chrono::steady_clock::now()>=*datamosh_progressive_deadline) {provisional=true; break;}
  }
  if (previous->partial || std::fmod(previous->frame-recipe->start_frame,datamosh_anchor_interval(*recipe,*previous))!=0)
    retain_datamosh_checkpoint(recipe,backend,*previous,false);
  if (provisional) {++metrics.provisional_effect_stages; metrics.paint_refine_pending=true;}
  // Reaction Diffusion advances in whole steps per frame: fractional time shows that frame.
  else if (end>integral && !reaction) {previous=render_step(end); if (!previous) return false;}
  if (lenia) return draw_lenia_output(destination,effect,input,bounds,scale,reaction_diffusion_state(*previous),metrics);
  if (reaction) return draw_reaction_diffusion_output(destination,effect,input,bounds,scale,
      reaction_diffusion_state(*previous),metrics);
  SkRuntimeEffectBuilder output(output_runtime);
  output.child("currentImage")=input->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,
      organic ? SkSamplingOptions(SkFilterMode::kLinear) : SkSamplingOptions{});
  if (ink) {
    if (!previous->pigment) return false;
    output.child("pigmentImage")=previous->pigment->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,
        SkSamplingOptions(SkFilterMode::kLinear));
    output.uniform("edgeDarkening")=float(std::clamp(effect.ink_bleed.edge_darkening,0.,1.));
    // Edge Width is owner-local; the ring samples the world-aligned simulation raster.
    const auto owner=effect.noise_object_mapping ? core::inverse(*effect.noise_object_mapping).value_or(effect.datamosh_world) : effect.datamosh_world;
    const double unit=std::sqrt(std::abs(owner.a*owner.d-owner.b*owner.c))*previous->scale;
    output.uniform("edgeWidth")=float(effect.ink_bleed.edge_width*unit);
    output.uniform("blendWidth")=float(effect.ink_bleed.blend*unit);
    output.uniform("reachPixels")=float(effect.ink_bleed.reach*unit);
    output.uniform("hueShift")=float(effect.ink_bleed.hue_shift);
  }
  output.child("historyImage")=previous->history->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  if (ink) {
    // The captured source covers only the simulated window of the stain.
    auto window=*previous; window.bounds=previous->window;
    output.child("sourceImage")=datamosh_image_shader(previous->source,window,*previous);
  } else output.child("sourceImage")=previous->source->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  const auto& m=effect.datamosh_world; const auto k=previous->scale/scale;
  output.uniform("basis")=SkV4{float(m.a*k),float(m.c*k),float(m.b*k),float(m.d*k)};
  output.uniform("translate")=SkV2{
      float((m.a*bounds.x+m.c*bounds.y+m.tx-previous->bounds.x)*previous->scale),
      float((m.b*bounds.x+m.d*bounds.y+m.ty-previous->bounds.y)*previous->scale)};
  output.uniform("inexactInput")=inexact_input ? 1.F : 0.F;
  if (organic) {
    const auto inverse=core::inverse(m); if (!inverse) return false;
    output.uniform("displacementBasis")=SkV4{float(inverse->a*scale),float(inverse->c*scale),float(inverse->b*scale),float(inverse->d*scale)};
    output.uniform("historyScale")=float(previous->scale);
  }
  return paint_shader(destination,output.makeShader());
}
