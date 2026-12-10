#include "particle_prototypes.hpp"
#include "vecto/core/particle_output.hpp"
#include "vecto/geometry/collision_proxy.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>

namespace vecto::core {
bool same_particle_items(std::span<const DrawItem> a,std::span<const DrawItem> b) {
  if(a.size()!=b.size())return false;
  for(std::size_t i=0;i<a.size();++i) {
    const auto& x=a[i];const auto& y=b[i];
    if(x.world_matrix!=y.world_matrix||x.owner!=y.owner||x.source!=y.source||x.color!=y.color||
       x.role!=y.role||x.canonical_filled_region!=y.canonical_filled_region||x.stroke!=y.stroke||x.paint_visible!=y.paint_visible||
       x.appearance_layers!=y.appearance_layers||x.appearance_program!=y.appearance_program||
       x.style_program!=y.style_program||x.composite_scopes!=y.composite_scopes||
       x.local_clip!=y.local_clip||x.image_key!=y.image_key||x.image_pixels!=y.image_pixels||
       !same_video_retime(x.video_retime,y.video_retime))return false;
    if(x.path!=y.path&&(!x.path||!y.path||*x.path!=*y.path))return false;
  }
  return true;
}
std::shared_ptr<const ParticlePrototype> particle_circle_prototype(const Uuid& source,double radius,double units,
    std::shared_ptr<const std::vector<DrawItem>> items) {
  auto result=std::make_shared<ParticlePrototype>();result->source=source;result->circle_radius=radius;
  result->unit_inertia=.5*radius*radius/(units*units);
  result->retained_bytes=sizeof(ParticlePrototype)+source.text().capacity()+1;
  result->items=std::move(items);
  if(result->items)result->retained_bytes+=particle_artwork_retained_bytes(*result->items);
  return result;
}
std::shared_ptr<const ParticlePrototype> prepare_particle_prototype(const Uuid& source,
    std::vector<DrawItem> items,std::vector<DrawItem> collision,const AffineTransform& collection_inverse,
    const RigidBodyIntent* physics,double units,std::stop_token stop) {
  auto result=std::make_shared<ParticlePrototype>();result->source=source;
  result->retained_bytes=sizeof(ParticlePrototype)+source.text().capacity()+1;
  if(items.empty())throw std::runtime_error("Particle prototype has no visible geometry");
  std::optional<Rect> bounds;
  for(const auto& item:items)if(item.path) {
    const auto box=transformed_bounds(item.path->bounds,compose(collection_inverse,item.world_matrix));
    if(!bounds)bounds=box;
    else {
      const double right=std::max(bounds->x+bounds->width,box.x+box.width);
      const double bottom=std::max(bounds->y+bounds->height,box.y+box.height);
      bounds->x=std::min(bounds->x,box.x);bounds->y=std::min(bounds->y,box.y);
      bounds->width=right-bounds->x;bounds->height=bottom-bounds->y;
    }
  }
  if(!bounds)throw std::runtime_error("Particle prototype has no canonical geometry");
  const AffineTransform center{1,0,0,1,-(bounds->x+bounds->width*.5),-(bounds->y+bounds->height*.5)};
  const auto to_local=compose(center,collection_inverse);
  for(auto& item:items) {
    item.world_matrix=compose(to_local,item.world_matrix);
    item.artboard_transform={};item.transform={};item.spatial_card.reset();
    item.transformed_bounds=item.path?transformed_bounds(item.path->bounds,item.world_matrix):Rect{};
    item.visual_bounds=transformed_bounds(item.visual_bounds,to_local);
    for(auto& appearance:item.appearance_program)appearance.mapping_world=compose(to_local,appearance.mapping_world);
    for(auto& style:item.style_program)for(auto& appearance:style.entries)
      appearance.mapping_world=compose(to_local,appearance.mapping_world);
    for(auto& scope:item.composite_scopes)scope.clip_to_world=compose(to_local,scope.clip_to_world);
  }
  result->retained_bytes+=particle_artwork_retained_bytes(items);
  if(physics) {
    std::vector<CanonicalPath> regions;
    for(const auto& item:collision)if(item.path&&item.canonical_filled_region)
      regions.push_back(*transform_canonical_path(item.path,compose(to_local,item.world_matrix)));
    if(regions.empty())throw std::runtime_error("Particle collision proxy has no filled geometry");
    const auto proxy=geometry::build_collision_proxy(regions,physics->collision_tolerance,units,physics->collision_shape,stop);
    if(proxy.cancelled)throw std::runtime_error("Particle collision proxy preparation cancelled");
    if(!proxy.diagnostic.empty())throw std::runtime_error("Particle collision proxy: "+proxy.diagnostic);
    if(proxy.pieces.empty())throw std::runtime_error("Particle collision proxy is empty");
    result->collision_pieces=proxy.pieces;
    double area=0,moment=0;
    for(const auto& polygon:proxy.pieces) {
      result->retained_bytes+=sizeof(polygon)+polygon.capacity()*sizeof(Point);
      double twice_area=0,inertia=0;
      for(std::size_t i=0;i<polygon.size();++i) {
        const auto a=polygon[i],b=polygon[(i+1)%polygon.size()];const double cross=a.x*b.y-a.y*b.x;
        twice_area+=cross;inertia+=cross*(a.x*a.x+a.x*b.x+b.x*b.x+a.y*a.y+a.y*b.y+b.y*b.y);
      }
      area+=std::abs(twice_area)*.5;moment+=std::abs(inertia)/12;
    }
    result->unit_inertia=area>0?std::max(1e-12,moment/(area*units*units)):1;
  } else {
    result->unit_inertia=std::max(1e-12,(bounds->width*bounds->width+bounds->height*bounds->height)/(12*units*units));
  }
  result->items=std::make_shared<const std::vector<DrawItem>>(std::move(items));
  if(result->retained_bytes>16*1024*1024)throw std::runtime_error("Particle prototype exceeds the template memory budget");
  return result;
}
} // namespace vecto::core
