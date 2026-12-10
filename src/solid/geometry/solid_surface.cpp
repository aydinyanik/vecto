#include "solid/geometry/solid_surface.hpp"
#include "solid/geometry/solid_smoothing.hpp"
#include "solid/geometry/solid_surface_refinement.hpp"
#include "solid/geometry/mesh_wire_edges.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>

namespace vecto::solid {
namespace {
void add(Vec3& a, Vec3 b) {a.x+=b.x;a.y+=b.y;a.z+=b.z;}
Vec3 normalized(Vec3 a) {
  const auto length=std::sqrt(a.x*a.x+a.y*a.y+a.z*a.z);
  if (!(length>0)) throw std::runtime_error("Solid has a zero surface normal");
  return {a.x/length,a.y/length,a.z/length};
}
}
// Built centred in the basis frame (+Y up, +Z toward the viewer), then placed by
// Direction and mapped to the page frame. Forward rests the back on z = 0: a slab
// shifts by its half thickness; an inflated pillow becomes one-sided over a flat back.
Mesh make_surface(const SurfaceBasis& source, const core::SolidIntent& intent, double* normals_ms) {
  if (!core::valid_solid(intent)) throw std::runtime_error("Invalid solid intent");
  const auto basis=refine_surface_profile(source,intent);
  const bool inflate=intent.mode==core::SolidMode::inflate;
  const bool forward=intent.direction==core::SolidDirection::forward;
  const bool flat_back=inflate && forward;
  const double radius=std::min(intent.bevel_radius,intent.depth/2);
  const bool joined=inflate || radius==intent.depth/2;
  Mesh mesh;
  std::vector<std::uint32_t> bottom;
  for (std::size_t i=0;i<basis.points.size();++i) {
    const auto p=basis.points[i];
    const double d=std::min(radius,basis.distance[i]);
    // If inward bands meet before d reaches radius, there is no flat plateau:
    // the distance profile closes along the filled region's medial ridge.
    const double height=inflate ? intent.inflate_amount*basis.puff[i] :
        intent.depth/2-radius+std::sqrt(std::max(0.,d*(2*radius-d)));
    mesh.vertices.push_back({float(p.x),float(p.y),float(height)});
  }
  for (std::uint32_t i=0;i<basis.points.size();++i) {
    if (joined && basis.boundary[i]) bottom.push_back(i);
    else {
      auto p=mesh.vertices[i]; p.z=flat_back ? 0.f : -p.z;
      bottom.push_back(std::uint32_t(mesh.vertices.size())); mesh.vertices.push_back(p);
    }
  }
  mesh.triangles=basis.triangles;
  for (const auto t:basis.triangles) mesh.triangles.push_back({bottom[t.c],bottom[t.b],bottom[t.a]});
  if (!joined) for (const auto edge:basis.rim) {
    const auto a=edge[0],b=edge[1];
    mesh.triangles.push_back({b,a,bottom[a]}); mesh.triangles.push_back({b,bottom[a],bottom[b]});
  }
  hide_slab_edges(mesh,basis.triangles.size());
  const auto start=std::chrono::steady_clock::now();
  std::vector<Vec3> rim_normals(basis.points.size());
  for (const auto edge:basis.rim) {
    const auto a=basis.points[edge[0]],b=basis.points[edge[1]];
    const auto normal=normalized({float(b.y-a.y),float(a.x-b.x),0});
    add(rim_normals[edge[0]],normal);add(rim_normals[edge[1]],normal);
  }
  // Supply the continuous field before fan construction, so only actual creases
  // need triangle-weighted normals. Keep the same top/bottom and rim tangents.
  std::vector<Vec3> continuous(mesh.vertices.size());
  for (std::uint32_t i=0;i<basis.points.size();++i) {
    Vec3 n{0,0,1};
    if (basis.boundary[i]) n=normalized(rim_normals[i]);
    else if (!basis.profile_gradient.empty()) {
      const auto g=basis.profile_gradient[i];
      const auto d=std::min(radius,basis.distance[i]);
      const auto scale=inflate ? intent.inflate_amount : radius-d;
      const auto z=inflate ? 2*basis.puff[i] : std::sqrt(std::max(0.,d*(2*radius-d)));
      const Vec3 candidate{float(-scale*g.x),float(-scale*g.y),float(z)};
      if (candidate.x*candidate.x+candidate.y*candidate.y+candidate.z*candidate.z>0) n=normalized(candidate);
    }
    // A shared rim vertex keeps its horizontal rim normal.
    continuous[i]=n;
    if (bottom[i]!=i) continuous[bottom[i]]=flat_back ? Vec3{0,0,-1} : Vec3{n.x,n.y,-n.z};
  }
  smooth_normals(mesh,intent.smoothing,intent.angle_limit ? intent.smoothing_angle : 180,continuous);
  if (forward && !inflate) {
    // Lift by the reached half thickness (depth/2 unless bevel bands meet first).
    float lift=0;
    for (const auto p:mesh.vertices) lift=std::max(lift,p.z);
    for (auto& p:mesh.vertices) p.z+=lift;
  }
  to_page_frame(mesh);
  if (normals_ms) *normals_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
  return mesh;
}
} // namespace vecto::solid
