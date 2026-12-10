#include "particle_geometry.hpp"
#include "particle_math.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/collision_proxy.hpp"
#include <algorithm>
#include <stdexcept>

namespace vecto::core {
namespace {
using namespace particle_math;
double cross2(Point a, Point b, Point c) {return (b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);}
bool inside(const ParticleEmitterGeometry::Plane& p, Point point) {
  for(const auto& polygon:p.fill) {
    bool positive=false,negative=false;
    for(std::size_t i=0;i<polygon.size();++i) {
      const auto c=cross2(polygon[i],polygon[(i+1)%polygon.size()],point);
      positive|=c>1e-13;negative|=c< -1e-13;
    }
    if(!(positive&&negative))return true;
  }
  return false;
}
SpatialPoint map(const ParticleEmitterGeometry::Plane& p,Point point) {
  return add(p.origin,add(mul(p.x_axis,point.x),mul(p.y_axis,point.y)));
}
}
std::shared_ptr<const ParticleEmitterGeometry> prepare_particle_emitter(
    const Uuid& id,std::span<const ParticlePathPlane> sources,const ParticleIntent& settings,std::stop_token stop) {
  auto result=std::make_shared<ParticleEmitterGeometry>();result->source=id;
  for(const auto& source:sources) {
    if(stop.stop_requested())throw std::runtime_error("Particle source sampling cancelled");
    if(!source.path||source.path->elements.empty())continue;
    ParticleEmitterGeometry::Plane plane;
    plane.origin=source.to_metric.map({});
    const auto x=sub(source.to_metric.map({1,0,0}),plane.origin);
    const auto y=sub(source.to_metric.map({0,1,0}),plane.origin);
    const auto z=sub(source.to_metric.map({0,0,1}),plane.origin);
    if(settings.dimension==ParticleDimension::planar&&
       (std::abs(plane.origin.z)>1e-10||std::abs(x.z)>1e-10||std::abs(y.z)>1e-10))
      throw std::runtime_error("Out-of-plane emitter geometry requires 3D particles");
    plane.custom_direction=add(add(mul(x,settings.direction_x),mul(y,settings.direction_y)),mul(z,settings.direction_z));
    const double lx=length(x),ly=length(cross(x,y));
    if(lx<1e-15||ly<1e-15)continue; // Zero metric measure never wins a draw.
    plane.x_axis=mul(x,1/lx);plane.normal=unit(cross(x,y));
    plane.y_axis=cross(plane.normal,plane.x_axis);
    const AffineTransform to_plane{lx,0,dot(y,plane.x_axis),dot(y,plane.y_axis),0,0};
    const auto path=transform_canonical_path(source.path,to_plane);
    plane.arcs=geometry::build_arc_length_table(*path,EvaluationQuality::final);
    if(plane.arcs.approximate)throw std::runtime_error("Particle emitter exceeds the curve sampling budget");
    for(const auto& contour:plane.arcs.contours)plane.length+=contour.length;
    const bool closed=std::ranges::any_of(plane.arcs.contours,[](const auto& c){return c.closed;});
    if(closed&&source.filled_region) {
      // Shared canonical filled-region decomposition resolves winding and holes.
      // All coordinates already include scale/shear/reflection in simulation units.
      // Open contours remain eligible centerlines, but cannot contribute filled
      // area or make a mixed open/closed emitter invalid.
      CanonicalPath filled;filled.fill_rule=path->fill_rule;filled.bounds=path->bounds;
      std::size_t first=0;
      for(std::size_t i=0;i<path->elements.size();++i) {
        if(path->elements[i].verb==PathVerb::move)first=i;
        if(path->elements[i].verb==PathVerb::close) {
          filled.elements.insert(filled.elements.end(),path->elements.begin()+first,path->elements.begin()+i+1);
          first=i+1;
        }
      }
      const auto fill=geometry::build_collision_proxy({filled},.0001,1,CollisionShapeMode::filled_region,stop);
      if(fill.cancelled)throw std::runtime_error("Particle fill sampling cancelled");
      if(!fill.diagnostic.empty())throw std::runtime_error("Particle emitter: "+fill.diagnostic);
      plane.fill=fill.pieces;
      for(const auto& polygon:plane.fill)for(std::size_t i=1;i+1<polygon.size();++i) {
        const auto area=std::abs(cross2(polygon[0],polygon[i],polygon[i+1]))*.5;
        if(area<=1e-18)continue;
        plane.area+=area;plane.triangles.push_back({polygon[0],polygon[i],polygon[i+1]});
        plane.triangle_areas.push_back(plane.area);
      }
    }
    if(settings.region==ParticleRegion::interior&&plane.area==0)continue;
    result->length+=plane.length;result->area+=plane.area;
    result->retained_bytes+=sizeof(plane)+plane.triangles.capacity()*sizeof(plane.triangles[0])+
        plane.triangle_areas.capacity()*sizeof(double);
    for(const auto& polygon:plane.fill)result->retained_bytes+=sizeof(polygon)+polygon.capacity()*sizeof(Point);
    for(const auto& contour:plane.arcs.contours) {
      result->retained_bytes+=sizeof(contour)+contour.segments.capacity()*sizeof(geometry::ArcLengthSegment);
      for(const auto& segment:contour.segments)result->retained_bytes+=segment.leaves.capacity()*sizeof(geometry::ArcLengthLeaf);
    }
    if(result->retained_bytes>16*1024*1024)throw std::runtime_error("Particle emitter exceeds the geometry budget");
    result->planes.push_back(std::move(plane));
  }
  return result;
}
std::optional<ParticleBirthSite> particle_birth_site(const ParticleEmitterGeometry& source,
    const ParticleIntent& settings,double along,double across,double side) {
  const bool interior=settings.region==ParticleRegion::interior;
  const double total=interior?source.area:source.length;
  if(total<=0)return {};
  double distance=std::clamp(along,0.,std::nextafter(1.,0.))*total;
  const ParticleEmitterGeometry::Plane* plane=nullptr;
  for(const auto& candidate:source.planes) {
    const double measure=interior?candidate.area:candidate.length;
    if(measure>0&&distance<measure){plane=&candidate;break;}
    distance-=measure;
  }
  if(!plane)return {};
  ParticleBirthSite result;result.plane_normal=plane->normal;result.source_direction=plane->custom_direction;
  if(interior) {
    const auto at=std::upper_bound(plane->triangle_areas.begin(),plane->triangle_areas.end(),distance);
    if(at==plane->triangle_areas.end())return {};
    const auto index=static_cast<std::size_t>(at-plane->triangle_areas.begin());
    const double before=index?plane->triangle_areas[index-1]:0;
    const double a=std::sqrt(std::clamp((distance-before)/(plane->triangle_areas[index]-before),0.,1.));
    const auto& t=plane->triangles[index];
    result.position=map(*plane,{(1-a)*t[0].x+a*(1-across)*t[1].x+a*across*t[2].x,
                               (1-a)*t[0].y+a*(1-across)*t[1].y+a*across*t[2].y});
    result.tangent=plane->x_axis;result.normal=plane->y_axis;
    return result;
  }
  for(std::size_t i=0;i<plane->arcs.contours.size();++i) {
    const auto& contour=plane->arcs.contours[i];
    if(contour.length<=0)continue;
    if(distance>=contour.length){distance-=contour.length;continue;}
    const double parameter=std::clamp(distance/contour.length,0.,1.);
    const auto coordinate=geometry::path_coordinate_at(plane->arcs,i,parameter);
    auto tangent=geometry::path_tangent_at(plane->arcs,i,parameter);
    const double n=std::hypot(tangent.x,tangent.y);
    tangent=n>1e-15?Point{tangent.x/n,tangent.y/n}:Point{1,0};
    Point normal{-tangent.y,tangent.x};
    if(contour.closed&&(settings.side==ParticleSide::outward||settings.side==ParticleSide::inward||settings.side==ParticleSide::both)) {
      double epsilon=std::max(1e-7,std::min(1e-4,contour.length*1e-6));
      // The exact curve can sit outside the canonical fill's chord by its
      // flattening tolerance. Grow the two-sided probe until it distinguishes
      // filled/empty space; a single sub-tolerance probe reverses curved normals.
      for(unsigned probe=0;probe<16;++probe,epsilon*=2) {
        const bool left=inside(*plane,{coordinate.point.x+normal.x*epsilon,coordinate.point.y+normal.y*epsilon});
        const bool right=inside(*plane,{coordinate.point.x-normal.x*epsilon,coordinate.point.y-normal.y*epsilon});
        if(left!=right) {
          if(left){normal.x=-normal.x;normal.y=-normal.y;}
          break;
        }
        // At coincident boundaries/cusps the stable tangent-side fallback wins.
        if(epsilon>=std::max(1e-4,contour.length*.01))break;
      }
      if(settings.side==ParticleSide::inward){normal.x=-normal.x;normal.y=-normal.y;}
    } else if(settings.side==ParticleSide::right){normal.x=-normal.x;normal.y=-normal.y;}
    if(settings.side==ParticleSide::both&&side<.5){normal.x=-normal.x;normal.y=-normal.y;}
    result.position=map(*plane,coordinate.point);
    result.tangent=add(mul(plane->x_axis,tangent.x),mul(plane->y_axis,tangent.y));
    result.normal=add(mul(plane->x_axis,normal.x),mul(plane->y_axis,normal.y));
    return result;
  }
  return {};
}
} // namespace vecto::core
