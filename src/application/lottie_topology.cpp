#include "lottie_reuse.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/motion_bake.hpp"
#include <array>
#include <limits>
#include <map>
#include <stdexcept>

// Explicit Boolean topology events (LOTTIE-006). Moving operands of an outermost
// Boolean are sampled through the ordinary Final evaluator. Contour count/segment
// changes are located as fractional event times; each constant-topology span
// becomes one time-bounded layer whose contours keep nearest-vertex slot identity
// and probe-validated linear keys. Incompatible arrays are never interpolated.
namespace vecto::application::lottie_detail {
namespace {
using Cubic=std::array<Point,4>;
struct Contour {bool closed{};std::vector<Cubic> cubics;};
using Contours=std::vector<Contour>;
using Signature=std::vector<std::pair<bool,std::size_t>>;
// Event location is shared (lottie_events.cpp): quarter-frame grid, 2^-14 frame brackets.
constexpr std::size_t kSampleBudget=20000,kKeyBudget=16384;
constexpr std::array channels{kTransformPositionX,kTransformPositionY,kTransformRotation,
    kTransformScaleX,kTransformScaleY,kTransformOriginX,kTransformOriginY};

Point mix(Point a,Point b,double t) {return {std::lerp(a.x,b.x,t),std::lerp(a.y,b.y,t)};}
Cubic line(Point a,Point b) {return {a,mix(a,b,1./3),mix(a,b,2./3),b};}
bool near(Point a,Point b) {return std::abs(a.x-b.x)<=1e-7 && std::abs(a.y-b.y)<=1e-7;}
Contours contours(const CanonicalPath& path) {
  Contours result;Contour current;Point start{},last{};bool open{};
  const auto flush=[&] {if(open && !current.cubics.empty())result.push_back(std::move(current));current={};open=false;};
  const auto add=[&](Cubic c) {
    // Zero-length pieces carry no geometry and must not create spurious events.
    if(!(near(c[0],c[1]) && near(c[1],c[2]) && near(c[2],c[3])))current.cubics.push_back(c);
    last=c[3];
  };
  for(const auto& e:path.elements) {
    switch(e.verb) {
      case PathVerb::move: flush();start=last=e.points[0];open=true;break;
      case PathVerb::line: add(line(last,e.points[0]));break;
      case PathVerb::quadratic: {
        const auto c=e.points[0],end=e.points[1];
        add({last,{last.x+(c.x-last.x)*2/3,last.y+(c.y-last.y)*2/3},{end.x+(c.x-end.x)*2/3,end.y+(c.y-end.y)*2/3},end});break;
      }
      case PathVerb::cubic: add({last,e.points[0],e.points[1],e.points[2]});break;
      case PathVerb::close:
        if(!near(last,start))add(line(last,start));
        else if(!current.cubics.empty())current.cubics.back()[3]=start;
        current.closed=true;flush();last=start;break;
    }
  }
  flush();return result;
}
Signature signature(const Contours& value) {
  Signature result;for(const auto& c:value)result.emplace_back(c.closed,c.cubics.size());
  std::ranges::sort(result);return result;
}
// Reorders `actual` into the slots of `reference`: equal open/closed state and
// segment count, closed contours rotated to the nearest start vertex. Unknown
// correspondence returns nothing and blocks instead of crossing arrays.
std::optional<Contours> match(const Contours& reference,const Contours& actual) {
  if(signature(reference)!=signature(actual))return std::nullopt;
  struct Pair {double cost{};std::size_t slot{},candidate{},rotation{};};
  std::vector<Pair> pairs;
  for(std::size_t i=0;i<reference.size();++i)for(std::size_t j=0;j<actual.size();++j) {
    const auto& a=reference[i];const auto& b=actual[j];
    if(a.closed!=b.closed || a.cubics.size()!=b.cubics.size())continue;
    const auto n=a.cubics.size();Pair best{std::numeric_limits<double>::infinity(),i,j,0};
    for(std::size_t r=0;r<(a.closed?n:1);++r) {
      double cost{};
      for(std::size_t k=0;k<n && cost<best.cost;++k) {
        const auto p=a.cubics[k][0],q=b.cubics[(k+r)%n][0];cost=std::max(cost,std::hypot(p.x-q.x,p.y-q.y));
      }
      if(cost<best.cost) {best.cost=cost;best.rotation=r;}
    }
    pairs.push_back(best);
  }
  std::ranges::sort(pairs,{},&Pair::cost);
  Contours result(reference.size());std::vector<bool> slot(reference.size()),used(actual.size());std::size_t assigned{};
  for(const auto& p:pairs) {
    if(slot[p.slot] || used[p.candidate])continue;
    slot[p.slot]=used[p.candidate]=true;++assigned;
    const auto& source=actual[p.candidate];auto& target=result[p.slot];target.closed=source.closed;
    const auto n=source.cubics.size();
    for(std::size_t k=0;k<n;++k)target.cubics.push_back(source.cubics[(k+p.rotation)%n]);
  }
  if(assigned!=reference.size())return std::nullopt;
  return result;
}
bool same_paint(const std::vector<EvaluatedAppearanceEntry>& a,const std::vector<EvaluatedAppearanceEntry>& b) {
  if(a.size()!=b.size())return false;
  for(std::size_t i=0;i<a.size();++i) {
    auto x=a[i],y=b[i];
    if(std::abs(x.stroke_width-y.stroke_width)>1e-9*std::max(1.,x.stroke_width))return false;
    x.stroke_width=y.stroke_width;if(!(x==y))return false;
  }
  return true;
}
// Boolean results replay their first operand's (and their own) paint over the
// result geometry. Solid centered Normal paints map to ordinary Lottie paint;
// a stroke keeps its width only through a similarity replay transform.
std::optional<std::vector<EvaluatedAppearanceEntry>> result_paint(const DrawItem& item,std::string& reason) {
  std::vector<EvaluatedAppearanceEntry> result;
  for(const auto& layer:item.appearance_layers) {
    const auto& m=layer.replay_transform;
    if(!layer.path || layer.material.type!=FillMaterialType::solid || layer.blend_mode!=BlendMode::normal ||
        layer.stroke_alignment!=StrokeAlignment::center || layer.material_mesh || !layer.sdf_sources.empty() ||
        (layer.kind==AppearanceEntryKind::fill && !layer.clip_to_result &&
         (layer.path!=item.path || m!=AffineTransform{}))) {
      reason="Boolean result paint needs solid, centered, Normal-blended fills/strokes for Lottie conversion.";return std::nullopt;
    }
    const double det=m.a*m.d-m.b*m.c,s=std::sqrt(std::abs(det));
    if(layer.kind==AppearanceEntryKind::stroke &&
        (std::abs(m.a*m.a+m.b*m.b-s*s)>1e-9*std::max(1.,s*s) || std::abs(m.c*m.c+m.d*m.d-s*s)>1e-9*std::max(1.,s*s) ||
         std::abs(m.a*m.c+m.b*m.d)>1e-9*std::max(1.,s*s))) {
      reason="A Boolean result stroke replayed through a non-uniformly scaled or sheared operand is not qualified.";return std::nullopt;
    }
    EvaluatedAppearanceEntry entry;entry.kind=layer.kind;entry.color=layer.color;entry.opacity=layer.opacity;
    entry.stroke_width=layer.stroke_width*s;entry.stroke_cap=layer.stroke_cap;entry.stroke_join=layer.stroke_join;
    entry.miter_limit=layer.miter_limit;entry.material=layer.material;entry.blend_mode=layer.blend_mode;
    result.push_back(std::move(entry));
  }
  return result;
}
bool boolean_result(const Document& document,const DrawItem& item) {
  return document.find_boolean(item.owner) && !item.appearance_resolved && !item.appearance_layers.empty() &&
      !item.filter_input && !item.continuous_blend_owner;
}
AffineTransform world_of(const DrawItem& item) {
  return item.world_matrix==AffineTransform{}?compose(affine_from(item.artboard_transform),affine_from(item.transform)):item.world_matrix;
}
bool same_matrix(const AffineTransform& a,const AffineTransform& b) {
  return std::abs(a.a-b.a)<=1e-9 && std::abs(a.b-b.b)<=1e-9 && std::abs(a.c-b.c)<=1e-9 && std::abs(a.d-b.d)<=1e-9 &&
      std::abs(a.tx-b.tx)<=1e-7 && std::abs(a.ty-b.ty)<=1e-7;
}
std::string point(Point p) {return '['+number(p.x)+','+number(p.y)+']';}
std::string value(const Contour& c) {
  std::string v="[",in="[",out="[";
  const auto append=[&](Point p,Point a,Point b) {
    if(v.size()>1) {v+=',';in+=',';out+=',';}
    v+=point(p);in+=point({a.x-p.x,a.y-p.y});out+=point({b.x-p.x,b.y-p.y});
  };
  const auto n=c.cubics.size();
  for(std::size_t i=0;i<n;++i) {
    const auto& s=c.cubics[i];
    append(s[0],i?c.cubics[i-1][2]:c.closed?c.cubics[n-1][2]:s[0],s[1]);
  }
  if(!c.closed)append(c.cubics[n-1][3],c.cubics[n-1][2],c.cubics[n-1][3]);
  return "{\"v\":"+v+"],\"i\":"+in+"],\"o\":"+out+"],\"c\":"+(c.closed?"true":"false")+'}';
}
struct Key {double frame{};Contours contours;};
struct Sampler {
  Planner& plan;
  OutputSnapshot& snapshot;
  Uuid owner;
  AffineTransform world;
  std::vector<EvaluatedAppearanceEntry> paint;
  AffineTransform to_pixels;
  RectangleEvaluator evaluator;
  std::map<double,Contours> cache;
  std::map<double,FillRule> rules;
  Sampler(Planner& p,OutputSnapshot& s,const DrawItem& item,std::vector<EvaluatedAppearanceEntry> program)
      : plan(p),snapshot(s),owner(item.owner),world(world_of(item)),paint(std::move(program)) {
    const double scale=plan.result.scale;to_pixels={world.a*scale,world.b*scale,world.c*scale,world.d*scale,0,0};
    evaluator.set_output_artboard(snapshot.artboard);evaluator.set_exclude_guides(true);evaluator.set_quality(EvaluationQuality::final);
    evaluator.set_output_fonts(snapshot.fonts);
    evaluator.set_data_tables(snapshot.data_tables, snapshot.document);(void)evaluator.set_view_scale(snapshot.size.scale);
    for(const auto& [key,pixels]:snapshot.images)evaluator.publish_image(snapshot.document,key,pixels);
  }
  const Contours& at(double frame) {
    check(plan.stop);
    if(const auto found=cache.find(frame);found!=cache.end())return found->second;
    if(++plan.result.topology_samples>kSampleBudget)
      throw std::runtime_error("Boolean event analysis exhausted its 20,000-evaluation budget; shorten the range or slow the operands.");
    ++plan.result.evaluated_samples;
    const auto evaluated=evaluator.evaluate_frame(snapshot.document,frame,snapshot.artboard);
    if(evaluated.warning)throw std::runtime_error(evaluated.warning->detail);
    if(!evaluated.scene || evaluated.scene->quality!=EvaluationQuality::final || evaluator.physics_pending())
      throw std::runtime_error("Final Boolean event sampling did not complete.");
    const DrawItem* result{};std::size_t count{};
    for(const auto& item:evaluated.scene->items)
      if(item.artboard_owner==snapshot.artboard && item.owner==owner && item.paint_visible) {result=&item;++count;}
    const auto at_frame=" at source frame "+number(frame)+'.';
    if(count!=1 || !result->path)
      throw std::runtime_error("The Boolean result is empty or passes operands through"+at_frame+" Births/deaths of the whole result are not qualified.");
    if(result->stale)throw std::runtime_error("The Boolean operation failed"+at_frame);
    if(!same_matrix(world_of(*result),world))throw std::runtime_error("The Boolean's own placement changes over time; only moving operands are event-sampled.");
    std::string reason;
    if(!boolean_result(plan.document,*result))throw std::runtime_error("The Boolean result paint changes kind"+at_frame);
    const auto program=result_paint(*result,reason);
    if(!program)throw std::runtime_error(reason);
    if(!same_paint(*program,paint))
      throw std::runtime_error("The Boolean result paint changes over time"+at_frame+" Animated result paint is not qualified.");
    rules.emplace(frame,result->path->fill_rule);
    return cache.emplace(frame,contours(*result->path)).first->second;
  }
  // Contour structure plus the result's fill rule; either change is an event.
  Signature topology(double frame) {
    auto result=signature(at(frame));result.emplace_back(rules.at(frame)==FillRule::even_odd,std::numeric_limits<std::size_t>::max());
    return result;
  }
  double distance(Point a,Point b) const {
    const auto x=a.x-b.x,y=a.y-b.y;return std::hypot(to_pixels.a*x+to_pixels.c*y,to_pixels.b*x+to_pixels.d*y);
  }
  // Convex-hull bound on the whole interpolated curve, not only vertices.
  double error(const Contours& actual,const Contours& a,const Contours& b,double t) const {
    double result{};
    for(std::size_t i=0;i<actual.size();++i)for(std::size_t j=0;j<actual[i].cubics.size();++j)for(std::size_t k=0;k<4;++k)
      result=std::max(result,distance(actual[i].cubics[j][k],mix(a[i].cubics[j][k],b[i].cubics[j][k],t)));
    return result;
  }
};
struct SpanFit {
  Sampler& sampler;
  Signature expected;
  std::vector<Key> keys;
  double worst{};
  Contours matched(const Contours& reference,double frame) {
    if(sampler.topology(frame)!=expected)
      throw std::runtime_error("Boolean topology changes between detected events near source frame "+number(frame)+
          " (faster than the quarter-frame event grid); slow the operands.");
    auto result=match(reference,sampler.at(frame));
    if(!result)throw std::runtime_error("Boolean contour correspondence is unknown near source frame "+number(frame)+'.');
    return std::move(*result);
  }
  // Returns the right endpoint in the slots of `ka`; appends the key at `a`.
  Contours interval(double a,double b,const Contours& ka,unsigned depth=0) {
    if(depth>=48 || keys.size()>=kKeyBudget)
      throw std::runtime_error("Boolean event span exhausted its temporal depth/16,384-key budget; slow the operands.");
    auto kb=matched(ka,b);
    const double tolerance=sampler.plan.tolerances.geometry_pixels/2;
    const double count=std::max(8.,std::ceil((b-a)*4));double error{},split=(a+b)/2;
    for(double i=1;i<count;++i) {
      const double t=i/count,frame=std::lerp(a,b,t);
      const double e=sampler.error(matched(ka,frame),ka,kb,t);
      if(e>error) {error=e;split=frame;}
    }
    if(error>tolerance) {
      if(split-a<1e-6 || b-split<1e-6)
        throw std::runtime_error("Boolean result changes below the supported fractional-key precision near source frame "+number(split)+'.');
      const auto middle=interval(a,split,ka,depth+1);
      return interval(split,b,middle,depth+1);
    }
    keys.push_back({a,ka});worst=std::max(worst,error);return kb;
  }
  ShapeData emit() {
    ShapeData result;auto& plan=sampler.plan;
    double left=INFINITY,top=INFINITY,right=-INFINITY,bottom=-INFINITY;
    for(const auto& key:keys)for(const auto& c:key.contours)for(const auto& cubic:c.cubics)for(const auto p:cubic) {
      left=std::min(left,p.x);top=std::min(top,p.y);right=std::max(right,p.x);bottom=std::max(bottom,p.y);
    }
    for(std::size_t slot=0;slot<keys.front().contours.size();++slot) {
      check(plan.stop);if(slot)result.json+=',';
      const auto& first=keys.front().contours[slot];
      if(keys.size()==1)result.json+="{\"ty\":\"sh\",\"ks\":{\"a\":0,\"k\":"+value(first)+"}}";
      else {
        result.json+="{\"ty\":\"sh\",\"ks\":{\"a\":1,\"k\":[";
        for(std::size_t i=0;i<keys.size();++i) {
          check(plan.stop);if(i)result.json+=',';
          result.json+="{\"t\":"+number(plan.result.output_frame(keys[i].frame))+",\"s\":["+value(keys[i].contours[slot])+']';
          // Control points (0,0)/(1,1) are exactly linear in both players.
          if(i+1<keys.size())result.json+=",\"o\":{\"x\":0,\"y\":0},\"i\":{\"x\":1,\"y\":1}";
          result.json+='}';
        }
        result.json+="]}}";result.keys+=keys.size();
      }
      if(result.json.size()>max_json_bytes)throw std::runtime_error("Boolean event layers exceed the 64 MiB candidate budget.");
      const auto vertices=first.cubics.size()+(first.closed?0:1);
      ++result.paths;result.vertices+=vertices;result.vertex_keys+=vertices*keys.size();
    }
    result.bounds={left,top,right-left,bottom-top};return result;
  }
};
bool descendant(const Document& document,const Uuid& id,const Uuid& ancestor) {
  for(auto node=document.parent_of(id);node;node=document.parent_of(*node))if(*node==ancestor)return true;
  return false;
}
}
void prepare_topology(Planner& plan) {
  for(const auto& boolean:plan.document.booleans()) {
    check(plan.stop);
    const auto found=plan.dependencies.find(boolean.id.text());
    // Only the outermost result is sampled; nested Booleans are its operands.
    if(!boolean.enabled || found==plan.dependencies.end() || found->second || frame_path_owner(plan,boolean.id))continue;
    std::vector<const AnimationTrack*> tracks;std::string unsupported;
    for(const auto& track:plan.document.base_animation_tracks()) {
      if(!track.enabled || track.keys.empty() || (track.owner!=boolean.id && !descendant(plan.document,track.owner,boolean.id)))continue;
      if(track.owner==boolean.id || std::ranges::find(channels,track.property)==channels.end()) {
        if(unsupported.empty())unsupported=track.property;continue;
      }
      tracks.push_back(&track);
    }
    if(!unsupported.empty()) {
      plan.block(boolean.id,"Changing Boolean topology driven by animated '"+unsupported+
          "' is not qualified; only moving operand transforms are event-sampled. Disable that track to export.");continue;
    }
    if(tracks.empty())continue;
    for(const auto* track:tracks)plan.accepted_tracks.insert(track->id.text());
    plan.topology_sources.emplace(boolean.id.text(),std::move(tracks));
  }
}
bool resolve_boolean_result_paint(const Document& document,DrawItem& item,std::string& reason) {
  if(!boolean_result(document,item))return true;
  auto program=result_paint(item,reason);
  if(!program)return false;
  item.appearance_program=std::move(*program);item.appearance_layers.clear();item.appearance_resolved=true;
  return true;
}
void bind_topology(Planner& plan,EvaluatedScene& scene) {
  for(auto& item:scene.items) {
    check(plan.stop);if(!item.paint_visible || !item.path || !boolean_result(plan.document,item))continue;
    std::string reason;if(!resolve_boolean_result_paint(plan.document,item,reason))plan.block(item.owner,reason);
  }
}
void convert_topology(Planner& plan,OutputSnapshot& snapshot,EvaluatedScene& scene) {
  if(plan.topology_sources.empty())return;
  const double start=plan.result.source_start,end=double(plan.result.source_end)+1;
  const auto blocked=[&](const Uuid& id) {return plan.result.rows[plan.row(id)].status==LottieStatus::blocked;};
  for(const auto& [id,tracks]:plan.topology_sources) {
    const Uuid owner{id};if(blocked(owner))continue;
    std::optional<std::string> failure;
    try {
      const auto item=std::ranges::find_if(scene.items,[&](const DrawItem& i){return i.owner==owner && i.paint_visible && i.path;});
      if(item==scene.items.end() || std::ranges::count_if(scene.items,[&](const DrawItem& i){return i.owner==owner && i.paint_visible;})!=1)
        throw std::runtime_error("The event-sampled Boolean needs exactly one visible result at the capture frame.");
      if(plan.moves(owner))throw std::runtime_error("Event-sampled Booleans below animated ancestors need hierarchy-aware conversion.");
      if(end-start>kMotionBakeFrameLimit)throw std::runtime_error("Boolean event analysis exceeds the 4,096-frame budget; shorten the export range.");
      // Branch-scoped selective reconversion: an unchanged branch replays its event fit.
      LottieReuse::Topology fit;
      if(const auto* hit=reusable_topology(plan,*item,world_of(*item));hit && plan.result.topology_samples+hit->samples<=kSampleBudget) {
        fit=*hit;plan.result.topology_samples+=fit.samples;plan.result.evaluated_samples+=fit.samples;++plan.result.reused_results;
        plan.result.rows[plan.row(owner)].reused=true;
      } else {
        const auto samples=plan.result.topology_samples;
        Sampler sampler{plan,snapshot,*item,item->appearance_program};
        // Event grid: quarter frames, authored key/feature times and their left limits.
        std::set<double> knots;
        for(const auto* track:tracks)animation_event_times(*track,start,end,knots,plan.stop);
        const auto events=locate_lottie_events(plan,knots,start,end,
            [&](double lo,double hi) {return sampler.topology(lo)!=sampler.topology(hi);},
            [&](double a,double b) {
              // A jump at an authored key (Step) is a discontinuity event even
              // without a contour-count change.
              const auto& left=sampler.at(a);const auto& right=sampler.at(b);
              const auto aligned=match(left,right);
              return !aligned || sampler.rules.at(a)!=sampler.rules.at(b) || sampler.error(*aligned,left,left,0)>plan.tolerances.geometry_pixels/8;
            },"Boolean topology changes more than 64 times over the range; the event layer budget stops here. Shorten the range or simplify the motion.");
        std::vector<TopologySpan> spans;double worst{};std::size_t keys{};
        for(std::size_t s=0;s<=events.size();++s) {
          const double first=s?events[s-1].second:start,last=s<events.size()?events[s].first:end;
          const double close=s<events.size()?events[s].second:end;
          SpanFit span_fit{sampler,sampler.topology(first),{},0};
          const auto& initial=sampler.at(first);
          if(initial.empty())throw std::runtime_error("The Boolean result is empty over part of the range; result births/deaths are not qualified.");
          Contours current=initial;
          std::vector<double> bounds{first};
          for(const auto t:knots)if(t>first && t<last)bounds.push_back(t);
          if(last>first)bounds.push_back(last);
          for(std::size_t i=0;i+1<bounds.size();++i)current=span_fit.interval(bounds[i],bounds[i+1],current);
          span_fit.keys.push_back({last,current});
          worst=std::max(worst,span_fit.worst);keys+=span_fit.keys.size()*current.size();
          spans.push_back({first,close,sampler.rules.at(first),span_fit.emit()});
          // Retain only samples that later spans can reuse.
          sampler.cache.erase(sampler.cache.begin(),sampler.cache.lower_bound(close));
          sampler.rules.erase(sampler.rules.begin(),sampler.rules.lower_bound(close));
        }
        std::string times;
        for(const auto& [lo,hi]:events)times+=(times.empty()?"":", ")+number(plan.result.output_frame(hi));
        auto reason="Event-sampled Boolean result: "+std::to_string(events.size())+" topology/discontinuity event"+(events.size()==1?"":"s")+
            (events.empty()?"":" at output frames "+times)+"; "+std::to_string(spans.size())+" time-bounded layer"+(spans.size()==1?"":"s")+
            " (+"+std::to_string(spans.size()-1)+" layer growth), "+std::to_string(keys)+" contour keys with nearest-vertex slot identity. "
            "Temporal probe error <= "+number(worst)+" px (limit "+number(plan.tolerances.geometry_pixels/2)+"); event brackets <= 1/16384 frame. "
            "Operand transforms remain source intent.";
        fit={item->path,world_of(*item),events,std::move(spans),worst,std::move(reason),plan.result.topology_samples-samples};
      }
      plan.record->topology[id]=fit;
      Rect bounds=fit.spans.front().shape.bounds;
      for(const auto& span:fit.spans) {
        const auto& b=span.shape.bounds;const double x=std::min(bounds.x,b.x),y=std::min(bounds.y,b.y);
        bounds={x,y,std::max(bounds.x+bounds.width,b.x+b.width)-x,std::max(bounds.y+bounds.height,b.y+b.height)-y};
      }
      item->local_bounds=bounds;
      double pad{};
      for(const auto& entry:item->appearance_program)if(entry.kind==AppearanceEntryKind::stroke)
        pad=std::max(pad,entry.stroke_width*.5*std::max(2.,entry.miter_limit));
      item->transformed_bounds=transformed_bounds(bounds,fit.world);
      item->visual_bounds={item->transformed_bounds.x-pad,item->transformed_bounds.y-pad,
          item->transformed_bounds.width+2*pad,item->transformed_bounds.height+2*pad};
      for(const auto& [lo,hi]:fit.events)plan.result.topology_events.push_back(hi);
      plan.result.topology_layers+=fit.spans.size();
      plan.result.geometry_temporal_probe_error=std::max(plan.result.geometry_temporal_probe_error,fit.worst);
      auto& row=plan.result.rows[plan.row(owner)];row.status=LottieStatus::vector_conversion;row.reason=fit.reason;
      plan.topology_spans.emplace(item->path.get(),std::move(fit.spans));
    } catch(const std::exception& error) {failure=error.what();}
    // Cancellation is rethrown after the handler has finished, never from inside it.
    if(failure) {check(plan.stop);plan.block(owner,*failure);}
  }
}
} // namespace vecto::application::lottie_detail
