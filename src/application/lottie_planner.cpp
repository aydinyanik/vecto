#include "vecto/core/bone.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/rig_bake.hpp"
#include "lottie_reuse.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/particle_output.hpp"
#include "vecto/core/cmyk_conversion.hpp"
#include <chrono>
#include <stdexcept>
#include <unordered_set>

namespace vecto::application::lottie_detail {
std::size_t Planner::row(const Uuid& id) {
  if(const auto found=rows.find(id.text());found!=rows.end())return found->second;
  LottieRow value;value.id=id.text();value.source=id;
  if(const auto* board=document.find_artboard(id))value.name=board->name;
  else value.name=std::string(document.name_of(id));
  if(value.name.empty())value.name=id.text();
  if(const auto parent=document.parent_of(id))value.parent=parent->text();
  else if(const auto* board=document.owning_artboard(id);board && id!=board->id)value.parent=board->id.text();
  const auto index=result.rows.size();rows.emplace(id.text(),index);
  result.rows.push_back(std::move(value));return index;
}
void Planner::block(const Uuid& id,std::string reason) {
  auto& value=result.rows[row(id)];value.status=LottieStatus::blocked;
  if(value.reason.find(reason)==std::string::npos) {
    if(!value.reason.empty())value.reason+="\n";
    value.reason+=std::move(reason);
  }
}
void Planner::include(const Uuid& id,bool consumed) {
  check(stop);
  if(id.text().empty())return;
  // Recipe-excluded output; a consumer that reads it still includes it as consumed.
  if(!consumed && excluded_output(id))return;
  const auto found=dependencies.find(id.text());
  if(found!=dependencies.end() && (found->second || !consumed))return;
  dependencies[id.text()]=consumed;
  const auto* object=document.object_of(id);
  if(!object)return;
  for(auto p=document.parent_of(id);p;p=document.parent_of(*p))dependencies.try_emplace(p->text(),false);
  // A source can be hidden in the canvas and still feed an explicit reference or
  // a consuming hierarchy processor. Ordinary hidden siblings stay excluded.
  const bool processor=object->enabled && (document.find_bend(id) || document.find_boolean(id) ||
      document.find_generate_modifier(id) || document.find_blend(id) ||
      std::ranges::any_of(document.physics.fluids(),[&](const auto& fluid){return fluid.owner==id && fluid.enabled;}));
  for(const auto& child:object->children)
    if(consumed || processor || (potential?*potential:document).effective_visibility(child))include(child,consumed || processor);
  if(!object->enabled)return;
  const auto reference=[&](const std::optional<Uuid>& ref) { if(ref)include(*ref,true); };
  if(frame_path_owner(*this,id))return;
  for(const auto& fluid:document.physics.fluids())if(fluid.owner==id && fluid.enabled)reference(fluid.source);
  if(const auto* instance=document.find_instance(id))include(instance->source,true);
  if(const auto* bend=document.find_bend(id)) {
    reference(bend->spline);reference(bend->rail);
    if(!bend->field_assignments.empty())block(id,"Field-driven modifier dependencies are not qualified for static Lottie yet. Disable the assignments to export.");
  }
  if(const auto* primitive=document.find_primitive(id);primitive&&!primitive->field_assignments.empty())
    block(id,"Field-driven shape settings are not qualified for static Lottie yet. Disable the assignments to export.");
  if(const auto* text=document.find_text(id);text&&!text->field_assignments.empty())
    block(id,"Field-driven text is not qualified for static Lottie yet. Disable the assignments to export.");
  if(const auto* image=document.raster.find_image(id);image&&!image->field_assignments.empty())
    block(id,"A Field-driven Image Source is not qualified for static Lottie yet. Disable the assignments to export.");
  if(const auto* generate=document.find_generate_modifier(id)) {
    reference(point_generation_reference(*generate));
    // Cloner/Packing Field and Effector output is sampled per occurrence
    // (prepare_instances/convert_instances); other generators remain blocked.
    const bool occurrences=generate->kind==GenerateModifierKind::cloner || generate->kind==GenerateModifierKind::packing;
    if(!occurrences && (!generate->field_assignments.empty() || !generate->cloner_effectors.empty()))
      block(id,"Field/Effector-driven output is not qualified for static Lottie yet. Disable the assignments to export.");
    if(generate->kind==GenerateModifierKind::extend_curve && generate->extend_stabilize)
      block(id,"Temporally stabilized Extend requires animated evaluation. Disable stabilization for static export.");
  }
  if(const auto* text=document.find_text(id)) {
    if(text->path_binding)include(text->path_binding->path,true);
    if(!text->effectors.empty())block(id,"Text Effectors require qualified dependency conversion. Disable the assignments for static outlined Text.");
  }
  if(const auto* blend=document.find_blend(id)) {
    reference(blend->source_a);reference(blend->source_b);reference(blend->spine);
    if(!blend->effectors.empty())block(id,"Blend Effectors require qualified dependency conversion. Disable the assignments for static export.");
  }
  if(document.find_point_generator(id))block(id,"Point Generator dependencies are not qualified for Lottie yet.");
  if(const auto* group=document.find_group(id);group&&group->drawing_sheet)
    block(id,"Drawing Layer exposures are not qualified for Lottie yet. Export an image sequence or video instead.");
  // Constraints were baked to Direct keys in the snapshot (bake_lottie_rigs); any
  // that still apply would be lost, since their mappings are evaluation-only.
  if(const auto* stack=document.object_constraints.find(id)) {
    for(const auto& tag:stack->tags) {
      if(tag.kind==core::ObjectConstraintKind::poses&&!core::constraint_tag_direct(document,id,tag)) {
        block(id,"Poses tags are not converted for Lottie yet. Apply the pose to keys, or set its weights to 0.");
        break;
      } else if(tag.kind!=core::ObjectConstraintKind::ik_chain&&!core::constraint_tag_direct(document,id,tag)) {
        block(id,"This object's constraints could not be baked for Lottie. Bake Transforms reports why.");
        break;
      }
    }
  }
  // IK was baked to Direct keys in the snapshot (bake_lottie_rigs); solved rig
  // mappings that remain are evaluation-only, not transform tracks.
  if(const auto* group=document.find_group(id);group&&group->bone) {
    const auto& bone=*group->bone;
    bool chain_bone=false;const core::ConstraintTag* solved=nullptr;
    for(const auto& stack:document.object_constraints.all())for(const auto& tag:stack.tags) {
      if(!core::constraint_kind_is_chain(tag.kind)||
          (stack.owner!=id&&std::ranges::count(core::constraint_chain_bones(document,stack.owner,tag),id)==0))continue;
      chain_bone=true;
      if(tag.kind==core::ObjectConstraintKind::ik_chain&&stack.owner==id&&!core::constraint_tag_direct(document,id,tag))solved=&tag;
    }
    if(solved)
      block(id,"This IK chain could not be baked for Lottie: "+core::rig_chain_problem(document,id,solved->id,solved->ik));
    else if(bone.limit&&!chain_bone)
      block(id,"Rotation limits on Direct-only Bones are not converted for Lottie yet. Bake the chain or disable the limit.");
  }
}
void Planner::scan() {
  const auto visit=[&](auto&& self,const Uuid& id)->void {
    check(stop);row(id);
    if(const auto* appearance=document.appearance.appearance_of(id))for(const auto& tag_id:appearance->style_tags) {
      if(const auto* tag=document.appearance.find_style_tag(tag_id)) {
        auto& value=result.rows[row(tag_id)];value.parent=id.text();value.source=id;value.tag=tag_id;
        const auto* definition=document.appearance.find_style_definition(tag->definition);
        value.name=definition?definition->name:"Missing Style";
        value.reason="Style contribution is charged to its emitted owner; no duplicate byte charge.";
      }
    }
    if(const auto* children=document.children_of(id))for(const auto& child:*children)self(self,child);
  };
  auto& board_row=result.rows[row(result.artboard)];board_row.status=LottieStatus::native;
  board_row.reason="Composition bounds and timeline are charged to shared JSON overhead.";
  dependencies[result.artboard.text()]=false;
  if(result.root!=result.artboard) {visit(visit,result.root);include(result.root);return;}
  for(const auto& child:document.find_artboard(result.artboard)->children) {
    visit(visit,child);
    if((potential?*potential:document).effective_visibility(child))include(child);
  }
}
void Planner::inspect(const EvaluatedScene& scene) {
  if(scene.artboard_color.alpha>0 && scene.artboard_color.alpha<1)
    block(result.artboard,"A translucent artboard background needs linear-color compositing beyond this static subset.");
  for(const auto& item:scene.items) {
    check(stop);if(!item.paint_visible)continue;
    if(frame_paths.contains(item.owner.text()))continue;
    include(item.owner);include(item.source,true);
    for(const auto& modifier:item.modifiers)include(modifier,true);
    auto& value=result.rows[row(item.owner)];
    if(value.status!=LottieStatus::blocked && !trims.contains(item.owner.text())) {
      const bool converted=document.find_text(item.owner) || !item.modifiers.empty() ||
          document.find_generate_modifier(item.owner) || document.find_boolean(item.owner) ||
           document.find_blend(item.owner) || document.find_instance(item.owner) || sampled_motion.contains(item.owner.text());
      value.status=converted?LottieStatus::vector_conversion:LottieStatus::native;
      value.reason=converted?"Final evaluated vector outlines; source intent is retained.":"Static Lottie paths and solid paint.";
      if(sampled_motion.contains(item.owner.text()))value.reason+=" Feature-aware procedural transform curves ("+number(tolerances.scalar_relative*100)+"% relative probe tolerance).";
      else if(moves(item.owner))value.reason+=" Hierarchical transform animation.";
    }
    if(moves(item.owner) && (!item.modifiers.empty() ||
        (!item.source.text().empty() && item.source!=item.owner)))
      block(item.owner,"Animated processed geometry needs dependency-aware conversion; it cannot reuse an ordinary local path.");
    // Images and effect programs are qualified by qualify_appearance (LOTTIE-007).
    if(item.local_clip || item.local_clip_path)block(item.owner,"Local clipping requires a qualified Lottie mask. This contribution cannot be exported yet.");
    if(!item.appearance_layers.empty() || item.filter_input || item.continuous_blend_owner)
      block(item.owner,"This contribution needs compositing, filters or source-paint clipping beyond the static vector subset.");
    for(const auto& entry:item.appearance_program) {
      if(entry.tag) {
        auto& tag=result.rows[row(*entry.tag)];tag.source=item.owner;tag.tag=entry.tag;tag.parent=item.owner.text();
        if(tag.status!=LottieStatus::blocked)tag.status=LottieStatus::native;
      }
      // Linear/Radial Stroke gradients evaluate to coordinate materials (Lottie `gs`);
      // Along Curve and Index path materials remain unsupported.
      // Brush strokes: opaque Final marks become filled outlines (LOTTIE-007) or block.
      if(entry.kind==AppearanceEntryKind::stroke && entry.brush_family!=BrushFamily::none) {
        if(const auto reason=brush_outline_problem(entry);!reason.empty()) {block(item.owner,reason);if(entry.tag)block(*entry.tag,reason);}
        continue;
      }
      if((entry.material.type!=FillMaterialType::solid && !gradient_material(entry)) || entry.blend_paint ||
          (entry.path_length_material && !(entry.kind==AppearanceEntryKind::stroke && gradient_material(entry))) ||
          entry.material_mesh || entry.blend_mode!=BlendMode::normal ||
          (entry.kind==AppearanceEntryKind::stroke && !outlined_stroke(entry) && (entry.stroke_alignment!=StrokeAlignment::center ||
           !entry.stroke_width_profile.empty() || entry.brush_coverage || !entry.brush_art.empty() ||
           !entry.source_pressure_profile.empty()))) {
        const auto reason="Only solid/linear/radial paints, centered ordinary strokes and solid centered variable-width outlines with Normal blending are supported.";
        block(item.owner,reason);if(entry.tag)block(*entry.tag,reason);
      }
      if(gradient_material(entry))if(const auto reason=gradient_problem(*this,item,entry);!reason.empty()) {
        block(item.owner,reason);if(entry.tag)block(*entry.tag,reason);
      }
    }
  }
  for(const auto& scope:scene.paint_scopes)if(scope.pattern)
    block(scope.owner,"Patterns are not part of the Lottie subset. Bypass the Pattern to export its tile.");
  // Filter scopes are qualified by qualify_appearance (LOTTIE-007).
  // Blend modes with a Lottie `bm` equivalent are measured by convert_opacity.
  for(const auto& scope:scene.paint_scopes)if(scope.blend_mode!=BlendMode::normal && scope.blend_mode!=BlendMode::pass_through &&
      (!lottie_blend_code(scope.blend_mode) || scope.filter_layer || !scope.filters.empty()))
    block(scope.owner,"This isolation scope needs unsupported filters or blending. Disable that appearance to export.");
  for(const auto& item:scene.items)for(const auto& scope:item.composite_scopes) {
    if(scope.blend_mode!=BlendMode::normal && scope.blend_mode!=BlendMode::pass_through && !lottie_blend_code(scope.blend_mode))
      block(scope.object,"This scope uses a blend mode outside the static Lottie subset.");
  }
  for(const auto& track:document.base_animation_tracks()) {
    check(stop);if(!track.enabled || track.keys.empty() || accepted_tracks.contains(track.id.text()))continue;
    for(const auto& owner:animation_affected_owners(document,track.owner))if(dependencies.contains(owner.text())) {
      // Sampled occurrence output accounts for these owners, or blocks their host.
      if(sampled_owners.contains(owner.text()))continue;
      if(document.appearance.find_style_definition(track.owner)) {
        const auto* appearance=document.appearance.appearance_of(owner);
        if(!appearance || std::ranges::none_of(appearance->style_tags,[&](const auto& id) {
          const auto* tag=document.appearance.find_style_tag(id);
          return tag && tag->enabled && tag->definition==track.owner;
        }))continue;
      }
      block(owner,"Enabled animation track '"+track.property+"' contributes to this artboard but has no qualified Lottie converter yet. Disable the track to export its base value.");
    }
  }
}
} // namespace vecto::application::lottie_detail

namespace vecto::application {
std::string_view lottie_quality_name(LottieQuality quality) noexcept {
  return quality==LottieQuality::balanced?"Balanced":"High";
}
LottieTolerances lottie_tolerances(LottieQuality quality) noexcept {
  if(quality==LottieQuality::balanced)return {.004,5./255,.006,1./255,.002,1e-4,.1,.5};
  return {.001,2.5/255,.003,.5/255,.001,1e-5,.025,.125};
}
bool LottieCandidate::exportable() const noexcept {
  return diagnostic.empty() && !json.empty() && std::ranges::none_of(rows,[](const auto& row){return row.status==LottieStatus::blocked;});
}
std::string_view lottie_status_name(LottieStatus status) noexcept {
  switch(status) {
    case LottieStatus::native:return "Native";
    case LottieStatus::vector_conversion:return "Vector conversion";
    case LottieStatus::raster_fallback:return "Raster fallback";
    case LottieStatus::blocked:return "Blocked";
    case LottieStatus::not_in_output:return "Not in output";
  }
  return "Blocked";
}
namespace {
// Lottie carries transform tracks, not solved poses: bake this artboard's
// constraints (IK Chains included) to Direct keys over the exported range on the
// snapshot (never the source).
void bake_lottie_rigs(OutputSnapshot& snapshot,std::int32_t first,std::int32_t last,std::stop_token stop) {
  auto preview=core::preview_rig_bake(snapshot.document,{},{first,last});
  std::erase_if(preview.tags,[&](const core::Uuid& tag){
    const auto root=snapshot.document.object_constraints.owner_of_tag(tag);
    const auto* board=root?snapshot.document.owning_artboard(*root):nullptr;return !board||board->id!=snapshot.artboard;});
  if(!preview.error.empty()||preview.tags.empty())return;  // the row check reports why
  auto baked=core::prepare_rig_bake(std::make_shared<const core::Document>(snapshot.document),preview.tags,{first,last},stop);
  if(baked.cancelled)throw std::runtime_error("Lottie analysis cancelled");
  if(baked.candidate)snapshot.document=std::move(*baked.candidate);
}
}  // namespace
LottieCandidate analyze_lottie(OutputSnapshot snapshot,LottieQuality quality,std::stop_token stop,std::function<void(LottiePhase)> progress) {
  auto root=snapshot.artboard;
  LottieSnapshot capture{.output=std::move(snapshot),.root=std::move(root),.rasterizer={},.appearance_probe={},
      .raster_density={},.excluded={},.previous={}};
  return analyze_lottie(std::move(capture),quality,stop,std::move(progress));
}
namespace {
LottieCandidate analyze_lottie_once(LottieSnapshot capture,LottieQuality quality,std::stop_token stop,
    const std::function<void(LottiePhase)>& progress,const std::vector<core::Uuid>& frame_roots,std::vector<core::Uuid>& retry) {
  using namespace lottie_detail;
  auto& snapshot=capture.output;
  const core::CmykConversionScope cmyk_scope(snapshot.document);  // ICC-008: worker thread.
  LottieCandidate result;result.artboard=snapshot.artboard;result.source_revision=snapshot.source_revision;
  result.root=capture.root;result.quality=quality;
  result.width=snapshot.size.width;result.height=snapshot.size.height;result.scale=snapshot.size.scale;
  const auto* board=snapshot.document.find_artboard(snapshot.artboard);
  if(!board)throw std::runtime_error("Captured Lottie artboard is missing");
  if(std::ranges::any_of(snapshot.document.animation_layers(),[](const AnimationLayer& layer) { return !layer.tracks.empty(); }))
    throw std::runtime_error("Lottie export does not support animation layers yet. Delete the layers or use video export.");
  if(!snapshot.document.animation_clips().empty())
    throw std::runtime_error("Lottie export does not support animation clips yet. Flatten the clips to keys or use video export.");
  result.name=result.root==result.artboard?board->name:std::string(snapshot.document.name_of(result.root));
  result.source_fps=board->timeline.fps;result.fps=capture.fps>0?capture.fps:result.source_fps;
  result.source_start=board->timeline.playback_start;result.source_end=board->timeline.playback_end;
  if(result.source_fps<=0 || !std::isfinite(result.source_fps) || !std::isfinite(result.fps) || result.fps>1000 ||
      result.source_end<result.source_start)
    throw std::runtime_error("Invalid Lottie playback range or FPS");
  // Branch-scoped selective reconversion decides on the unbaked capture.
  auto reuse=plan_lottie_reuse(snapshot,{result.artboard,result.root,quality,capture.delivery,result.fps,result.source_fps,result.scale,
      result.source_start,result.source_end,result.width,result.height},capture.previous.get(),capture.raster_density,capture.excluded);
  bake_lottie_rigs(snapshot,result.source_start,result.source_end,stop);
  const auto source=snapshot.document;
  Planner planner{source,result,stop};planner.rasterizer=std::move(capture.rasterizer);planner.raster_density=std::move(capture.raster_density);
  planner.excluded=std::move(capture.excluded);
  planner.previous=reuse.unchanged.empty()?nullptr:capture.previous.get();planner.unchanged=std::move(reuse.unchanged);
  planner.record=reuse.record;result.reuse=reuse.record;result.reuse_note=std::move(reuse.note);
  result.branches=planner.record->branches.size();result.unchanged_branches=planner.unchanged.size();
  for(const auto& [_,density]:planner.raster_density)
    if(density!=1 && density!=2 && density!=4)throw std::invalid_argument("Lottie raster resolution must be 1×, 2× or 4×");
  planner.appearance_probe=std::move(capture.appearance_probe);result.delivery=capture.delivery;
  if(progress)progress(LottiePhase::scanning);
  const auto begin=std::chrono::steady_clock::now();
  try {
    for(const auto& root:frame_roots)request_frame_paths(planner,root);
    prepare_simulation_paths(planner);
    prepare_visibility(planner,snapshot);prepare_modifier_paths(planner);prepare_trim(planner,snapshot);
    planner.scan();qualify_visibility(planner);prepare_instances(planner);prepare_topology(planner);check(stop);
    if(progress)progress(LottiePhase::converting);
    prepare_deformations(planner,snapshot);
    prepare_animation(planner,snapshot);
    prepare_paint_animation(planner,snapshot);
    prepare_compositing(planner,snapshot);
    if(!planner.frame_paths.empty())snapshot.frame=result.source_start;
    const auto prepared=std::chrono::steady_clock::now();
    auto scene=evaluate_output(snapshot,stop,planner.appearance_probe);
    for (auto& item:scene.items) if (item.particle_paint) materialize_particle_paint(item);
    const auto evaluated=std::chrono::steady_clock::now();result.evaluated_samples=1;
    result.evaluation_ms=std::chrono::duration<double,std::milli>(evaluated-prepared).count();
    expand_scopes(scene,stop);convert_trim(planner,scene);convert_frame_paths(planner,snapshot,scene);
    isolate_lottie_scene(planner,scene);bind_topology(planner,scene);planner.inspect(scene);
    convert_deformations(planner,scene);
    convert_topology(planner,snapshot,scene);
    bind_paint_animation(planner,scene);
    convert_visibility(planner,scene);
    qualify_appearance(planner,scene);
    if(std::ranges::none_of(result.rows,[](const auto& row){return row.status==LottieStatus::blocked;}))
      convert_instances(planner,snapshot,scene);
    if(std::ranges::none_of(result.rows,[](const auto& row){return row.status==LottieStatus::blocked;}))
      convert_appearance(planner,scene);
    if(std::ranges::none_of(result.rows,[](const auto& row){return row.status==LottieStatus::blocked;}))
      convert_opacity(planner,scene);
    if(std::ranges::none_of(result.rows,[](const auto& row){return row.status==LottieStatus::blocked;}))
      convert_paint_animation(planner,scene);
    if(std::ranges::none_of(result.rows,[](const auto& row){return row.status==LottieStatus::blocked;}))
      {bound_lottie_scope(planner,scene);serialize(planner,scene);}
    check(stop);
    if(progress)progress(LottiePhase::measuring);
    result.conversion_ms=std::chrono::duration<double,std::milli>(prepared-begin+std::chrono::steady_clock::now()-evaluated).count();
  } catch(const std::exception& error) {
    check(stop);result.diagnostic=error.what();result.json.clear();result.assets.clear();
    for(auto& row:result.rows) {
      row.bytes={};row.paths=0;row.stored_keys=0;row.gradient_stops=0;
      row.vertices=0;row.vertex_keys=0;row.unreduced_shape_keys=0;row.unreduced_geometry_bytes=0;
    }
    planner.block(result.artboard,result.diagnostic);
  }
  describe_exclusions(planner);
  retry=modifier_frame_fallbacks(planner);
  return result;
}
} // namespace
LottieCandidate analyze_lottie(LottieSnapshot capture,LottieQuality quality,std::stop_token stop,std::function<void(LottiePhase)> progress) {
  std::vector<core::Uuid> roots,retry;
  double evaluation_ms{},conversion_ms{};
  std::uint64_t evaluated_samples{},scalar_samples{},color_samples{};
  for(;;) {
    lottie_detail::check(stop);
    auto result=analyze_lottie_once(capture,quality,stop,progress,roots,retry);
    evaluation_ms+=result.evaluation_ms;conversion_ms+=result.conversion_ms;
    evaluated_samples+=result.evaluated_samples;scalar_samples+=result.scalar_samples;color_samples+=result.color_samples;
    // Each retry adds previously unattempted modifier roots. Source capture is
    // immutable between attempts; failed native bind poses never become input.
    bool added{};
    if(!result.exportable())for(const auto& root:retry)
      if(std::ranges::find(roots,root)==roots.end()) {roots.push_back(root);added=true;}
    if(added)continue;
    result.evaluation_ms=evaluation_ms;result.conversion_ms=conversion_ms;
    result.evaluated_samples=evaluated_samples;result.scalar_samples=scalar_samples;result.color_samples=color_samples;
    return result;
  }
}
std::string LottieCandidate::report() const {
  using lottie_detail::number;using lottie_detail::quote;
  const auto limits=lottie_tolerances(quality);
  std::string text="{\"format\":\"Vecto Lottie report\",\"target\":\"lottie-web SVG 5.13.0\",\"artboard\":"+quote(artboard.text())+
      ",\"quality\":"+quote(lottie_quality_name(quality))+",\"probeLimits\":{\"scalarRelative\":"+number(limits.scalar_relative)+
      ",\"colorChannel\":"+number(limits.color_channel)+",\"colorOklab\":"+number(limits.color_oklab)+
      ",\"temporalColorChannel\":"+number(limits.temporal_color_channel)+",\"temporalColorOklab\":"+number(limits.temporal_color_oklab)+
       ",\"gradientMappingCoordinate\":"+number(limits.mapping_coordinate)+",\"gradientMappingPixels\":"+number(limits.mapping_pixels)+
       ",\"geometryPixels\":"+number(limits.geometry_pixels)+'}'+
      ",\"root\":"+quote(root.text())+",\"origin\":["+number(origin.x)+","+number(origin.y)+"]"+
      ",\"name\":"+quote(name)+",\"revision\":"+std::to_string(source_revision)+",\"width\":"+std::to_string(width)+
      ",\"height\":"+std::to_string(height)+",\"scale\":"+number(scale)+",\"fps\":"+number(fps)+",\"sourceFps\":"+number(source_fps)+
      ",\"sourceStart\":"+std::to_string(source_start)+",\"sourceEndInclusive\":"+std::to_string(source_end)+
       ",\"samples\":"+std::to_string(evaluated_samples)+",\"scalarSamples\":"+std::to_string(scalar_samples)+
       ",\"colorSamples\":"+std::to_string(color_samples)+",\"colorOklabProbeError\":"+number(color_probe_error)+
       ",\"colorChannelProbeError\":"+number(color_channel_probe_error)+
       ",\"gradientMappingCoordinateProbeError\":"+number(mapping_coordinate_probe_error)+
        ",\"gradientMappingPixelProbeError\":"+number(mapping_pixel_probe_error)+
        ",\"geometrySamples\":"+std::to_string(geometry_samples)+
        ",\"gamutClippedColorSamples\":"+std::to_string(gamut_clipped_samples)+
        ",\"geometrySpatialProbeError\":"+number(geometry_spatial_probe_error)+
        ",\"geometryTemporalProbeError\":"+number(geometry_temporal_probe_error)+
        ",\"instances\":{\"occurrences\":"+std::to_string(instance_occurrences)+",\"sharedAssets\":"+std::to_string(instance_assets)+
        ",\"references\":"+std::to_string(instance_references)+",\"samples\":"+std::to_string(instance_samples)+
        ",\"unsharedBytes\":"+std::to_string(instance_unshared_bytes)+",\"sharedBytes\":"+std::to_string(instance_shared_bytes)+
        ",\"probeErrorPixels\":"+number(instance_probe_error)+'}'+
        ",\"topology\":{\"events\":["+[&]{std::string t;for(const auto e:topology_events)t+=(t.empty()?"":",")+number(output_frame(e));return t;}()+
        "],\"layers\":"+std::to_string(topology_layers)+",\"samples\":"+std::to_string(topology_samples)+'}'+
        ",\"selective\":{\"branches\":"+std::to_string(branches)+",\"unchanged\":"+std::to_string(unchanged_branches)+
        ",\"reusedResults\":"+std::to_string(reused_results)+",\"note\":"+quote(reuse_note)+'}'+
        ",\"appearance\":{\"delivery\":"+quote(lottie_asset_delivery_name(delivery))+",\"assets\":"+std::to_string(assets.size())+
        ",\"assetBytes\":"+std::to_string([&]{std::size_t n{};for(const auto& a:assets)n+=a.png.size();return n;}())+
        ",\"sidecarBytes\":"+std::to_string(sidecar_bytes())+",\"imageLayers\":"+std::to_string(image_layers)+
        ",\"rasterizedScopes\":"+std::to_string(rasterized_scopes)+",\"rasterPixels\":"+std::to_string(raster_pixels)+
        ",\"rasterGpuCacheBytes\":"+std::to_string(raster_gpu_cache_bytes)+",\"rasterMs\":"+number(raster_ms)+
        ",\"readbackMs\":"+number(readback_ms)+",\"encodeMs\":"+number(encode_ms)+
        ",\"outlinedStrokes\":"+std::to_string(outlined_strokes)+",\"outlineVertices\":"+std::to_string(outline_vertices)+",\"files\":["+
        [&]{
          std::string t;
          for(const auto& a:assets) {
            t+=std::string(t.empty()?"":",")+"{\"id\":"+quote(a.id)+",\"path\":"+quote(a.path)+
                ",\"bytes\":"+std::to_string(a.png.size())+",\"width\":"+std::to_string(a.width)+",\"height\":"+std::to_string(a.height)+
                ",\"references\":"+std::to_string(a.references)+",\"rasterized\":"+(a.rasterized?"true":"false")+
                ",\"flattened\":"+(a.flattened?"true":"false")+'}';
          }
          return t;
        }()+"]}"+
      ",\"curveRelativeProbeError\":"+number(curve_probe_error)+",\"rawBytes\":"+std::to_string(json.size())+
      ",\"measurement\":"+quote(exportable()?"Measured":"Partial")+",\"diagnostic\":"+quote(diagnostic)+
      ",\"evaluationMs\":"+number(evaluation_ms)+",\"conversionMs\":"+number(conversion_ms)+",\"rows\":[";
  bool first=true;
  for(const auto& row:rows) {
    if(!first)text+=',';first=false;
    text+="{\"id\":"+quote(row.id)+",\"parent\":"+quote(row.parent)+",\"source\":"+quote(row.source.text())+
        ",\"tag\":"+quote(row.tag?row.tag->text():"")+",\"name\":"+quote(row.name)+",\"status\":"+
        quote(lottie_status_name(row.status))+(row.excluded?",\"excluded\":true":"")+(row.reused?",\"reused\":true":"")+",\"reason\":"+quote(row.reason)+",\"bytes\":{\"geometry\":"+
        std::to_string(row.bytes.geometry)+",\"transforms\":"+std::to_string(row.bytes.transforms)+",\"styles\":"+
        std::to_string(row.bytes.styles)+",\"metadata\":"+std::to_string(row.bytes.metadata)+",\"assets\":"+
        std::to_string(row.bytes.assets)+"},\"paths\":"+std::to_string(row.paths)+",\"storedKeys\":"+std::to_string(row.stored_keys)+
        ",\"gradientStops\":"+std::to_string(row.gradient_stops)+",\"vertices\":"+std::to_string(row.vertices)+
        ",\"vertexKeys\":"+std::to_string(row.vertex_keys)+",\"unreducedShapeKeys\":"+std::to_string(row.unreduced_shape_keys)+
        ",\"unreducedGeometryBytes\":"+std::to_string(row.unreduced_geometry_bytes)+"}";
  }
  return text+"]}";
}
} // namespace vecto::application
