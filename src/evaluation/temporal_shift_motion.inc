// Transform-only native artwork can be reconstructed continuously from one
// pre-FX raster. Compile only its authored transform chain; never evaluate a
// document or rasterize a pose for each time-map value.
struct TemporalTransformNode {
  Uuid id;
  TransformIntent base;
  std::array<const AnimationTrack*,7> tracks{};
};
constexpr std::array temporal_transform_properties{kTransformPositionX,kTransformPositionY,
    kTransformRotation,kTransformScaleX,kTransformScaleY,kTransformOriginX,kTransformOriginY};

bool temporal_transform_source(const Document& document, const EchoRequest& request,
                               std::vector<TemporalTransformNode>& nodes,
                               std::array<const AnimationTrack*,2>* dimensions = nullptr) {
  // A graph on another object can drive this owner or its ancestors at source time.
  // The keyed-only program cannot reconstruct those writes.
  if (document.has_node_graphs()) return false;
  const auto& item=*request.owner;
  if (request.filter_scope || !item.path || item.generated_instance || item.filter_input || item.image_pixels ||
      !item.modifiers.empty() || !item.appearance_layers.empty() || item.local_clip || item.local_clip_path ||
      item.perspective_source_item || (!item.source.empty() && item.source!=item.owner) ||
      (!document.find_primitive(item.owner))) return false;
  const auto local_paint=[&](const auto& entry) {
    // Vector coverage samples paint in its own coordinate space. Raster reuse
    // still requires paint that is invariant under the sampled transform.
    const bool paint=dimensions ? entry.material.type!=FillMaterialType::sdf_gradient &&
        entry.material.type!=FillMaterialType::curvature &&
        entry.material.type!=FillMaterialType::thickness && !entry.material.sampling
                                : entry.material.type==FillMaterialType::solid;
    return paint && !entry.blend_paint && !entry.path_length_material && !entry.material_mesh &&
        !entry.brush_enabled && !entry.perspective_stroke && entry.stroke_width_modulations.empty();
  };
  if (!std::ranges::all_of(item.appearance_program,local_paint)) return false;
  std::vector<Uuid> definitions;
  bool found{};
  for (const auto& style:item.style_program) {
    definitions.push_back(style.definition);
    if (!std::ranges::all_of(style.entries,local_paint)) return false;
    for (const auto& fx:style.effects) {
      if (fx.effect==request.effect->effect && fx.tag==request.effect->tag) {found=true;break;}
      const auto& input = request.effect->fx_graph_input;
      if (input && request.effect->group==fx.effect) {
        // An FX Graph member: only the nodes feeding it count (fx-graph.md, section 16).
        if (!fx_graph_input_unfiltered(*input)) return false;
        found=true;
        break;
      }
      if (fx.enabled) return false; // Earlier effects may depend on world space/time.
    }
    if (found) break;
  }
  if (!found) return false;
  for (std::optional<Uuid> id=item.owner;id;id=document.parent_of(*id)) {
    const auto* object=document.object_of(*id);
    if (!object || !object->node_graphs.empty() || nodes.size()>=64) return false;
    if (*id!=item.owner && !document.find_group(*id)) return false;
    if (const auto* group=document.find_group(*id);group && (group->layout || group->recording)) return false;
    if (std::ranges::any_of(document.attachments.attachment_tags(),[&](const auto& tag) {return tag.owner==*id;}) ||
        std::ranges::any_of(document.physics.rigid_bodies(),[&](const auto& body) {return body.enabled && body.owner==*id;})) return false;
    nodes.push_back({*id,object->transform,{}});
  }
  const auto* board=document.owning_artboard(item.owner);if (!board) return false;
  nodes.push_back({board->id,board->transform,{}});
  const auto effect_prefix=effect_animation_property(request.effect->effect,"");
  for (const auto& track:document.composed_read_animation_tracks()) {
    if (!track.enabled || track.keys.empty()) continue;
    const auto node=std::ranges::find(nodes,track.owner,&TemporalTransformNode::id);
    if (node!=nodes.end()) {
      // This path reads one track per channel; a layered channel needs real source-time images.
      if (document.animation_layer_holding_track(track.id)) return false;
      if (dimensions && track.owner==item.owner && (track.property=="primitive.width" || track.property=="primitive.height")) {
        (*dimensions)[track.property=="primitive.width"?0:1]=&track;continue;
      }
      const auto property=std::ranges::find(temporal_transform_properties,track.property);
      if (property==temporal_transform_properties.end()) return false;
      node->tracks[std::size_t(property-temporal_transform_properties.begin())]=&track;
    } else if (std::ranges::find(definitions,track.owner)!=definitions.end() && !track.property.starts_with(effect_prefix)) {
      return false; // Animated appearance needs actual source-time images.
    }
  }
  return true;
}

struct TemporalMotionPoint {
  EvaluatedTemporalTransform sample;
  double rotation_activity{};
  std::shared_ptr<const TemporalCubics> curves;
};
std::optional<TemporalMotionPoint> temporal_transform_at(const std::vector<TemporalTransformNode>& nodes,
    AffineTransform to_owner,double frame) {
  AffineTransform world;double activity{};
  for (auto node=nodes.rbegin();node!=nodes.rend();++node) {
    auto transform=node->base;
    const std::array values{&transform.position.x,&transform.position.y,&transform.rotation,
        &transform.scale.x,&transform.scale.y,&transform.origin.x,&transform.origin.y};
    for (std::size_t i=0;i<values.size();++i) if (node->tracks[i]) {
      const auto value=sample_track(*node->tracks[i],frame);
      const auto* number=value?std::get_if<double>(&*value):nullptr;
      if (!number || !std::isfinite(*number)) return {};
      *values[i]=*number;transform.affine.reset();
    }
    activity+=std::abs(transform.rotation);
    world=compose(world,affine_from(transform));
  }
  const auto relative=compose(to_owner,world);
  if (!inverse(relative)) return {};
  return TemporalMotionPoint{{frame,relative},activity,{}};
}

#include "temporal_shift_curve.inc"

bool prepare_temporal_motion(const Document& document,const EchoRequest& request,
    const std::vector<double>& times,EvaluationQuality quality,double view_scale) {
  std::vector<TemporalTransformNode> nodes;
  auto curve=temporal_curve_source(document,request,nodes);
  if (curve && !curve->primitive) {
    curve->fixed_curves=temporal_cubics(*curve->input->path,curve->round_joins);
    if (!curve->fixed_curves) curve.reset();
  }
  if (!curve) {
    nodes.clear();
    if (!temporal_transform_source(document,request,nodes)) return false;
  }
  const auto to_owner=inverse(request.owner->world_matrix);if (!to_owner) return false;
  const auto current=temporal_transform_at(nodes,*to_owner,request.effect->temporal_frame);
  if (!current) return false;
  const auto& m=current->sample.to_owner;
  if (std::abs(m.a-1)+std::abs(m.d-1)+std::abs(m.b)+std::abs(m.c)+std::abs(m.tx)+std::abs(m.ty)>1.e-6) return false;
  const auto input=motion_blur_input_bounds(request);if (input.empty()) return false;
  const std::array<Point,4> corners{{{input.x,input.y},{input.x+input.width,input.y},
      {input.x,input.y+input.height},{input.x+input.width,input.y+input.height}}};
  const auto& world=request.owner->world_matrix;
  const double pixels_per_unit=std::max(1.e-6,view_scale*std::max(std::hypot(world.a,world.b),std::hypot(world.c,world.d)));
  const double tolerance=(quality==EvaluationQuality::interactive?.4:quality==EvaluationQuality::preview?.2:.08)/pixels_per_unit;
  const auto sample=[&](double time) {
    auto point=temporal_transform_at(nodes,*to_owner,time);
    if (point && curve && !sample_temporal_curve(*curve,*point)) point.reset();
    return point;
  };
  struct Segment {TemporalMotionPoint a,b,middle;double error{};};
  bool valid=true;
  const auto segment=[&](TemporalMotionPoint a,TemporalMotionPoint b) {
    Segment result{a,b,a};
    if (curve && a.curves->size()!=b.curves->size()) {valid=false;return result;}
    if (b.sample.frame-a.sample.frame<1.e-6) return result; // Preserve Step boundaries.
    double min_activity=std::min(a.rotation_activity,b.rotation_activity),max_activity=std::max(a.rotation_activity,b.rotation_activity);
    for (const double fraction:{.25,.5,.75}) {
      const auto actual=sample(std::lerp(a.sample.frame,b.sample.frame,fraction));
      if (!actual) {valid=false;return result;}
      if (curve && (actual->curves->size()!=a.curves->size() || b.curves->size()!=a.curves->size())) {valid=false;return result;}
      if (fraction==.5) result.middle=*actual;
      min_activity=std::min(min_activity,actual->rotation_activity);max_activity=std::max(max_activity,actual->rotation_activity);
      const auto compare=[&](Point pa,Point pb,Point pc) {
        const auto p=transform_point(a.sample.to_owner,pa),q=transform_point(b.sample.to_owner,pb);
        const auto r=transform_point(actual->sample.to_owner,pc);
        result.error=std::max(result.error,std::hypot(r.x-std::lerp(p.x,q.x,fraction),r.y-std::lerp(p.y,q.y,fraction)));
      };
      if (curve) for (std::size_t i=0;i<a.curves->size();++i) for (std::size_t p=0;p<4;++p)
        compare((*a.curves)[i][p],(*b.curves)[i][p],(*actual->curves)[i][p]);
      else for (const auto corner:corners) compare(corner,corner,corner);
    }
    result.error=std::max(result.error,(max_activity-min_activity)/45*tolerance);
    return result;
  };
  std::vector<TemporalMotionPoint> seeds;
  for (const auto time:times) {const auto point=sample(time);if (!point) return false;seeds.push_back(*point);}
  if (seeds.empty()) return false;
  const auto limit=curve ? std::min(temporal_transform_capacity,std::size_t(131072)/(4*seeds.front().curves->size())) : temporal_transform_capacity;
  if (seeds.size()>limit) return false;
  std::vector<Segment> segments;segments.reserve(temporal_transform_capacity-1);
  for (std::size_t i=1;i<seeds.size();++i) segments.push_back(segment(seeds[i-1],seeds[i]));
  while (valid && segments.size()+1<limit && !segments.empty()) {
    const auto largest=std::ranges::max_element(segments,{},&Segment::error);
    if (largest->error<=tolerance) break;
    const auto old=*largest;
    *largest=segment(old.a,old.middle);
    segments.push_back(segment(old.middle,old.b));
  }
  if (!valid) return false;
  auto& effect=*request.effect;
  std::vector<TemporalMotionPoint> points{seeds.front()};
  for (const auto& interval:segments) points.push_back(interval.b);
  std::ranges::sort(points,{},[](const auto& p) {return p.sample.frame;});
  for (const auto& point:points) effect.temporal_motion.push_back(point.sample);
  if (curve) {
    bind_temporal_curve(*curve,points,effect,tolerance);
    return true;
  }
  effect.temporal_motion_bounds=input;
  for (const auto& pose:effect.temporal_motion)
    effect.temporal_motion_bounds=united(effect.temporal_motion_bounds,transformed_bounds(input,pose.to_owner));
  effect.temporal_motion_bounds=padded(effect.temporal_motion_bounds,tolerance);
  return true;
}
