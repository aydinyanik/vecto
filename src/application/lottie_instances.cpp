#include "lottie_reuse.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/motion_bake.hpp"
#include <complex>
#include <limits>
#include <map>
#include <numbers>
#include <stdexcept>

// Economical Cloner/Packing occurrences (LOTTIE-005). Existing child/reference
// sources, occurrence identities and Fields are evaluated by the ordinary Final
// evaluator over the whole export range; each occurrence becomes per-instance
// transform/opacity tracks around geometry that compatible occurrences share.
namespace vecto::application::lottie_detail {
namespace {
constexpr double kSamplesPerFrame=4;
constexpr std::size_t kOccurrenceSampleBudget=4'000'000;
bool occurrence_host(const Document& document,const Uuid& id) {
  const auto* generate=document.find_generate_modifier(id);
  return generate && (generate->kind==GenerateModifierKind::cloner || generate->kind==GenerateModifierKind::packing);
}
EvaluatedAppearanceEntry normalized(EvaluatedAppearanceEntry entry) {
  entry.opacity=1;entry.color.alpha=1;entry.mapping_bounds={};entry.mapping_world={};return entry;
}
bool same_paint(const DrawItem& a,const DrawItem& b) {
  if(a.appearance_program.size()!=b.appearance_program.size())return false;
  for(std::size_t i=0;i<a.appearance_program.size();++i)
    if(!(normalized(a.appearance_program[i])==normalized(b.appearance_program[i])))return false;
  return true;
}
bool same_path(const DrawItem& a,const DrawItem& b) {return a.path==b.path || (a.path && b.path && *a.path==*b.path);}
// Linear-light coverage of an occurrence's paint. Several translucent paints
// would need per-paint opacity, which one shared asset cannot represent.
std::optional<double> coverage(const DrawItem& item) {
  const auto& program=item.appearance_program;
  if(program.size()==1)return program.front().opacity*program.front().color.alpha;
  for(const auto& entry:program)if(entry.opacity*entry.color.alpha!=1)return std::nullopt;
  return 1.;
}
std::string unsupported(const Document& document,const DrawItem& item) {
  if(!item.path || item.path->elements.empty())return "A sampled occurrence needs vector path geometry.";
  // Generators record themselves as modifiers; anything else processes geometry.
  if(std::ranges::any_of(item.modifiers,[&](const Uuid& id){return !occurrence_host(document,id);}))
    return "Occurrences processed after generation have unique per-occurrence geometry; they need dependency-aware conversion and are never merged.";
  if(!item.appearance_resolved || item.text_paint_plan || item.image_pixels || !item.image_key.empty() ||
      item.local_clip || item.local_clip_path || item.appearance_program.empty())
    return "Text, image, clipped or unresolved-paint occurrences are not qualified for sampled instance tracks.";
  for(const auto& entry:item.appearance_program)if(entry.material.type!=FillMaterialType::solid)
    return "Gradient occurrences are not qualified for sampled instance tracks yet.";
  if(!coverage(item))return "Translucent occurrences with several paints need per-paint linear-light opacity; not qualified.";
  return {};
}
AffineTransform world(const DrawItem& item) {
  return item.world_matrix==AffineTransform{}?compose(affine_from(item.artboard_transform),affine_from(item.transform)):item.world_matrix;
}
// Control hull plus the widest stroke/miter reach, in the occurrence's local space.
Rect local_rect(const DrawItem& item) {
  double x0=std::numeric_limits<double>::infinity(),y0=x0,x1=-x0,y1=-x0;
  for(const auto& element:item.path->elements) {
    const int count=element.verb==PathVerb::close?0:element.verb==PathVerb::cubic?3:element.verb==PathVerb::quadratic?2:1;
    for(int i=0;i<count;++i) {
      const auto p=element.points[std::size_t(i)];
      x0=std::min(x0,p.x);y0=std::min(y0,p.y);x1=std::max(x1,p.x);y1=std::max(y1,p.y);
    }
  }
  double pad{};
  for(const auto& entry:item.appearance_program)if(entry.kind==AppearanceEntryKind::stroke)
    pad=std::max(pad,entry.stroke_width*.5*std::max(2.,entry.miter_limit));
  return {x0-pad,y0-pad,x1-x0+2*pad,y1-y0+2*pad};
}
std::array<Point,4> corners(Rect r) {return {Point{r.x,r.y},{r.x+r.width,r.y},{r.x+r.width,r.y+r.height},{r.x,r.y+r.height}};}
Point apply(const AffineTransform& m,Point p) {return {m.a*p.x+m.c*p.y+m.tx,m.b*p.x+m.d*p.y+m.ty};}
// Lottie layer order: T(position) * R(rotation) * S(scale). The residual shear
// is measured, never silently dropped.
struct Pose {double x{},y{},rotation{},sx{},sy{},shear{};};
Pose pose(const AffineTransform& m,double previous) {
  double angle=std::atan2(m.b,m.a)*180/std::numbers::pi;
  angle+=360*std::round((previous-angle)/360);
  const double r=angle*std::numbers::pi/180,c=std::cos(r),s=std::sin(r);
  return {m.tx,m.ty,angle,std::hypot(m.a,m.b),-s*m.c+c*m.d,c*m.c+s*m.d};
}
AffineTransform matrix(double x,double y,double rotation,double sx,double sy) {
  const double r=rotation*std::numbers::pi/180,c=std::cos(r),s=std::sin(r);
  return {sx*c,sx*s,-sy*s,sy*c,x,y};
}
using Values=std::vector<std::array<double,3>>;
// Greedy longest linear spans on the sample grid: every grid sample between two
// retained keys stays within its component tolerance.
InstanceKeys fit(const std::vector<double>& frames,const Values& values,std::size_t dims,std::array<double,3> tolerance,std::stop_token stop) {
  const auto n=frames.size();InstanceKeys keys;
  const auto key=[&](std::size_t i){keys.push_back({frames[i],std::vector<double>(values[i].begin(),values[i].begin()+std::ptrdiff_t(dims))});};
  const auto near=[&](std::size_t m,const std::array<double,3>& v) {
    for(std::size_t k=0;k<dims;++k)if(std::abs(values[m][k]-v[k])>tolerance[k])return false;
    return true;
  };
  bool constant=true;for(std::size_t m=1;m<n && constant;++m)constant=near(m,values[0]);
  key(0);if(constant)return keys;
  const auto valid=[&](std::size_t a,std::size_t b) {
    for(auto m=a+1;m<b;++m) {
      const double t=(frames[m]-frames[a])/(frames[b]-frames[a]);std::array<double,3> v{};
      for(std::size_t k=0;k<dims;++k)v[k]=std::lerp(values[a][k],values[b][k],t);
      if(!near(m,v))return false;
    }
    return true;
  };
  for(std::size_t a=0;a+1<n;) {
    check(stop);auto b=a+1;
    while(b+1<n && valid(a,b+1))++b;
    key(b);a=b;
  }
  return keys;
}
double at(const InstanceKeys& keys,double frame,std::size_t k) {
  if(keys.size()==1 || frame<=keys.front().first)return keys.front().second[k];
  const auto next=std::ranges::upper_bound(keys,frame,{},&InstanceKeys::value_type::first);
  if(next==keys.end())return keys.back().second[k];
  const auto& a=*std::prev(next);const auto& b=*next;
  return std::lerp(a.second[k],b.second[k],(frame-a.first)/(b.first-a.first));
}
std::size_t stored(const InstanceKeys& keys) {return keys.size()>1?keys.size():0;}
struct Sampled {
  std::size_t item{};
  bool driven{};
  std::vector<AffineTransform> matrices;
  std::vector<double> coverage;
  // Driven occurrences: the item as first sampled, per-frame presence and the
  // [begin, end) source frames of this life after event splitting.
  std::optional<DrawItem> copy{};
  std::vector<char> present{};
  std::string host{};
  double begin{},end{};
};
// Fits a native Lottie Repeater to one static host's copies (`list`, paint order) and
// returns why it does not qualify. Copies are compared with the emitted first-copy layer
// transform (including its validated decimal rounding) at every corner of the geometry.
std::string fit_repeater(Planner& plan,const EvaluatedScene& scene,const std::vector<std::size_t>& indices,
    const std::vector<std::size_t>& list,const std::vector<Sampled>& tracks,const std::vector<InstanceTrack>& result,InstanceRepeater& r) {
  using Z=std::complex<double>;
  const auto n=list.size();
  if(indices.size()!=n)return "some copies are not qualified for shared instance tracks.";
  if(indices.back()-indices.front()+1!=n || std::ranges::any_of(scene.paint_scopes,[&](const auto& scope) {
    const auto inside=std::ranges::count_if(indices,[&](std::size_t i){return i>=scope.begin && i<scope.end;});
    return inside && std::size_t(inside)!=n;
  }))return "the copies are not contiguous in one paint scope.";
  const auto& first=result[list.front()];
  for(const auto t:list) {
    if(result[t].share!=first.share)return "the copies do not share one geometry and paint.";
    if(!result[t].color.empty())return "translucent copies keep per-occurrence opaque-equivalent colors.";
  }
  const auto back=inverse(tracks[list.front()].matrices.front());
  if(!back)return "the first copy has a singular transform.";
  const auto relative=[&](std::size_t k){return compose(*back,tracks[list[k]].matrices.front());};
  // Relative copy k: z^k (x - a) + a + k p. Two copies fix z and p (a = 0); a third fixes the anchor.
  const auto q1=relative(1);const Z z{q1.a,q1.b},t1{q1.tx,q1.ty};Z a{};
  if(n>2 && std::abs(1.-z)>1e-9) {const auto q2=relative(2);a=-(Z{q2.tx,q2.ty}-2.*t1)/((1.-z)*(1.-z));}
  const Z p=t1-a*(1.-z);
  r.step={p.real(),p.imag()};r.anchor={a.real(),a.imag()};r.rotation=std::arg(z)*180/std::numbers::pi;r.scale=std::abs(z);
  if(!(r.scale>1e-6) || !std::isfinite(r.step.x+r.step.y+r.anchor.x+r.anchor.y))return "the step transform is degenerate.";
  const double s=plan.result.scale;const auto o=plan.result.origin;const auto& d=first.decimals;
  const auto rounded=[](double v,int places){const double f=std::pow(10.,places);return std::round(v*f)/f;};
  const auto& scale=first.scale.front().second;
  const auto layer=matrix(rounded((first.x.front().second[0]-o.x)*s,d[0])/s+o.x,rounded((first.y.front().second[0]-o.y)*s,d[1])/s+o.y,
      rounded(first.rotation.front().second[0],d[2]),rounded(scale[0]*s*100,d[3])/(s*100),rounded(scale[1]*s*100,d[3])/(s*100));
  const auto& item=scene.items[tracks[list.front()].item];
  const auto local=local_rect(item);
  std::vector<Rect> bounds;
  for(std::size_t k=0;k<n;++k) {
    check(plan.stop);
    const Z zk=std::polar(std::pow(r.scale,double(k)),double(k)*r.rotation*std::numbers::pi/180);
    Rect box{};bool empty=true;
    for(const auto c:corners(local)) {
      const Z q=zk*(Z{c.x,c.y}-a)+a+double(k)*p;
      const auto u=apply(layer,{q.real(),q.imag()}),v=apply(tracks[list[k]].matrices.front(),c);
      r.error=std::max(r.error,std::hypot(u.x-v.x,u.y-v.y)*s);
      if(empty) {box={v.x,v.y,0,0};empty=false;}
      const double x0=std::min(box.x,v.x),y0=std::min(box.y,v.y);
      box={x0,y0,std::max(box.x+box.width,v.x)-x0,std::max(box.y+box.height,v.y)-y0};
    }
    bounds.push_back(box);
  }
  if(r.error>plan.tolerances.geometry_pixels*1.0001)
    return "the copies are not one translate/rotate/uniform-scale progression, the only form lottie-web and Skottie repeat alike (deviation "+
        number(r.error)+" px; limit "+number(plan.tolerances.geometry_pixels)+" px).";
  // Players may stack copies in another order than Vecto. One opaque paint or disjoint copies make order irrelevant.
  if(item.appearance_program.size()>1) {
    if(n>4096)return "more than 4,096 multi-paint copies cannot be checked for stacking-order independence.";
    for(std::size_t i=0;i<n;++i)for(auto j=i+1;j<n;++j) {
      const auto& u=bounds[i];const auto& v=bounds[j];
      if(u.x<v.x+v.width && v.x<u.x+u.width && u.y<v.y+v.height && v.y<u.y+u.height)
        return "overlapping copies with several paints depend on copy stacking order, which is not qualified across players.";
    }
  }
  r.members=list;
  return {};
}
}
std::string instance_key(const DrawItem& item) {
  auto key=item.owner.text()+'|'+std::to_string(item.instance_index)+'|'+std::to_string(item.instance_source_index)+'|'+item.source.text();
  for(const auto& occurrence:item.clone_occurrences)key+='|'+occurrence.cloner.text()+':'+occurrence.path;
  return key;
}
const InstanceTrack* Planner::instance(const DrawItem& item) const {
  if(!item.generated_instance || instance_lookup.empty())return nullptr;
  const auto found=instance_lookup.find(instance_key(item));
  return found==instance_lookup.end()?nullptr:&instances[found->second];
}
const std::vector<std::size_t>* Planner::instance_layers(const DrawItem& item) const {
  if(!item.generated_instance || instance_emission.empty())return nullptr;
  const auto found=instance_emission.find(instance_key(item));
  return found==instance_emission.end()?nullptr:&found->second;
}
void prepare_instances(Planner& plan) {
  for(const auto& generate:plan.document.generate_modifiers()) {
    check(plan.stop);
    if(!generate.enabled || !occurrence_host(plan.document,generate.id) || !plan.dependencies.contains(generate.id.text()) || frame_path_owner(plan,generate.id))continue;
    std::vector<Uuid> drivers{generate.id};
    const auto add=[&](const Uuid& id){if(!id.text().empty() && std::ranges::find(drivers,id)==drivers.end())drivers.push_back(id);};
    for(const auto& assignment:generate.cloner_effectors) {
      add(assignment.effector_id);
      if(const auto* effector=plan.document.find_effector(assignment.effector_id))for(const auto& field:effector->fields)add(field.field_id);
    }
    for(const auto& field:generate.field_assignments)add(field.field_id);
    if(generate.packing.scale_field)add(*generate.packing.scale_field);
    if(generate.packing.mask_field)add(*generate.packing.mask_field);
    bool driven=drivers.size()>1;
    for(const auto& track:plan.document.base_animation_tracks())driven|=track.enabled && !track.keys.empty() && track.owner==generate.id;
    if(!driven)continue;
    for(const auto& id:drivers)plan.sampled_owners.insert(id.text());
    plan.instance_hosts.emplace(generate.id.text(),std::move(drivers));
  }
}
namespace {
// Draw Order beyond the generator's own (or reversed) stacking can reorder sampled members.
bool sorted_draw_order(const Document& document,const Uuid& owner) {
  const auto* generate=document.find_generate_modifier(owner);
  if(!generate)return false;
  if(generate->draw_order!=GeneratedDrawOrder::automatic && generate->draw_order!=GeneratedDrawOrder::reverse)return true;
  return std::ranges::any_of(generate->cloner_effectors,[&](const EffectorAssignment& assignment) {
    const auto* effector=document.find_effector(assignment.effector_id);
    return effector && (effector->channels.draw_order!=0 || std::ranges::any_of(effector->fields,[](const FieldAssignment& layer) {
      return layer.enabled && layer.mode==FieldLayerMode::value && field_assignment_affects(layer,"effector.draw_order");
    }));
  });
}
}  // namespace
void convert_instances(Planner& plan,OutputSnapshot& snapshot,EvaluatedScene& scene) {
  std::map<std::string,std::vector<std::size_t>> groups;
  for(std::size_t i=0;i<scene.items.size();++i) {
    check(plan.stop);const auto& item=scene.items[i];
    if(item.paint_visible && item.generated_instance && occurrence_host(plan.document,item.owner))groups[item.owner.text()].push_back(i);
  }
  const auto involved=[](const DrawItem& item,const auto& visit) {
    visit(item.owner);for(const auto& occurrence:item.clone_occurrences)visit(occurrence.cloner);
  };
  std::unordered_set<std::string> covered,driven_owners;
  std::vector<Sampled> tracks;std::unordered_map<std::string,std::size_t> lookup;
  for(const auto& [owner,indices]:groups) {
    bool driven{};std::string reason;std::unordered_set<std::string> keys;
    for(const auto i:indices) {
      const auto& item=scene.items[i];
      involved(item,[&](const Uuid& id){driven|=plan.instance_hosts.contains(id.text());});
      if(reason.empty())reason=unsupported(plan.document,item);
      if(reason.empty() && !keys.insert(instance_key(item)).second)
        reason="Occurrences without a unique stable identity cannot be matched across samples.";
    }
    if(reason.empty() && plan.moves(Uuid{owner}))
      reason="Sampled occurrences below animated ancestors need hierarchy-aware instance tracks.";
    if(reason.empty() && driven && sorted_draw_order(plan.document,Uuid{owner}))
      reason="A sorting Draw Order or Effector Draw Order offsets can change the paint order over time; Lottie keeps one order per sampled generator.";
    if(reason.empty())for(const auto& scope:scene.paint_scopes) {
      const bool contains=std::ranges::any_of(indices,[&](std::size_t i){return i>=scope.begin && i<scope.end;});
      if(contains && (scope.opacity!=1 || scope.filter_layer || !scope.filters.empty() ||
          (scope.blend_mode!=BlendMode::normal && scope.blend_mode!=BlendMode::pass_through)))
        reason="Group opacity, filters or blending around occurrences need linear-light group qualification with sampled instance tracks.";
    }
    // Unqualified static occurrences keep the ordinary per-occurrence emission.
    if(!reason.empty()) {if(driven)plan.block(Uuid{owner},reason);continue;}
    for(const auto i:indices)involved(scene.items[i],[&](const Uuid& id){covered.insert(id.text());});
    // Driven occurrences are identified from the samples, not the capture frame.
    if(driven) {driven_owners.insert(owner);continue;}
    for(const auto i:indices) {lookup.emplace(instance_key(scene.items[i]),tracks.size());tracks.push_back({i,false,{},{}});}
  }
  for(const auto& [host,drivers]:plan.instance_hosts)if(!covered.contains(host))
    plan.block(Uuid{host},"Field/Effector-driven or animated occurrences must reach the output directly from this Cloner/Packing, not through another processor, to be sampled.");
  const auto blocked=[&]{return std::ranges::any_of(plan.result.rows,[](const auto& row){return row.status==LottieStatus::blocked;});};
  if((tracks.empty() && driven_owners.empty()) || blocked())return;
  const double start=plan.result.source_start,end=double(plan.result.source_end)+1;
  std::vector<double> frames;std::vector<bool> left_limit;
  // Driven host -> tracks in paint order. Hosts are ordered by id, not by first birth,
  // so a selective replay emits the same lives as a full sampling.
  std::map<std::string,std::vector<std::size_t>> order;
  if(!driven_owners.empty()) {
    // A fixed quarter-frame grid shared by every occurrence, plus authored key
    // times of the sampled drivers; Step keys add a left-limit probe.
    std::map<double,bool> grid;
    const auto count=std::size_t(std::ceil((end-start)*kSamplesPerFrame));
    for(std::size_t k=0;k<=count;++k)grid.emplace(std::lerp(start,end,double(k)/double(count)),false);
    for(const auto& [host,drivers]:plan.instance_hosts)for(const auto& track:plan.document.base_animation_tracks()) {
      if(!track.enabled || track.keys.empty() || std::ranges::find(drivers,track.owner)==drivers.end())continue;
      const bool step=std::ranges::any_of(track.keys,[](const auto& key){return key.interpolation==AnimationInterpolation::step;});
      std::set<double> events;animation_event_times(track,start,end,events,plan.stop);
      for(const auto frame:events)if(frame>start && frame<end) {
        grid.emplace(frame,false);if(step)grid.emplace(std::nextafter(frame,start),true);
      }
    }
    for(const auto& [frame,limit]:grid) {frames.push_back(frame);left_limit.push_back(limit);}
    std::size_t states{};for(const auto& [owner,indices]:groups)if(driven_owners.contains(owner))states+=indices.size()*frames.size();
    if(frames.size()>4*kMotionBakeFrameLimit || states>kOccurrenceSampleBudget) {
      for(const auto& owner:driven_owners)plan.block(Uuid{owner},"Sampled occurrences exceed the 4,000,000 occurrence-sample budget; shorten the range or reduce the count.");
      return;
    }
  }
  for(auto& track:tracks)if(!track.driven) {
    const auto& item=scene.items[track.item];track.matrices={world(item)};track.coverage={*coverage(item)};
  }
  // Branch-scoped selective reconversion: a driven host in an unchanged branch replays
  // its previous occurrences, sampled on an identical grid, in their paint order.
  std::unordered_set<std::string> replayed;
  if(plan.previous && plan.previous->occurrence_frames==frames && plan.previous->occurrence_limits==left_limit)
    for(const auto& owner:driven_owners)
      if(plan.previous->occurrences.contains(owner) && plan.unchanged.contains(plan.branch_of(Uuid{owner})))replayed.insert(owner);
  const auto statics=tracks.size();
  const auto counters=std::pair{plan.result.evaluated_samples,plan.result.instance_samples};
  for(const auto& owner:replayed)for(const auto& occurrence:plan.previous->occurrences.at(owner)) {
    order[owner].push_back(tracks.size());lookup.emplace(instance_key(occurrence.copy),tracks.size());
    tracks.push_back({std::numeric_limits<std::size_t>::max(),true,occurrence.matrices,occurrence.coverage,occurrence.copy,occurrence.present,owner});
  }
  // False when a host was blocked; `restart` when replayed tracks moved the budget crossing.
  bool restart{};
  const auto sample=[&]()->bool {
    RectangleEvaluator evaluator;evaluator.set_output_artboard(snapshot.artboard);evaluator.set_exclude_guides(true);
    evaluator.set_quality(EvaluationQuality::final);evaluator.set_output_fonts(snapshot.fonts);
    evaluator.set_data_tables(snapshot.data_tables, snapshot.document);
    (void)evaluator.set_view_scale(snapshot.size.scale);
    for(const auto& [key,pixels]:snapshot.images)evaluator.publish_image(snapshot.document,key,pixels);
    for(std::size_t f=0;f<frames.size();++f) {
      check(plan.stop);
      const auto evaluated=evaluator.evaluate_frame(snapshot.document,frames[f],snapshot.artboard);
      if(evaluated.warning)throw std::runtime_error(evaluated.warning->detail);
      if(!evaluated.scene || evaluated.scene->quality!=EvaluationQuality::final || evaluator.physics_pending())
        throw std::runtime_error("Final occurrence sampling did not complete");
      ++plan.result.evaluated_samples;++plan.result.instance_samples;
      // Occurrences are matched by stable identity. A new identity is a birth
      // (count/source change); its paint order follows its sampled predecessor.
      std::unordered_map<std::string,std::size_t> previous;
      for(const auto& item:evaluated.scene->items) {
        if(item.artboard_owner!=snapshot.artboard || !item.paint_visible || !item.generated_instance ||
            !driven_owners.contains(item.owner.text()) || replayed.contains(item.owner.text()))continue;
        if(item.stale)throw std::runtime_error("Stale artwork cannot be exported");
        const auto key=instance_key(item);auto found=lookup.find(key);
        if(found==lookup.end()) {
          if(const auto reason=unsupported(plan.document,item);!reason.empty()) {plan.block(item.owner,reason);return false;}
          if((tracks.size()+1)*frames.size()>kOccurrenceSampleBudget) {
            if(!replayed.empty()) {restart=true;return false;}
            plan.block(item.owner,"Sampled occurrences exceed the 4,000,000 occurrence-sample budget; shorten the range or reduce the count.");return false;
          }
          auto& list=order[item.owner.text()];
          const auto after=previous.find(item.owner.text());
          const auto at=after==previous.end()?list.begin():std::next(std::ranges::find(list,after->second));
          list.insert(at,tracks.size());
          found=lookup.emplace(key,tracks.size()).first;
          tracks.push_back({std::numeric_limits<std::size_t>::max(),true,std::vector<AffineTransform>(frames.size()),
              std::vector<double>(frames.size()),item,std::vector<char>(frames.size()),item.owner.text()});
        }
        auto& track=tracks[found->second];previous[item.owner.text()]=found->second;
        std::string reason;
        if(track.present[f])reason="Occurrences without a unique stable identity cannot be matched across samples.";
        else if(!same_path(item,*track.copy))
          reason="Occurrence geometry changes over time (per-occurrence deformation); unique animated geometry is never merged and is not qualified for sampled instances.";
        else if(!same_paint(item,*track.copy))
          reason="Occurrence paint changes over time beyond opacity (Field color, hue or tint); per-occurrence animated paint is not qualified.";
        else if(!coverage(item))reason="Translucent occurrences with several paints need per-paint linear-light opacity; not qualified.";
        if(!reason.empty()) {plan.block(item.owner,reason);return false;}
        track.present[f]=1;track.matrices[f]=world(item);track.coverage[f]=*coverage(item);
      }
    }
    return true;
  };
  if(!frames.empty()) {
    if(replayed.size()==driven_owners.size()) {
      // Every driven host replays: charge the samples as when they were taken.
      plan.result.evaluated_samples+=frames.size();plan.result.instance_samples+=frames.size();
    } else if(!sample()) {
      if(!restart)return;
      // Sample every host again so the budget fails exactly where a full run fails.
      tracks.resize(statics);order.clear();replayed.clear();lookup.clear();
      for(std::size_t t=0;t<statics;++t)lookup.emplace(instance_key(scene.items[tracks[t].item]),t);
      std::tie(plan.result.evaluated_samples,plan.result.instance_samples)=counters;
      if(!sample())return;
    }
    for(const auto& owner:replayed) {++plan.result.reused_results;plan.result.rows[plan.row(Uuid{owner})].reused=true;}
    std::size_t samples{};for(const auto& [host,list]:order)samples+=list.size()*frames.size();
    if(samples<=kReusableOccurrenceSamples) {
      auto& record=*plan.record;record.occurrence_frames=frames;record.occurrence_limits=left_limit;
      for(const auto& owner:driven_owners) {
        auto& list=record.occurrences[owner];
        if(const auto found=order.find(owner);found!=order.end())for(const auto t:found->second)
          list.push_back({*tracks[t].copy,tracks[t].matrices,tracks[t].coverage,tracks[t].present});
      }
    }
  }
  const double scale=plan.result.scale,tolerance=plan.tolerances.geometry_pixels/scale;
  const auto background=color_in_space(scene.artboard_color,ColorSpace::linear_srgb);
  // Lives (LOTTIE-006): each driven identity splits at births/deaths (count or
  // source changes) and at Step-key jumps into [begin, end) spans, one layer
  // each. Presence may change only across a Step key's left-limit probe pair.
  std::unordered_set<std::string> event_hosts;std::set<double> event_times;
  {
    std::vector<Sampled> lives;
    for(auto& t:tracks)if(!t.driven)lives.push_back(std::move(t));
    for(const auto& [host,list]:order)for(const auto index:list) {
      auto& t=tracks[index];const auto rect=local_rect(*t.copy);
      const auto jump=[&](std::size_t a,std::size_t b) {
        if(std::abs(t.coverage[a]-t.coverage[b])>plan.tolerances.temporal_color_channel)return true;
        return std::ranges::any_of(corners(rect),[&](Point p) {
          const auto u=apply(t.matrices[a],p),v=apply(t.matrices[b],p);return std::hypot(u.x-v.x,u.y-v.y)>tolerance;
        });
      };
      std::optional<Sampled> life;
      const auto open=[&](std::size_t j) {
        life=Sampled{t.item,true,t.matrices,t.coverage,t.copy,std::vector<char>(frames.size()),host,frames[j],end};
      };
      const auto close=[&](double at) {
        life->end=at;if(life->begin!=start || at!=end)event_hosts.insert(host);
        lives.push_back(std::move(*life));life.reset();
      };
      const auto between=[&] {
        plan.block(Uuid{host},"Occurrence count/source changes between Step keys (Field-driven masks or interpolated counts) "
            "need located event times; they are not qualified.");
      };
      for(std::size_t j=0;j<frames.size();++j) {
        check(plan.stop);const bool paired=j>0 && left_limit[j-1];
        if(!t.present[j]) {
          if(life) {if(!paired) {between();return;} event_times.insert(frames[j]);close(frames[j]);}
          continue;
        }
        if(!life) {
          if(j>0 && !paired) {between();return;}
          if(j>0)event_times.insert(frames[j]);
          open(j);
        } else if(paired && jump(j-1,j)) {event_times.insert(frames[j]);close(frames[j]);open(j);}
        life->present[j]=1;
      }
      if(life)close(end);
    }
    tracks=std::move(lives);
  }
  std::vector<InstanceTrack> result;result.reserve(tracks.size());
  std::vector<double> minimum_scale;
  // Unqualified static owners keep the ordinary per-occurrence emission.
  std::unordered_set<std::string> fallback;
  const auto reject=[&](const DrawItem& item,bool driven,const std::string& reason) {
    if(driven)plan.block(item.owner,reason);else fallback.insert(item.owner.text());
    result.emplace_back();minimum_scale.push_back(1);return driven;
  };
  for(auto& sampled:tracks) {
    check(plan.stop);
    const auto& item=sampled.copy?*sampled.copy:scene.items[sampled.item];
    // Left-limit probes leave the grid, except as a life's final key before its event.
    std::vector<double> times;std::vector<AffineTransform> matrices;std::vector<double> alpha;
    for(std::size_t j=0;j<sampled.matrices.size();++j) {
      if(sampled.driven && (!sampled.present[j] || (left_limit[j] && j+1<sampled.present.size() && sampled.present[j+1])))continue;
      times.push_back(sampled.driven?frames[j]:start);matrices.push_back(sampled.matrices[j]);alpha.push_back(sampled.coverage[j]);
    }
    const auto local=local_rect(item);
    const double ex=std::max(std::abs(local.x),std::abs(local.x+local.width)),ey=std::max(std::abs(local.y),std::abs(local.y+local.height));
    Values translation(times.size()),rotation(times.size()),scales(times.size());
    double previous{},largest{},smallest=std::numeric_limits<double>::infinity(),shear{};
    for(std::size_t j=0;j<times.size();++j) {
      const auto p=pose(matrices[j],previous);previous=p.rotation;
      translation[j]={p.x,p.y,0};rotation[j]={p.rotation,0,0};scales[j]={p.sx,p.sy,0};
      largest=std::max({largest,std::abs(p.sx),std::abs(p.sy)});
      if(std::min(std::abs(p.sx),std::abs(p.sy))>1e-9)smallest=std::min({smallest,std::abs(p.sx),std::abs(p.sy)});
      shear=std::max(shear,std::abs(p.shear)*ey);
    }
    if(shear>tolerance/8) {
      if(reject(item,sampled.driven,"Occurrence transforms with shear (nonuniform scale in a rotated frame) are not qualified for sampled instance tracks."))return;
      continue;
    }
    const double reach=std::hypot(ex,ey)*largest,big=std::numeric_limits<double>::max();
    InstanceTrack track;
    Values xs(times.size()),ys(times.size());
    for(std::size_t j=0;j<times.size();++j) {xs[j]={translation[j][0],0,0};ys[j]={translation[j][1],0,0};}
    track.x=fit(times,xs,1,{tolerance/4},plan.stop);track.y=fit(times,ys,1,{tolerance/4},plan.stop);
    track.rotation=fit(times,rotation,1,{reach>1e-12?tolerance/4/reach*180/std::numbers::pi:big},plan.stop);
    track.scale=fit(times,scales,2,{ex>1e-12?tolerance/8/ex:big,ey>1e-12?tolerance/8/ey:big},plan.stop);
    if(std::ranges::any_of(alpha,[](double a){return a<1-1e-9;})) {
      // Vecto composites occurrence opacity in linear light. The opaque artboard
      // backdrop (qualified later) makes the sRGB result an exact opaque color.
      auto paint=item.appearance_program.front().color;paint.alpha=1;paint=color_in_space(paint,ColorSpace::linear_srgb);
      Values colors(times.size());
      for(std::size_t j=0;j<times.size();++j) {
        const double a=std::clamp(alpha[j],0.,1.);
        Color mixed{paint.red*a+background.red*(1-a),paint.green*a+background.green*(1-a),paint.blue*a+background.blue*(1-a),1.,ColorSpace::linear_srgb};
        mixed=lottie_srgb(mixed,plan.result);colors[j]={mixed.red,mixed.green,mixed.blue};
      }
      const double limit=plan.tolerances.temporal_color_channel;
      track.color=fit(times,colors,3,{limit-5e-5,limit-5e-5,limit-5e-5},plan.stop); // 4-decimal rounding
      for(std::size_t j=0;j<times.size();++j)for(std::size_t k=0;k<3;++k)
        plan.result.color_channel_probe_error=std::max(plan.result.color_channel_probe_error,std::abs(at(track.color,times[j],k)-colors[j][k])+5e-5);
    }
    track.keys=stored(track.x)+stored(track.y)+stored(track.rotation)+stored(track.scale)+stored(track.color);
    // Validated precision reduction: each emitted component rounds within 1/16 of
    // the pixel budget; the rounding bounds join the measured probe error.
    const double budget=plan.tolerances.geometry_pixels/16,reach_px=reach*scale,extent=std::max(ex,ey);
    const auto places=[](double step){return std::clamp(int(std::ceil(-std::log10(step))),0,8);};
    track.decimals={places(budget),places(budget),reach_px>1e-12?places(budget/reach_px*180/std::numbers::pi):0,
        extent>1e-12?places(budget*100/extent):0,4};
    const double rounding=.5*std::pow(10.,-track.decimals[0])*std::numbers::sqrt2+
        (reach_px>1e-12?reach_px*.5*std::pow(10.,-track.decimals[2])*std::numbers::pi/180:0)+
        .5*std::pow(10.,-track.decimals[3])/100*extent*std::numbers::sqrt2;
    bool first=true;double error{};
    for(std::size_t j=0;j<times.size();++j) {
      const auto t=times[j];
      const auto fitted=matrix(at(track.x,t,0),at(track.y,t,0),at(track.rotation,t,0),at(track.scale,t,0),at(track.scale,t,1));
      for(const auto p:corners(local)) {
        const auto a=apply(matrices[j],p),b=apply(fitted,p);error=std::max(error,std::hypot(a.x-b.x,a.y-b.y)*scale);
        if(first) {track.bounds={a.x,a.y,0,0};first=false;}
        const double x0=std::min(track.bounds.x,a.x),y0=std::min(track.bounds.y,a.y);
        track.bounds={x0,y0,std::max(track.bounds.x+track.bounds.width,a.x)-x0,std::max(track.bounds.y+track.bounds.height,a.y)-y0};
      }
    }
    error+=rounding;
    if(error>plan.tolerances.geometry_pixels*1.0001) {
      if(reject(item,sampled.driven,"Sampled occurrence tracks exceed the "+number(plan.tolerances.geometry_pixels)+" px probe tolerance."))return;
      continue;
    }
    plan.result.instance_probe_error=std::max(plan.result.instance_probe_error,error);
    const double guard=tolerance+2/scale;
    track.bounds={track.bounds.x-guard,track.bounds.y-guard,track.bounds.width+2*guard,track.bounds.height+2*guard};
    track.host_bounds=track.bounds;
    track.owner=item.owner;
    track.label=std::string(plan.document.name_of(item.owner))+" #"+
        (item.clone_occurrences.empty()?std::to_string(item.instance_index):item.clone_occurrences.front().path);
    if(sampled.driven && (sampled.begin!=start || sampled.end!=end))track.life=std::pair{sampled.begin,sampled.end};
    result.push_back(std::move(track));minimum_scale.push_back(smallest);
  }
  if(!fallback.empty()) {
    std::vector<Sampled> kept;std::vector<InstanceTrack> kept_tracks;std::vector<double> kept_scale;lookup.clear();
    for(std::size_t t=0;t<tracks.size();++t) {
      if(!tracks[t].driven && fallback.contains(scene.items[tracks[t].item].owner.text()))continue;
      kept.push_back(std::move(tracks[t]));kept_tracks.push_back(std::move(result[t]));kept_scale.push_back(minimum_scale[t]);
    }
    tracks=std::move(kept);result=std::move(kept_tracks);minimum_scale=std::move(kept_scale);
    if(tracks.empty())return;
  }
  // Share classes: identical local geometry and normalized opaque paint.
  std::vector<InstanceClass> classes;
  for(std::size_t t=0;t<tracks.size();++t) {
    check(plan.stop);
    const auto& item=tracks[t].copy?*tracks[t].copy:scene.items[tracks[t].item];
    auto found=std::ranges::find_if(classes,[&](const InstanceClass& c){return same_path(c.item,item) && same_paint(c.item,item);});
    if(found==classes.end()) {
      InstanceClass value;value.item=item;value.owner=item.owner;
      value.source=item.source.text().empty()?item.owner:item.source;value.local=local_rect(item);
      for(auto& entry:value.item.appearance_program)entry=normalized(entry);
      value.item.world_matrix={};value.item.modifiers.clear();
      classes.push_back(std::move(value));found=std::prev(classes.end());
    }
    ++found->members;result[t].share=std::size_t(found-classes.begin());
    // Precomposition content is clipped to its size: guard antialiasing at the
    // smallest occurrence scale (bounded for vanishing occurrences).
    const double guard=std::min(1e4,2/(scale*std::max(1e-3,std::isfinite(minimum_scale[t])?minimum_scale[t]:1.)));
    auto& local=found->local;const auto base=local_rect(item);
    const double x0=std::min(local.x,base.x-guard),y0=std::min(local.y,base.y-guard);
    local={x0,y0,std::max(local.x+local.width,base.x+base.width+guard)-x0,std::max(local.y+local.height,base.y+base.height+guard)-y0};
  }
  // Identity lookup (bounds/opacity) and emission positions. An event host emits
  // every life at its first capture-frame item, keeping one contiguous paint order.
  lookup.clear();std::unordered_map<std::string,std::vector<std::size_t>> emission;
  std::map<std::string,std::vector<std::size_t>> host_tracks;
  for(std::size_t t=0;t<tracks.size();++t) {
    if(tracks[t].driven) {host_tracks[tracks[t].host].push_back(t);continue;}
    const auto key=instance_key(scene.items[tracks[t].item]);lookup.emplace(key,t);emission[key]={t};
  }
  for(const auto& [host,list]:host_tracks) {
    const auto& base=groups.at(host);
    if(!event_hosts.contains(host)) {
      for(const auto t:list) {const auto key=instance_key(*tracks[t].copy);lookup.emplace(key,t);emission[key]={t};}
      if(std::ranges::any_of(base,[&](std::size_t i){return !lookup.contains(instance_key(scene.items[i]));})) {
        plan.block(Uuid{host},"A capture-frame occurrence was never sampled; place the playhead inside the export range.");return;
      }
      continue;
    }
    const bool split=base.back()-base.front()+1!=base.size() || std::ranges::any_of(scene.paint_scopes,[&](const auto& scope) {
      const auto inside=std::ranges::count_if(base,[&](std::size_t i){return i>=scope.begin && i<scope.end;});
      return inside && std::size_t(inside)!=base.size();
    });
    if(split) {plan.block(Uuid{host},"Occurrence lifetime events need the host's occurrences in one contiguous paint scope.");return;}
    auto bounds=result[list.front()].bounds;std::set<std::string> identities;std::set<double> host_events;
    for(const auto t:list) {
      const auto& b=result[t].bounds;const double x=std::min(bounds.x,b.x),y=std::min(bounds.y,b.y);
      bounds={x,y,std::max(bounds.x+bounds.width,b.x+b.width)-x,std::max(bounds.y+bounds.height,b.y+b.height)-y};
      identities.insert(instance_key(*tracks[t].copy));
      for(const double e:{tracks[t].begin,tracks[t].end})if(e!=start && e!=end)host_events.insert(e);
    }
    std::string times;for(const auto e:host_events)times+=(times.empty()?"":", ")+number(plan.result.output_frame(e));
    // Conservative whole-range bounds of all lives for range/scope bounds.
    for(const auto t:list)result[t].host_bounds=bounds;
    for(std::size_t k=0;k<base.size();++k) {
      const auto key=instance_key(scene.items[base[k]]);lookup[key]=list.front();emission[key]=k?std::vector<std::size_t>{}:list;
    }
    plan.result.topology_layers+=list.size();
    auto& row=plan.result.rows[plan.row(Uuid{host})];
    row.reason+=(row.reason.empty()?"":" ")+std::string("Occurrence count/source/Step events at output frames ")+times+": "+
        std::to_string(list.size())+" occurrence lives as time-bounded layers (+"+std::to_string(list.size()-identities.size())+
        " beyond "+std::to_string(identities.size())+" stable identities).";
  }
  // Native Lottie Repeater (LOTTIE-005): one layer per static host whose copies qualify.
  std::map<std::string,std::vector<std::size_t>> static_hosts;
  for(std::size_t t=0;t<tracks.size();++t)if(!tracks[t].driven)static_hosts[scene.items[tracks[t].item].owner.text()].push_back(t);
  std::unordered_map<std::size_t,InstanceRepeater> repeaters;
  for(const auto& [host,list]:static_hosts) {
    if(list.size()<2)continue;
    InstanceRepeater repeater;
    if(const auto reason=fit_repeater(plan,scene,groups.at(host),list,tracks,result,repeater);!reason.empty()) {
      auto& row=plan.result.rows[plan.row(Uuid{host})];const auto note="Per-occurrence layers, no native Repeater: "+reason;
      if(row.reason.find(note)==std::string::npos)row.reason+=(row.reason.empty()?"":" ")+note;
      continue;
    }
    plan.result.instance_probe_error=std::max(plan.result.instance_probe_error,repeater.error);
    for(const auto t:list) {
      const auto key=instance_key(scene.items[tracks[t].item]);repeater.keys.push_back(key);
      if(t!=list.front())emission[key].clear();
    }
    repeaters.emplace(list.front(),std::move(repeater));
  }
  plan.instance_repeaters=std::move(repeaters);
  for(const auto e:event_times)plan.result.topology_events.push_back(e);
  std::ranges::sort(plan.result.topology_events);
  plan.instances=std::move(result);plan.instance_classes=std::move(classes);plan.instance_lookup=std::move(lookup);
  plan.instance_emission=std::move(emission);
  plan.result.instance_occurrences=plan.instances.size();
}
} // namespace vecto::application::lottie_detail
