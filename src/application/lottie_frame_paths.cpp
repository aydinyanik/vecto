#include "lottie_frame_paths.hpp"
#include "lottie_internal.hpp"
#include "output_capture.hpp"
#include "../evaluation/animation_time_dependencies.hpp"
#include "../evaluation/dependency_index.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/particle_output.hpp"
#include "vecto/core/rope.hpp"
#include <map>
#include <stdexcept>

namespace vecto::application::lottie_detail {
namespace {
constexpr std::size_t max_frames=4096,max_layers=10000,max_path_bytes=128ULL*1024*1024;
bool time_varying(const Document& document) {
  return std::ranges::any_of(document.base_animation_tracks(),[](const auto& track){return track.enabled && !track.keys.empty();}) ||
      playback_has_time_dependencies(document) || !document.physics.fluids().empty();
}
bool active_modifier(const Document& document,const Uuid& id) {
  if(!document.find_bend(id) && !document.find_generate_modifier(id) && !document.find_boolean(id) && !document.find_blend(id))return false;
  if(document.object_of(id)->enabled)return true;
  return std::ranges::any_of(document.base_animation_tracks(),[&](const auto& track) {
    return track.owner==id && track.property==kNodeEnabled && track.enabled && !track.keys.empty();
  });
}
bool in_scope(const Planner& plan,const Uuid& id) {
  return active_modifier(plan.document,id) && in_subtree(plan.document,id,plan.result.root) && !plan.excluded_output(id) &&
      (plan.potential?*plan.potential:plan.document).effective_visibility(id);
}
bool ordinary_scope(const EvaluatedPaintScope& scope) {
  return scope.opacity==1 && (scope.blend_mode==BlendMode::normal || scope.blend_mode==BlendMode::pass_through) &&
      !scope.filter_layer && scope.filters.empty() && !scope.clip && !scope.shape_clip && !scope.depth_ordered_card;
}
void qualify(const EvaluatedScene& scene,std::size_t index) {
  const auto& item=scene.items[index];
  if(!item.path || item.image_pixels || !item.image_key.empty() || item.paint_raster || item.raster_warp || item.text_paint_plan || item.local_clip || item.local_clip_path ||
      item.filter_input || item.continuous_blend_owner || !item.appearance_layers.empty() || !item.style_program.empty() ||
      item.perspective_source_to_world || item.particle_batch || item.particle_paint)
    throw std::runtime_error("Frame-sampled topology requires ordinary vector paths without masks, images, effects or layered source paint.");
  for(const auto& scope:scene.paint_scopes)if(scope.begin<=index && index<scope.end && !ordinary_scope(scope))
    throw std::runtime_error("Frame-sampled topology requires opaque Normal/pass-through ancestor scopes without masks or effects.");
  if(!item.appearance_resolved && (item.color.alpha!=1 || item.stroke))
    throw std::runtime_error("Frame-sampled topology requires resolved opaque solid fill/stroke paint.");
  for(const auto& entry:item.appearance_program) {
    if(entry.color.alpha*entry.opacity==0)continue;
    if(entry.color.alpha*entry.opacity!=1 || entry.material.type!=FillMaterialType::solid || entry.blend_mode!=BlendMode::normal ||
        entry.blend_paint || entry.path_length_material || entry.material_mesh || entry.brush_family!=BrushFamily::none ||
        (entry.kind==AppearanceEntryKind::stroke && !outlined_stroke(entry) && (entry.stroke_alignment!=StrokeAlignment::center ||
         !entry.stroke_width_profile.empty() || entry.brush_coverage || !entry.brush_art.empty() || !entry.source_pressure_profile.empty())))
      throw std::runtime_error("Frame-sampled topology requires opaque solid paints and centered strokes (including evaluated width outlines); gradients, brushes and translucent coverage are not qualified.");
  }
}
bool same_items(const std::vector<DrawItem>& a,const std::vector<DrawItem>& b) {
  if(a.size()!=b.size())return false;
  for(std::size_t i=0;i<a.size();++i) {
    const auto& x=a[i];const auto& y=b[i];
    if(x.world_matrix!=y.world_matrix || x.transform!=y.transform || x.artboard_transform!=y.artboard_transform ||
        x.color!=y.color || x.appearance_resolved!=y.appearance_resolved || x.path->fill_rule!=y.path->fill_rule ||
        x.path->elements!=y.path->elements || !std::ranges::equal(x.appearance_program,y.appearance_program))return false;
  }
  return true;
}
// Put an initially empty result back at its hierarchy paint position, rather
// than appending it above its siblings. Existing scopes are remapped by membership.
void bind_frames(Planner& plan,EvaluatedScene& scene) {
  std::unordered_map<std::string,std::size_t> order;
  const auto visit=[&](auto&& self,const Uuid& id)->void {
    order.emplace(id.text(),order.size());
    if(const auto* children=plan.document.children_of(id))for(const auto& child:*children)self(self,child);
  };
  order.emplace(plan.result.artboard.text(),0);
  for(const auto& child:plan.document.find_artboard(plan.result.artboard)->children)visit(visit,child);
  std::map<std::size_t,std::vector<Uuid>> insertions;
  for(const auto& [id,frames]:plan.frame_paths) {
    if(std::ranges::none_of(frames.frames,[](const auto& f){return !f.items.empty();}))continue;
    const Uuid owner{id};std::size_t position=scene.items.size();
    for(std::size_t i=0;i<scene.items.size();++i)
      if(in_subtree(plan.document,scene.items[i].owner,owner) || order.at(scene.items[i].owner.text())>order.at(id)) {position=i;break;}
    insertions[position].push_back(owner);
  }
  for(auto& [position,owners]:insertions) {
    (void)position;
    std::ranges::sort(owners,[&](const auto& a,const auto& b){return order.at(a.text())<order.at(b.text());});
  }
  std::vector<DrawItem> items;
  std::vector<std::optional<std::size_t>> old_indices;
  for(std::size_t i=0;i<=scene.items.size();++i) {
    if(const auto found=insertions.find(i);found!=insertions.end())for(const auto& owner:found->second) {
      const auto& bounds=plan.frame_paths.at(owner.text()).bounds;
      DrawItem anchor;anchor.owner=anchor.source=owner;anchor.artboard_owner=plan.result.artboard;
      auto path=std::make_shared<CanonicalPath>();path->bounds=bounds;
      path->elements.push_back({PathVerb::move,{{{bounds.x,bounds.y},{},{}}}});
      anchor.path=std::move(path);anchor.local_bounds=anchor.transformed_bounds=anchor.visual_bounds=bounds;
      anchor.color={0,0,0,255};items.push_back(std::move(anchor));old_indices.push_back({});
    }
    if(i<scene.items.size() && !frame_path_owner(plan,scene.items[i].owner)) {
      items.push_back(scene.items[i]);old_indices.push_back(i);
    }
  }
  for(auto& scope:scene.paint_scopes) {
    std::size_t first=items.size(),last{};
    for(std::size_t i=0;i<items.size();++i) {
      const bool member=old_indices[i] ? scope.begin<=*old_indices[i] && *old_indices[i]<scope.end :
          in_subtree(plan.document,items[i].owner,scope.owner);
      if(member) {first=std::min(first,i);last=i+1;}
    }
    scope.begin=first;scope.end=std::max(first,last);
  }
  std::erase_if(scene.paint_scopes,[](const auto& scope){return scope.begin==scope.end;});
  scene.items.edit()=std::move(items);
}
}
bool frame_path_owner(const Planner& plan,const Uuid& id) {
  for(const auto& [root,frames]:plan.frame_paths) {
    (void)frames;
    if(in_subtree(plan.document,id,Uuid{root}))return true;
  }
  return false;
}
void request_frame_paths(Planner& plan,const Uuid& id) {
  for(auto parent=plan.document.parent_of(id);parent && *parent!=plan.result.artboard;parent=plan.document.parent_of(*parent))
    if(active_modifier(plan.document,*parent)) {
      request_frame_paths(plan,*parent);return;
    }
  if(frame_path_owner(plan,id))return;
  std::erase_if(plan.frame_paths,[&](const auto& pair){return in_subtree(plan.document,Uuid{pair.first},id);});
  plan.frame_paths.try_emplace(id.text());
  const auto mark=[&](auto&& self,const Uuid& node)->void {
    plan.sampled_owners.insert(node.text());
    if(const auto* children=plan.document.children_of(node))for(const auto& child:*children)self(self,child);
  };
  mark(mark,id);
  DependencyIndex dependencies;dependencies.sync(plan.document);
  for(const auto& track:plan.document.base_animation_tracks()) {
    const auto owners=animation_affected_owners(plan.document,track.owner);
    if(!owners.empty() && std::ranges::all_of(owners,[&](const auto& owner){return frame_path_owner(plan,owner);}))
      plan.accepted_tracks.insert(track.id.text());
    else if(plan.document.find_field(track.owner) || plan.document.find_effector(track.owner)) {
      // Non-rendering drivers can live outside the consuming hierarchy. Reuse
      // the evaluator's reference graph: their sampled effect is already in
      // these Final paths, while other consumers still qualify independently.
      NodeSet affected{owners};bool sampled{};
      dependencies.propagate(plan.document,affected,[&](const Uuid& consumer){sampled|=frame_path_owner(plan,consumer);});
      if(sampled)plan.accepted_tracks.insert(track.id.text());
    }
  }
}
void prepare_simulation_paths(Planner& plan) {
  const auto add=[&](const auto& tag) {
    const auto* board=plan.document.owning_artboard(tag.owner);
    if(!board || board->id!=plan.result.artboard || !in_subtree(plan.document,tag.owner,plan.result.root))return;
    const bool keyed=std::ranges::any_of(plan.document.base_animation_tracks(),[&](const auto& track) {
      return track.owner==tag.owner && track.enabled && !track.keys.empty() && track.property.ends_with(".enabled");
    });
    if(tag.enabled || keyed)request_frame_paths(plan,tag.owner);
  };
  for(const auto& fluid:plan.document.physics.fluids())add(fluid);
  for(const auto& body:plan.document.physics.rigid_bodies())add(body);
  for(const auto& rope:plan.document.physics.ropes())add(rope);
}
void prepare_modifier_paths(Planner& plan) {
  // Static Final output can retain the existing native paint converters. Only
  // time-varying output needs the stricter held-vector-frame representation.
  if(!time_varying(plan.document))return;
  // These have specialized compact animation converters. Every other generator
  // goes through Final evaluation, including unkeyed clocks/history and node graphs.
  // A failed specialized converter is retried through the same shared route below.
  for(const auto& generator:plan.document.generate_modifiers()) {
    if(!in_scope(plan,generator.id))continue;
    if(generator.kind!=GenerateModifierKind::trim && generator.kind!=GenerateModifierKind::cloner &&
        generator.kind!=GenerateModifierKind::packing)request_frame_paths(plan,generator.id);
  }
  for(const auto& blend:plan.document.blends())if(in_scope(plan,blend.id))request_frame_paths(plan,blend.id);
  const auto graphs=[&](auto&& self,const Uuid& id)->bool {
    const auto* object=plan.document.object_of(id);
    if(!object)return false;
    if(!object->node_graphs.empty())return true;
    return std::ranges::any_of(object->children,[&](const auto& child){return self(self,child);});
  };
  for(const auto& value:plan.document.bends())if(in_scope(plan,value.id) && graphs(graphs,value.id))request_frame_paths(plan,value.id);
  for(const auto& value:plan.document.booleans())if(in_scope(plan,value.id) && graphs(graphs,value.id))request_frame_paths(plan,value.id);
}
std::vector<Uuid> modifier_frame_fallbacks(const Planner& plan) {
  std::vector<Uuid> roots;
  const bool located_failure=std::ranges::any_of(plan.result.rows,[&](const auto& row) {
    return row.status==LottieStatus::blocked && row.source!=plan.result.artboard;
  });
  const auto add=[&](const Uuid& id) {
    if(in_scope(plan,id) && !frame_path_owner(plan,id) &&
        std::ranges::find(roots,id)==roots.end())roots.push_back(id);
  };
  for(const auto& row:plan.result.rows)if(row.status==LottieStatus::blocked) {
    bool found{};
    for(auto id=std::optional{row.source};id;id=plan.document.parent_of(*id))
      if(active_modifier(plan.document,*id)) {add(*id);found=true;}
    // A failure can be reported on a shared reference or on the composition
    // rather than its consuming owner. Retry the remaining modifier outputs;
    // their evaluated paint/geometry must still pass the ordinary qualification.
    const auto dependency=plan.dependencies.find(row.source.text());
    if(!found && ((row.source==plan.result.artboard && !located_failure) ||
        (dependency!=plan.dependencies.end() && dependency->second))) {
      for(const auto& value:plan.document.bends())add(value.id);
      for(const auto& value:plan.document.generate_modifiers())add(value.id);
      for(const auto& value:plan.document.booleans())add(value.id);
      for(const auto& value:plan.document.blends())add(value.id);
    }
  }
  return roots;
}
void convert_frame_paths(Planner& plan,const OutputSnapshot& captured,EvaluatedScene& scene) {
  if(plan.frame_paths.empty())return;
  const double first=plan.result.source_start,last=double(plan.result.source_end)+1;
  const auto count=time_varying(plan.document)?std::ceil(plan.result.output_frames()):1.;
  if(count>double(max_frames))throw std::runtime_error("Frame-sampled topology exceeds 4,096 samples; shorten the playback range or lower export FPS.");
  std::vector<double> times;
  for(std::size_t i=0;i<static_cast<std::size_t>(count);++i)times.push_back(first+double(i)*plan.result.source_fps/plan.result.fps);
  // Keep authored knots, including the destination of a Step segment whose next
  // segment is Linear/Bezier, even when the change falls between output frames.
  for(const auto& track:plan.document.base_animation_tracks())if(track.enabled)
    for(const auto& key:track.keys)if(key.frame>first && key.frame<last)times.push_back(key.frame);
  std::ranges::sort(times);times.erase(std::unique(times.begin(),times.end()),times.end());
  if(times.size()>max_frames)throw std::runtime_error("Frame-sampled topology exceeds 4,096 FPS/Step samples; shorten the playback range.");
  auto snapshot=captured;snapshot.document=plan.document;snapshot.simulation_replay=true;
  for(auto board:snapshot.document.artboards()) {board.transform={};if(!snapshot.document.replace_artboard(board))throw std::runtime_error("Cannot normalize vector-frame artboard");}
  RectangleEvaluator evaluator;evaluator.set_output_artboard(snapshot.artboard);evaluator.set_exclude_guides(true);
  evaluator.set_appearance_probe_renderer(plan.appearance_probe);
  evaluator.set_quality(EvaluationQuality::final);evaluator.set_output_fonts(snapshot.fonts);
  evaluator.set_data_tables(snapshot.data_tables, snapshot.document);
  (void)evaluator.set_view_scale(plan.result.scale);
  for(const auto& [key,pixels]:snapshot.images)evaluator.publish_image(snapshot.document,key,pixels);
  std::size_t retained_bytes{},layers{};
  std::unordered_set<std::string> bounded;
  for(std::size_t sample=0;sample<times.size();++sample) {
    check(plan.stop);
    auto evaluated=evaluate_complete_output_frame(evaluator,snapshot,times[sample],plan.stop);
    for(auto& item:evaluated.items)if(frame_path_owner(plan,item.owner)) {
      if(item.particle_paint)materialize_particle_paint(item);
      std::string reason;
      if(!resolve_boolean_result_paint(plan.document,item,reason)) {
        plan.block(item.owner,reason);throw std::runtime_error(reason);
      }
      if(!item.appearance_resolved && item.appearance_layers.empty()) {
        // Generated network edges can use the evaluator's simple DrawRole paint.
        // Match Final rendering, whose color comes from the item, not StrokeIntent.
        EvaluatedAppearanceEntry paint;paint.color=item.color;
        if(item.role==DrawRole::stroke && item.stroke) {
          paint.kind=AppearanceEntryKind::stroke;paint.stroke_width=item.stroke->width;paint.stroke_cap=item.stroke->cap;
        }
        item.appearance_program={std::move(paint)};item.appearance_resolved=true;
      }
    }
    expand_scopes(evaluated,plan.stop);
    ++plan.result.evaluated_samples;
    for(auto& [id,output]:plan.frame_paths) {
      PathFrame frame{times[sample],sample+1<times.size()?times[sample+1]:last,{}};
      for(std::size_t i=0;i<evaluated.items.size();++i) {
        const auto& item=evaluated.items[i];
        if(!item.paint_visible || !in_subtree(plan.document,item.owner,Uuid{id}) || (item.path && item.path->elements.empty()))continue;
        try {qualify(evaluated,i);}
        catch(const std::exception& error) {plan.block(item.owner,error.what());throw;}
        auto value=item;
        auto path=std::make_shared<CanonicalPath>();path->elements=item.path->elements;path->fill_rule=item.path->fill_rule;path->bounds=item.path->bounds;
        value.path=std::move(path);value.modifiers.clear();value.modifier_mappings.clear();value.composite_scopes.clear();
        value.owner=Uuid{id};value.source=value.owner;
        frame.items.push_back(std::move(value));
        output.bounds=bounded.insert(id).second?item.visual_bounds:united(output.bounds,item.visual_bounds);
      }
      if(!output.frames.empty() && same_items(output.frames.back().items,frame.items)) {output.frames.back().end=frame.end;continue;}
      layers+=frame.items.size();
      for(const auto& item:frame.items)retained_bytes+=item.path->elements.size()*sizeof(PathElement)+sizeof(DrawItem);
      if(layers>max_layers || retained_bytes>max_path_bytes)
        throw std::runtime_error("Frame-sampled topology exceeds 10,000 vector layers or 128 MiB retained path data; shorten the range or lower export FPS.");
      output.frames.push_back(std::move(frame));
    }
  }
  for(const auto& [id,output]:plan.frame_paths) {
    auto& row=plan.result.rows[plan.row(Uuid{id})];if(row.status==LottieStatus::blocked)continue;
    std::size_t emitted{};for(const auto& frame:output.frames)emitted+=frame.items.size();
    row.status=emitted?LottieStatus::vector_conversion:LottieStatus::not_in_output;
    row.reason=std::to_string(times.size())+" Final vector samples at "+number(plan.result.fps)+" FPS plus authored Step boundaries; "+
        std::to_string(emitted)+" time-bounded layers (identical consecutive frames shared). Empty frames, splits and merges are retained. "
        "Geometry and paint hold between samples; no cross-topology morph is invented. Source intent and simulation caches are unchanged.";
  }
  bind_frames(plan,scene);
}
} // namespace vecto::application::lottie_detail
