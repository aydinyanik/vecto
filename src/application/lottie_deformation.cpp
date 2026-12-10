#include "lottie_path_fit.hpp"
#include "lottie_reuse.hpp"
#include "../modifiers/spline_deformer_map.hpp"
#include "vecto/core/deformer_target_animation.hpp"
#include "vecto/core/image_field_source.hpp"
#include "vecto/core/motion_bake.hpp"
#include <cmath>
#include <map>
#include <numbers>
#include <stdexcept>

namespace vecto::application::lottie_detail {
namespace {
// Coherent keys for one path, with the unreduced baseline Lottie charges against.
ShapeData fit_shape(Planner& plan,PathFit& path,const std::set<double>& events) {
  TemporalFit fit{path};
  fit.measure=[&](const std::vector<ShapeCubic>& cubics) {return shape_value_sizes(path,cubics);};
  const auto keys=fit.run(events);
  std::vector<BaselineKey> baseline;std::size_t interval_index{};
  for(const auto frame:fit.baseline_frames) {
    while(interval_index+1<keys.size() && keys[interval_index+1].frame<=frame)++interval_index;
    baseline.push_back({frame,fit.sizes.at(frame),keys[interval_index].hold});
  }
  return shape_animation(plan,path,keys,baseline);
}
// Raster artwork a Rig Binding over `host` would warp.
bool bound_raster(const Document& document,const Uuid& host) {
  if(is_image_field_source(document,host))return true;
  if(const auto* children=document.children_of(host))
    for(const auto& child:*children)if(bound_raster(document,child))return true;
  return false;
}
// Deformer parameters only; transforms, visibility and discrete target/reference
// routing keep their own converters or explicit blockers.
bool deformer_parameter(std::string_view property) {
  return !property.starts_with("transform.") && !property.starts_with("node.") && !deformer_target_channel(property);
}
// One shared engine serves every point-map deformer; each kind has a both-player
// reference fixture. Along-curve and topology-changing kinds report a blocker.
bool qualified(const BendIntent& deformer) {
  return deformer_has_material_point_map(deformer);
}
// Spline/Rail curves are read from authored source intent, so the export
// schedule is exact only while the reference itself does not animate.
bool animated_reference(const Planner& plan,const Uuid& id) {
  return plan.moves(id) || std::ranges::any_of(plan.document.base_animation_tracks(),[&](const AnimationTrack& track) {
    return track.owner==id && track.enabled && !track.keys.empty();
  });
}
bool evolves(const BendIntent& deformer) {
  return deformer.kind==DeformerKind::noise &&
      deformer.noise.use_w && deformer.noise.speed!=0;
}
// Spatial detail that probes alone could alias, in host units: a quarter of the
// finest noise cell or 2D Field wavelength, or one Julia lattice cell. Other
// point maps rely on the turning/probe guards.
double feature_length(const BendIntent& deformer) {
  if(deformer.kind==DeformerKind::wave) {
    // One cycle spans the cage axis (Linear), the cage radius (Radial) or, for
    // Angular, the circle at a quarter of that radius.
    const double radius=std::hypot(deformer.width,deformer.height)/2;
    const double reach=deformer.space_mode==DeformerSpaceMode::radial ? radius
        : deformer.space_mode==DeformerSpaceMode::angular ? std::numbers::pi*radius/2
        : deformer.axis==BendAxis::horizontal ? deformer.width : deformer.height;
    return reach/std::max(std::abs(deformer.frequency),1e-6)/4;
  }
  if(deformer.kind==DeformerKind::julia)
    return std::min(deformer.width,deformer.height)/2*deformer.julia.scale/1.5*(.5/std::max(deformer.julia.detail,1e-6));
  if(deformer.kind!=DeformerKind::noise)return std::numeric_limits<double>::infinity();
  const auto octaves=deformer.noise.family==ScalarNoiseFamily::cellular?1U:deformer.noise.octaves;
  return std::min(deformer.width,deformer.height)/(std::max(deformer.noise.frequency,1e-6)*std::ldexp(1.,int(octaves)-1))/4;
}
}
void prepare_deformations(Planner& plan,OutputSnapshot& snapshot) {
  for(const auto& deformer:plan.document.bends()) {
    check(plan.stop);
    if(!deformer.enabled || !plan.dependencies.contains(deformer.id.text()))continue;
    // Warped pixels have no Lottie route, Final vector frames included.
    if(deformer.kind==DeformerKind::rig_binding)
      if(const auto host=plan.document.parent_of(deformer.id);host && bound_raster(plan.document,*host)) {
        plan.block(deformer.id,"Images and paint cels bound to Bones have no Lottie route. Export video or an image sequence, "
            "or disable the Rig Binding to export the unbound artwork.");continue;
      }
    if(frame_path_owner(plan,deformer.id))continue;
    // A Rig Binding follows its route Bones' Direct keys (bake_lottie_rigs baked the
    // constraints); those tracks only schedule samples and keep their own conversion.
    std::vector<const AnimationTrack*> rig_tracks;
    if(deformer.kind==DeformerKind::rig_binding) {
      const auto owners=core::rig_route_owners(plan.document,deformer);
      for(const auto& track:plan.document.base_animation_tracks())
        if(owners.contains(track.owner) && track.enabled && !track.keys.empty())rig_tracks.push_back(&track);
    }
    std::vector<const AnimationTrack*> tracks;
    for(const auto& track:plan.document.base_animation_tracks())
      if(track.owner==deformer.id && track.enabled && !track.keys.empty() && deformer_parameter(track.property))tracks.push_back(&track);
    if(tracks.empty() && rig_tracks.empty() && !evolves(deformer))continue;
    if(!deformer_targets_geometry(deformer.targets) || !deformer.field_assignments.empty() || core::modifier_input_active(deformer.input) || deformer.weight_map_id) {
      plan.block(deformer.id,"Animated deformation requires a geometry cage without Fields, selections or weight maps.");continue;
    }
    if(!qualified(deformer)) {
      plan.block(deformer.id,"Animated "+std::string(deformer_kind_name(deformer.kind))+
          " deformation has no player-qualified Lottie reference yet. Disable its animation to export the base shape.");continue;
    }
    for(const auto* track:tracks) {
      plan.accepted_tracks.insert(track->id.text());(void)snapshot.document.set_animation_track_enabled(track->id,false);
    }
    tracks.insert(tracks.end(),rig_tracks.begin(),rig_tracks.end());
    plan.deformations.emplace(deformer.id.text(),std::move(tracks));
    // The private snapshot evaluates undeformed source geometry; every sampled
    // pose is applied by the export fitter.
    auto neutral=deformer;neutral.enabled=false;
    if(!snapshot.document.replace_bend(deformer.id,std::move(neutral)))
      throw std::runtime_error("Could not prepare the private undeformed evaluation snapshot.");
  }
}
void convert_deformations(Planner& plan,EvaluatedScene& scene) {
  if(plan.deformations.empty())return;
  const double start=plan.result.source_start,end=double(plan.result.source_end)+1;
  Document scratch=plan.document;std::uint64_t revision{};
  // Shared fitting budget: probes count against the planner's scalar samples.
  CoherentFitBudget budget{plan.document,plan.stop,plan.tolerances.geometry_pixels};
  budget.geometry_samples=plan.result.geometry_samples;
  budget.probe_samples=plan.result.scalar_samples+plan.result.color_samples;
  const auto first_probe=budget.probe_samples;
  struct Publish {
    Planner& plan;CoherentFitBudget& budget;std::uint64_t first;
    ~Publish() {
      plan.result.geometry_samples=budget.geometry_samples;plan.result.scalar_samples+=budget.probe_samples-first;
      plan.result.geometry_spatial_probe_error=std::max(plan.result.geometry_spatial_probe_error,budget.spatial_error);
      plan.result.geometry_temporal_probe_error=std::max(plan.result.geometry_temporal_probe_error,budget.temporal_error);
    }
  } publish{plan,budget,first_probe};
  std::unordered_map<std::string,DeformerSampler> samplers;
  std::unordered_map<std::string,std::set<double>> events;
  std::unordered_set<std::string> used;
  for(const auto& [id,tracks]:plan.deformations) {
    check(plan.stop);
    auto& sampler=samplers.emplace(id,DeformerSampler{budget,scratch,Uuid{id},revision}).first->second;
    if(const auto* binding=plan.document.find_bend(Uuid{id});binding && binding->kind==DeformerKind::rig_binding)
      core::prepare_rig_sampler(sampler,*binding);
    auto& times=events[id];times={start,end};
    try {
      if(end-start>kMotionBakeFrameLimit)throw std::runtime_error("Animated deformation exceeds the 4,096-frame fitting budget; shorten the export range.");
      for(const auto* track:tracks) {
        animation_event_times(*track,start,end,times,plan.stop);
        if(std::holds_alternative<double>(track->keys.front().value))(void)gradient_scalar_events(plan,*track,times,false,nullptr,10);
      }
    } catch(const std::exception& error) {check(plan.stop);plan.block(Uuid{id},error.what());}
  }
  const auto blocked=[&](const Uuid& id) {return plan.result.rows[plan.row(id)].status==LottieStatus::blocked;};
  // Like the viewport evaluator, a Spline maps all of its children through one
  // modifier-local frame: the union of their incoming bounds. Undeformed inputs
  // keep that frame static; inputs animated by an earlier deformer would not.
  struct SplineScope {Rect bounds;bool empty{true},upstream{};};
  std::unordered_map<std::string,SplineScope> spline_scopes;
  for(const auto& item:scene.items) {
    if(!item.path || item.path->elements.empty())continue;
    const auto first=std::ranges::find_if(item.modifiers,[&](const Uuid& id) {return plan.deformations.contains(id.text());});
    for(auto id=first;id!=item.modifiers.end();++id) {
      const auto* bend=plan.document.find_bend(*id);
      const auto mapping=std::ranges::find(item.modifier_mappings,*id,&ModifierMapping::modifier);
      if(!bend || bend->kind!=DeformerKind::spline || mapping==item.modifier_mappings.end())continue;
      auto& scope=spline_scopes[id->text()];
      if(id!=first) {scope.upstream=true;continue;}
      const auto back=inverse(mapping->host_world);
      if(!back)continue;
      const auto local=item.path->bounds;const auto relative=compose(*back,item.world_matrix);
      for(const Point corner:{Point{local.x,local.y},Point{local.x+local.width,local.y},
                              Point{local.x,local.y+local.height},Point{local.x+local.width,local.y+local.height}}) {
        const auto p=transform_point(relative,corner);
        if(scope.empty) {scope.bounds={p.x,p.y,0,0};scope.empty=false;continue;}
        const double right=std::max(scope.bounds.x+scope.bounds.width,p.x),bottom=std::max(scope.bounds.y+scope.bounds.height,p.y);
        scope.bounds.x=std::min(scope.bounds.x,p.x);scope.bounds.y=std::min(scope.bounds.y,p.y);
        scope.bounds.width=right-scope.bounds.x;scope.bounds.height=bottom-scope.bounds.y;
      }
    }
  }
  // Weighted Rig Bindings weight each part separately, so reuse stays within one owner.
  struct Reuse {const CanonicalPath* source{};Uuid owner;AffineTransform world;std::vector<Uuid> chain;std::shared_ptr<const CanonicalPath> path;AffineTransform host;};
  std::vector<Reuse> reused;
  for(auto& item:scene.items) {
    check(plan.stop);
    if(!item.paint_visible)continue;
    const auto first=std::ranges::find_if(item.modifiers,[&](const Uuid& id) {return plan.deformations.contains(id.text());});
    if(first==item.modifiers.end())continue;
    const std::vector<Uuid> chain(first,item.modifiers.end());
    for(const auto& id:chain)if(plan.deformations.contains(id.text()))used.insert(id.text());
    if(blocked(item.owner) || std::ranges::any_of(chain,blocked))continue;
    try {
      if(std::ranges::any_of(chain,[&](const Uuid& id) {return !plan.deformations.contains(id.text());}))
        throw std::runtime_error("A static modifier applied after an animated deformer needs whole-stack fitting; reorder it before the animated deformer.");
      if(!item.path || plan.moves(item.owner) || std::ranges::any_of(chain,[&](const Uuid& id) {return plan.moves(id);}) ||
          (!item.source.text().empty() && item.source!=item.owner) || item.text_paint_plan ||
          (!plan.document.find_path(item.owner) && !plan.document.find_primitive(item.owner)))
        throw std::runtime_error("Animated deformation requires stable ordinary child paths and cages without instances, Text or animated transforms.");
      if(std::ranges::any_of(item.appearance_program,[](const auto& entry){return entry.material.type!=FillMaterialType::solid;}))
        throw std::runtime_error("Animated deformation currently requires solid paints; deformed gradient/material coordinates need qualification.");
      const auto existing=std::ranges::find_if(reused,[&](const Reuse& r) {
        return r.source==item.path.get() && r.owner==item.owner && r.world==item.world_matrix && r.chain==chain;
      });
      if(existing!=reused.end()) {
        // Another draw item of the same source reuses the one fitted animation.
        item.path=existing->path;item.world_matrix=existing->host;
      } else if(const auto* fit=reusable_deformation(plan,item,chain,plan.record->deformations[item.owner.text()].size(),
          budget.geometry_samples,budget.probe_samples)) {
        // Branch-scoped selective reconversion: the unchanged branch's fit, charged as when it was fitted.
        budget.geometry_samples+=fit->geometry_samples;budget.probe_samples+=fit->probe_samples;
        budget.spatial_error=std::max(budget.spatial_error,fit->spatial_error);
        budget.temporal_error=std::max(budget.temporal_error,fit->temporal_error);
        plan.record->deformations[item.owner.text()].push_back(*fit);++plan.result.reused_results;
        plan.result.rows[plan.row(item.owner)].reused=true;
        reused.push_back({item.path.get(),item.owner,item.world_matrix,chain,fit->path,fit->host});
        item.path=fit->path;item.world_matrix=fit->host;
        plan.animated_shapes.emplace(fit->path.get(),fit->shape);
      } else {
        // This fit's own budget charge and probe errors are recorded for selective reuse.
        const auto geometry=budget.geometry_samples,probes=budget.probe_samples;
        struct Errors {
          CoherentFitBudget& budget;double spatial,temporal;
          ~Errors() {budget.spatial_error=std::max(budget.spatial_error,spatial);budget.temporal_error=std::max(budget.temporal_error,temporal);}
        } errors{budget,budget.spatial_error,budget.temporal_error};
        budget.spatial_error=budget.temporal_error=0;
        std::vector<DeformerLink> links;
        for(const auto& id:chain) {
          const auto mapping=std::ranges::find(item.modifier_mappings,id,&ModifierMapping::modifier);
          if(mapping==item.modifier_mappings.end())throw std::runtime_error("Animated deformation is missing its source-to-cage mapping.");
          const auto back=inverse(mapping->host_world);
          if(!back)throw std::runtime_error("Animated deformation cage transform is singular.");
          if(mapping->projective)
            throw std::runtime_error("Animated deformation mapped onto a Perspective plane has no player-qualified Lottie reference yet.");
          DeformerLink link{.sampler=&samplers.at(id.text()),.host=mapping->host_world,.back=*back,.context={},.scope={}};
          link.context.quality=EvaluationQuality::final;link.context.host_to_document=mapping->host_world;
          link.part=item.owner;
          // Same modifier-local reference curves as the viewport evaluator. Both
          // worlds are document space, independent of the artboard-local export.
          const auto cage=plan.document.world_matrix(id);const auto cage_back=cage?inverse(*cage):std::nullopt;
          const auto reference=[&](const std::optional<Uuid>& target) -> std::shared_ptr<const CanonicalPath> {
            const auto* path=target?plan.document.find_path(*target):nullptr;
            const auto world=path?plan.document.world_matrix(*target):std::nullopt;
            if(!path || !world || !cage_back)return {};
            if(animated_reference(plan,*target))
              throw std::runtime_error("Animated Spline deformation requires static Spline and Rail reference paths.");
            return transform_canonical_path(std::make_shared<const CanonicalPath>(make_editable_path(*path)),compose(*cage_back,*world));
          };
          const auto& bend=*plan.document.find_bend(id);
          link.context.spline_path=reference(bend.spline);link.context.rail_path=reference(bend.rail);
          if(bend.kind==DeformerKind::spline) {
            const auto& scope=spline_scopes[id.text()];
            if(scope.upstream)
              throw std::runtime_error("Animated Spline deformation after another animated deformer has a moving source frame; place the Spline first in the stack.");
            link.scope=scope.bounds;
            // Static references: one arc-length preparation serves every probe.
            link.context.spline_plan=prepare_spline_deformer(link.context);
          }
          links.push_back(std::move(link));
        }
        const auto host=links.back().host;
        auto source=transform_canonical_path(item.path,compose(links.back().back,item.world_matrix));
        auto pixels=host;const double scale=plan.result.scale;pixels.a*=scale;pixels.b*=scale;pixels.c*=scale;pixels.d*=scale;
        std::set<double> times;
        for(const auto& id:chain)times.insert(events[id.text()].begin(),events[id.text()].end());
        PathFit path{budget,links,*source,pixels};
        double feature=std::numeric_limits<double>::infinity();
        const double final_scale=std::sqrt(std::abs(host.a*host.d-host.b*host.c));
        for(const auto& link:links)for(const auto frame:times) {
          const double ratio=std::sqrt(std::abs(link.host.a*link.host.d-link.host.b*link.host.c))/final_scale;
          feature=std::min(feature,feature_length(link.sampler->at(frame))*ratio);
        }
        path.presplit(feature);
        // Full spatial checks at keys, extrema and every quarter frame seed the
        // one shared schedule; temporal probes then use a lighter check.
        auto seeds=times;for(double frame=std::ceil(start*4)/4;frame<end;frame+=.25)seeds.insert(frame);
        for(const auto frame:seeds)path.refine(frame);
        auto shape=fit_shape(plan,path,times);
        auto output=std::make_shared<const CanonicalPath>(*source);
        plan.record->deformations[item.owner.text()].push_back({item.path,item.world_matrix,chain,output,host,shape,
            budget.geometry_samples-geometry,budget.probe_samples-probes,budget.spatial_error,budget.temporal_error});
        reused.push_back({item.path.get(),item.owner,item.world_matrix,chain,output,host});
        item.path=output;item.world_matrix=host;
        plan.animated_shapes.emplace(output.get(),std::move(shape));
      }
      item.transform=decompose(item.world_matrix).value_or(TransformIntent{});
      item.local_bounds=plan.animated_shapes.at(item.path.get()).bounds;
      item.transformed_bounds=transformed_bounds(item.local_bounds,item.world_matrix);
      auto& row=plan.result.rows[plan.row(item.owner)];row.status=LottieStatus::vector_conversion;
      std::string kinds;
      for(const auto& id:chain)kinds+=(kinds.empty()?"":" + ")+std::string(deformer_kind_name(plan.document.find_bend(id)->kind));
      row.reason="Coherent "+kinds+" deformation animation; fixed source contour/segment/parameter correspondence. Spatial + temporal probe error <= "+
          number(plan.tolerances.geometry_pixels)+" output px; source modifier quality is unchanged.";
    } catch(const std::exception& error) {check(plan.stop);plan.block(chain.front(),error.what());}
  }
  for(const auto& [id,tracks]:plan.deformations) {
    const Uuid deformer{id};
    if(blocked(deformer))continue;
    if(!used.contains(id)) {plan.block(deformer,"Animated deformation has no reusable visible source paths in this export scope.");continue;}
    auto& row=plan.result.rows[plan.row(deformer)];row.status=LottieStatus::vector_conversion;
    row.reason="Export-only shared fitting schedule; emitted geometry and shape-key costs are charged to child paths.";
  }
}
} // namespace vecto::application::lottie_detail
