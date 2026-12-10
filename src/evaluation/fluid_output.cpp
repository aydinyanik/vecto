#include "fluid_output.hpp"
#include "draw_item_paint.hpp"
#include "fluid_physics.hpp"
#include "vecto/geometry/fluid_surface.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <unordered_map>
namespace vecto::core {
namespace {
AffineTransform metric_to_board(const Document& document,const PhysicsFluidFrame& frame) {
  const auto* board=document.find_artboard(frame.artboard);const auto* world=document.physics.physics_world(frame.artboard);
  if(!board||!world)throw std::runtime_error("FLIP: missing output artboard");
  const double units=world->units_per_meter;
  const AffineTransform metric{units,0,0,-units,world->origin.x+frame.metric_origin.x*units,world->origin.y-frame.metric_origin.y*units};
  return compose(affine_from(board->transform),metric);
}
AffineTransform metric_to_local(const Document& document,const PhysicsFluidFrame& frame) {
  const auto matrix=document.world_matrix(frame.owner);const auto local=matrix?inverse(*matrix):std::nullopt;
  if(!local)throw std::runtime_error("FLIP: singular output transform");
  return compose(*local,metric_to_board(document,frame));
}
// Shards stay whole while the smooth surface forms, then dissolve inside it.
double surface_weight(double progress){return std::min(1.,2*progress);}
double shard_scale(double progress){return std::clamp(2-2*progress,0.,1.);}
// Grain radius at the end of the release: an equal-area disc for sand, the
// established marker size for liquid particles.
double grain_radius(const FluidIntent& fluid,const PhysicsFluidParticle& p) {
  return fluid.material==FluidMaterial::granular?fluid.grain_scale*std::sqrt(p.area/std::numbers::pi):std::sqrt(p.area)*.18;
}
void contour(CanonicalPath& path,std::span<const Point> points,const auto& place) {
  for(std::size_t i=0;i<points.size();++i)path.elements.push_back({i?PathVerb::line:PathVerb::move,{{place(points[i]),{},{}}}});
  path.elements.push_back({PathVerb::close,{}});
}
void disc(CanonicalPath& path,Point center,double radius) {
  constexpr double k=.5522847498307936;
  const std::array<Point,4> axis{Point{1,0},{0,1},{-1,0},{0,-1}};
  const auto at=[&](Point d,double s){return Point{center.x+d.x*radius*s,center.y+d.y*radius*s};};
  path.elements.push_back({PathVerb::move,{{at(axis[0],1),{},{}}}});
  for(int i=0;i<4;++i) {
    const auto a=axis[i],b=axis[(i+1)%4];
    path.elements.push_back({PathVerb::cubic,{{{center.x+(a.x+b.x*k)*radius,center.y+(a.y+b.y*k)*radius},
        {center.x+(b.x+a.x*k)*radius,center.y+(b.y+a.y*k)*radius},at(b,1)}}});
  }
  path.elements.push_back({PathVerb::close,{}});
}
Uuid node_of(const DrawItem& item){return item.source.text().empty()?item.owner:item.source;}
// The source node an input item belongs to, if any (items of nested objects
// inside a shape or particle system belong to that source).
const Uuid* source_of(const Document& document,const DrawItem& item,const FluidSourceNodes& nodes) {
  for(std::optional<Uuid> cursor=node_of(item);cursor;cursor=document.parent_of(*cursor)) {
    for(const auto* list:{&nodes.points,&nodes.shapes,&nodes.particles})
      if(const auto found=std::ranges::find(*list,*cursor);found!=list->end())return &*found;
  }
  return nullptr;
}
}
double fluid_release_progress(const FluidIntent& fluid,const PhysicsFluidFrame& frame) {
  if(!frame.shards)return 1;
  if(!(fluid.release>0))return 1;
  const double t=std::clamp(frame.age/fluid.release,0.,1.);
  return t*t*(3-2*t);
}
std::shared_ptr<const EvaluatedPointSource> fluid_points(const Document& document,const PhysicsFluidFrame& frame) {
  auto result=std::make_shared<EvaluatedPointSource>();const auto matrix=metric_to_local(document,frame);
  result->points.reserve(frame.particles.size());
  for(const auto& p:frame.particles) {
    PointCloudPoint point;point.position=transform_point(matrix,p.position);point.point_id=static_cast<std::uint32_t>(p.id);
    result->points.push_back(point);
    const Rect bound{point.position.x,point.position.y,0,0};result->bounds=result->bounds?united(*result->bounds,bound):bound;
  }
  return result;
}
CanonicalPath fluid_metric_surface(const Document& document,const FluidIntent& fluid,const PhysicsFluidFrame& frame) {
  const auto* board=document.find_artboard(frame.artboard);const auto* world=document.physics.physics_world(frame.artboard);
  if(!board||!world)return {};
  const core::Point tank{board->width/world->units_per_meter,board->height/world->units_per_meter};
  const double tolerance=fluid.surface_tolerance/world->units_per_meter,weight=surface_weight(fluid_release_progress(fluid,frame));
  // Sand joins only where grains touch; liquid blends into one smooth body.
  if(fluid.material==FluidMaterial::granular)
    return geometry::granular_surface(frame.particles,tank,fluid.grain_scale,fluid.surface_smoothing,tolerance,frame.solids,weight);
  return geometry::fluid_surface(frame.particles,tank,fluid.surface_smoothing,tolerance,frame.solids,weight);
}
double fluid_surface_weight(const FluidIntent& fluid,const PhysicsFluidFrame& frame) {
  return surface_weight(fluid_release_progress(fluid,frame));
}
std::vector<DrawItem> fluid_draw_items(const Document& document,const FluidIntent& fluid,
    const PhysicsFluidFrame& frame,const Uuid& owner,const AffineTransform& matrix,bool visible,const CanonicalPath* surface,
    std::span<const DrawItem> inputs,const FluidDataGrid* data) {
  std::vector<DrawItem> result;
  const auto* board=document.find_artboard(frame.artboard);const auto* world=document.physics.physics_world(frame.artboard);
  if(!board||!world)return result;
  const auto nodes=fluid_source_nodes(document,fluid);
  const bool surface_display=fluid.display!=FluidDisplay::particles,grain_display=fluid.display!=FluidDisplay::surface;
  // Objects that are not sources (colliders, decoration) stay as authored.
  // Particle systems draw their own particles unless the surface replaces them.
  for(const auto& item:inputs) {
    const auto* source=source_of(document,item,nodes);
    if(!source||(fluid.display!=FluidDisplay::surface&&std::ranges::find(nodes.particles,*source)!=nodes.particles.end()))
      result.push_back(item);
  }
  const auto board_matrix=metric_to_board(document,frame);
  const auto local=metric_to_local(document,frame);
  auto finish=[&](DrawItem& item,CanonicalPath path,const AffineTransform& to_local) {
    // Control points bound the curves; zero-size Rect unions would stay empty.
    Point low{1e300,1e300},high{-1e300,-1e300};
    for(auto& element:path.elements)if(element.verb!=PathVerb::close)for(int k=0;k<(element.verb==PathVerb::cubic?3:1);++k) {
      auto& point=element.points[std::size_t(k)];point=transform_point(to_local,point);
      low={std::min(low.x,point.x),std::min(low.y,point.y)};high={std::max(high.x,point.x),std::max(high.y,point.y)};
    }
    path.bounds=low.x<=high.x?Rect{low.x,low.y,high.x-low.x,high.y-low.y}:Rect{};path.fill_rule=FillRule::non_zero;
    item.local_bounds=path.bounds;item.transformed_bounds=transformed_bounds(path.bounds,item.world_matrix);
    item.visual_bounds=item.transformed_bounds;item.path=std::make_shared<const CanonicalPath>(std::move(path));
    item.data_field.reset();
    if(data&&data->grid)item.data_field=std::make_shared<const DataGradientField>(
        DataGradientField{data->grid,compose(to_local,data->texel_to_metric)});
  };
  // Surface and plain grains wear the tag owner's evaluated fill, or else the
  // first source shape's, exactly like the shards. Owners that draw nothing of
  // their own (point sources) use their authored fills; the fallback colour
  // covers owners without any.
  const DrawItem* paint{};
  const bool owner_fills=std::ranges::any_of(resolve_appearance(document,fluid.owner),
      [](const auto& entry){return entry.kind==AppearanceEntryKind::fill;});
  for(const auto* id:{&fluid.owner,nodes.shapes.empty()?nullptr:&nodes.shapes.front()})if(id&&!paint)
    for(const auto& item:inputs)if(item.path&&node_of(item)==*id&&paints(item,AppearanceEntryKind::fill)){paint=&item;break;}
  auto emit=[&](CanonicalPath path,bool particles=false) {
    if(path.elements.empty())return;
    const bool diagnostic=particles&&fluid.display==FluidDisplay::both&&fluid.material==FluidMaterial::liquid;
    if(paint&&!diagnostic) {
      auto item=*paint;paint_kind(item,AppearanceEntryKind::fill);
      item.local_clip.reset();item.local_clip_path.reset();item.paint_visible=visible&&paint->paint_visible;
      if(const auto to_local=inverse(item.world_matrix)) {
        finish(item,std::move(path),compose(*to_local,board_matrix));result.push_back(std::move(item));
      }
      return;
    }
    DrawItem item;item.owner=owner;item.source=fluid.owner;item.artboard_owner=board->id;
    item.world_matrix=matrix;item.artboard_transform=board->transform;
    item.paint_visible=visible;item.color=fluid.material==FluidMaterial::granular?Color{214,178,116,255}:Color{67,155,214,255};
    // Both is a diagnostic overlay for liquids; particle-only output retains ordinary object paint.
    // The overlay is drawn unresolved in its own colour, the point-cloud marker
    // teal, which reads over dark ramps and the empty artboard alike.
    if(diagnostic)item.color={103,181,166,255};
    finish(item,std::move(path),local);
    if(!diagnostic&&owner_fills){apply_appearance_program(document,fluid.owner,item);paint_kind(item,AppearanceEntryKind::fill);}
    result.push_back(std::move(item));
  };
  const double progress=fluid_release_progress(fluid,frame);
  if(surface_display)emit(surface?*surface:fluid_metric_surface(document,fluid,frame));
  // Shards keep their source's paint: one fill and one outline path per source.
  const auto* shards=frame.shards.get();
  const std::size_t sources=shards?shards->sources.size():0;
  std::vector<CanonicalPath> fills(sources),outlines(sources);
  CanonicalPath grains;
  const double scale=surface_display&&!grain_display?shard_scale(progress):1;
  const double morph=grain_display?progress:0;
  for(const auto& particle:frame.particles) {
    if(particle.id&kFluidEmittedParticleBit)continue; // drawn by its particle system
    const auto* shard=shards?shards->find(particle.id):nullptr;
    const double radius=grain_radius(fluid,particle);
    if(!shard) {
      if(grain_display)disc(grains,particle.position,radius);
      continue;
    }
    if(scale<=0)continue;
    const double c=std::cos(particle.angle),s=std::sin(particle.angle);
    // Positive contours bend into the grain disc; holes close up.
    const auto place=[&](Point v,bool hole) {
      Point target{};
      if(!hole){const double size=std::hypot(v.x,v.y);if(size>0)target={v.x*radius/size,v.y*radius/size};}
      const Point bent{(v.x+(target.x-v.x)*morph)*scale,(v.y+(target.y-v.y)*morph)*scale};
      return Point{particle.position.x+c*bent.x-s*bent.y,particle.position.y+s*bent.x+c*bent.y};
    };
    for(auto i=shard->first_contour;i<shard->contour_end;++i) {
      const auto begin=i?shards->contour_ends[i-1]:0;
      const std::span points{shards->contour_points.data()+begin,shards->contour_ends[i]-begin};
      double area{};for(std::size_t k=0;k<points.size();++k){const auto a=points[k],b=points[(k+1)%points.size()];area+=a.x*b.y-a.y*b.x;}
      contour(fills[shard->source],points,[&](Point v){return place(v,area<0);});
    }
    for(auto i=shard->first_outline;i<shard->outline_end;++i) {
      const auto begin=i?shards->outline_ends[i-1]:0;
      CanonicalPath& path=outlines[shard->source];
      for(auto k=begin;k<shards->outline_ends[i];++k)
        path.elements.push_back({k==begin?PathVerb::move:PathVerb::line,{{place(shards->outline_points[k],false),{},{}}}});
    }
  }
  for(std::size_t index=0;index<sources;++index) {
    const auto& id=shards->sources[index];
    const auto template_of=[&](AppearanceEntryKind kind)->const DrawItem* {
      for(const auto& item:inputs)if(item.path&&node_of(item)==id&&paints(item,kind))return &item;
      return nullptr;
    };
    for(const auto kind:{AppearanceEntryKind::fill,AppearanceEntryKind::stroke}) {
      auto& path=kind==AppearanceEntryKind::fill?fills[index]:outlines[index];
      if(path.elements.empty())continue;
      if(const auto* source=template_of(kind)) {
        auto item=*source;paint_kind(item,kind);
        item.local_clip.reset();item.local_clip_path.reset();item.paint_visible=visible&&source->paint_visible;
        const auto to_local=inverse(item.world_matrix);
        if(!to_local)continue;
        finish(item,std::move(path),compose(*to_local,board_matrix));
        result.push_back(std::move(item));
      } else if(kind==AppearanceEntryKind::fill)emit(std::move(path),true);
    }
  }
  if(grain_display)emit(std::move(grains),true);
  return result;
}
} // namespace vecto::core
