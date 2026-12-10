#include "lottie_internal.hpp"
#include "vecto/core/transform_prefix.hpp"
#include <limits>
#include <numbers>
#include <stdexcept>

namespace vecto::application::lottie_detail {
namespace {
using Range=ScalarRange;
Range add(Range a,Range b) {return {a.low+b.low,a.high+b.high};}
Range multiply(Range a,Range b) {
  const std::array values{a.low*b.low,a.low*b.high,a.high*b.low,a.high*b.high};
  return {*std::ranges::min_element(values),*std::ranges::max_element(values)};
}
Range scaled(Range a,double b) {return multiply(a,{b,b});}
struct Box {
  Range x{std::numeric_limits<double>::infinity(),-std::numeric_limits<double>::infinity()},y{x};
  void point(Point p) {x.low=std::min(x.low,p.x);x.high=std::max(x.high,p.x);y.low=std::min(y.low,p.y);y.high=std::max(y.high,p.y);}
  void include(const Box& b) {point({b.x.low,b.y.low});point({b.x.high,b.y.high});}
};
Box mapped(Box box,const AffineTransform& m) {
  return {add(add(scaled(box.x,m.a),scaled(box.y,m.c)),{m.tx,m.tx}),
          add(add(scaled(box.x,m.b),scaled(box.y,m.d)),{m.ty,m.ty})};
}
Box local_bounds(const Planner& plan,const DrawItem& item) {
  Box box;
  // Event-sampled topology spans cover the whole range; the capture-frame
  // path would make scoped bounds depend on the playhead.
  if(const auto spans=plan.topology_spans.find(item.path.get());spans!=plan.topology_spans.end()) {
    for(const auto& span:spans->second) {
      const auto& b=span.shape.bounds;box.point({b.x,b.y});box.point({b.x+b.width,b.y+b.height});
    }
  } else for(const auto& element:item.path->elements) {
    check(plan.stop);
    const int count=element.verb==PathVerb::close?0:element.verb==PathVerb::cubic?3:element.verb==PathVerb::quadratic?2:1;
    for(int i=0;i<count;++i)box.point(element.points[std::size_t(i)]);
  }
  if(const auto shape=plan.animated_shapes.find(item.path.get());shape!=plan.animated_shapes.end()) {
    const auto& b=shape->second.bounds;box.point({b.x,b.y});box.point({b.x+b.width,b.y+b.height});
  }
  double pad{};
  for(const auto& entry:item.appearance_program)if(entry.kind==AppearanceEntryKind::stroke)
    pad=std::max(pad,entry.stroke_width*.5*std::max(2.,entry.miter_limit));
  if(item.stroke)pad=std::max(pad,item.stroke->width*2);
  box.x.low-=pad;box.x.high+=pad;box.y.low-=pad;box.y.high+=pad;
  return box;
}
Box animated_bounds(const Planner& plan,const Uuid& owner,Box box) {
  for(auto id=std::optional{owner};id && *id!=plan.result.artboard;id=plan.document.parent_of(*id)) {
    check(plan.stop);const auto* transform=plan.document.transform_of(*id);if(!transform)continue;
    const auto found=plan.motion_bounds.find(id->text());
    if(found==plan.motion_bounds.end()) {box=mapped(box,affine_from(*transform));continue;}
    const auto& p=found->second;
    box.x=multiply(add(box.x,p[5]),p[3]);box.y=multiply(add(box.y,p[6]),p[4]);
    if(p[2].low==p[2].high) {
      const auto angle=p[2].low*std::numbers::pi/180.,c=std::cos(angle),s=std::sin(angle);
      box=mapped(box,{c,s,-s,c,0,0});
    } else {
      const auto radius=std::hypot(std::max(std::abs(box.x.low),std::abs(box.x.high)),
          std::max(std::abs(box.y.low),std::abs(box.y.high)));
      box={{-radius,radius},{-radius,radius}};
    }
    box.x=add(box.x,p[0]);box.y=add(box.y,p[1]);box=mapped(box,transform_input_matrix(*transform));
  }
  return box;
}
}
Rect lottie_range_rect(const Planner& plan,const Uuid& owner,Rect local) {
  Box box;box.point({local.x,local.y});box.point({local.x+local.width,local.y+local.height});
  box=animated_bounds(plan,owner,box);
  return {box.x.low,box.y.low,box.x.high-box.x.low,box.y.high-box.y.low};
}
Rect lottie_range_bounds(const Planner& plan,const DrawItem& item) {
  if(const auto frames=plan.frame_paths.find(item.owner.text());frames!=plan.frame_paths.end())return frames->second.bounds;
  if(const auto* instance=plan.instance(item))return instance->host_bounds;
  if(!plan.moves(item.owner))return item.visual_bounds;
  // Source images are owner-local rectangles (LOTTIE-007).
  if(item.image_pixels && !item.path)return lottie_range_rect(plan,item.owner,item.local_bounds);
  constexpr double inf=std::numeric_limits<double>::infinity();
  // Unbounded moving output (e.g. text plans without a path) obstructs everything.
  if(!item.path || item.path->elements.empty())return {-inf,-inf,inf,inf};
  const auto box=animated_bounds(plan,item.owner,local_bounds(plan,item));
  return {box.x.low,box.y.low,box.x.high-box.x.low,box.y.high-box.y.low};
}
void bound_lottie_scope(Planner& plan,const EvaluatedScene& scene) {
  if(plan.result.root==plan.result.artboard)return;
  Box bounds;bool any=false;
  for(const auto& item:scene.items) {
    check(plan.stop);if(!item.paint_visible)continue;
    if(item.image_pixels && !item.path) {
      const auto b=lottie_range_bounds(plan,item);Box box;box.point({b.x,b.y});box.point({b.x+b.width,b.y+b.height});
      bounds.include(box);any=true;continue;
    }
    if(!item.path || item.path->elements.empty())continue;
    if(const auto frames=plan.frame_paths.find(item.owner.text());frames!=plan.frame_paths.end()) {
      const auto& b=frames->second.bounds;Box box;box.point({b.x,b.y});box.point({b.x+b.width,b.y+b.height});
      bounds.include(box);any=true;continue;
    }
    if(const auto* instance=plan.instance(item)) {
      const auto& b=instance->host_bounds;Box box;box.point({b.x,b.y});box.point({b.x+b.width,b.y+b.height});
      bounds.include(box);any=true;continue;
    }
    auto box=local_bounds(plan,item);
    if(plan.moves(item.owner))box=animated_bounds(plan,item.owner,box);
    else box=mapped(box,item.world_matrix==AffineTransform{}?
        compose(affine_from(item.artboard_transform),affine_from(item.transform)):item.world_matrix);
    bounds.include(box);any=true;
  }
  for(const auto& image:plan.images)if(image.raster) {
    const auto& b=image.range;Box box;box.point({b.x,b.y});box.point({b.x+b.width,b.y+b.height});bounds.include(box);any=true;
  }
  if(!any)throw std::runtime_error("Empty selection scope: no visible vector paths.");
  // One pixel guard for antialiasing. A fixed conservative control-hull envelope
  // covers the entire emitted timeline, including fractional-frame overshoot.
  auto& result=plan.result;
  result.origin={std::floor(bounds.x.low-1/result.scale),std::floor(bounds.y.low-1/result.scale)};
  const auto size=output_size(std::ceil(bounds.x.high+1/result.scale)-result.origin.x,
      std::ceil(bounds.y.high+1/result.scale)-result.origin.y,result.scale);
  result.width=size.width;result.height=size.height;
}
} // namespace vecto::application::lottie_detail
