#pragma once
#include "solid/geometry/solid_mesh.hpp"
#include "vecto/core/solid_intent.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <span>
#include <stdexcept>

namespace vecto::solid {
namespace smoothing_detail {
struct Vector {
  double x{},y{},z{};
  Vector& operator+=(Vector b) {x+=b.x;y+=b.y;z+=b.z;return *this;}
  Vector operator*(double scale) const {return {x*scale,y*scale,z*scale};}
};
inline Vector difference(Vec3 a,Vec3 b) {return {double(a.x)-b.x,double(a.y)-b.y,double(a.z)-b.z};}
inline double dot(Vector a,Vector b) {return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Vector cross(Vector a,Vector b) {return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline double length(Vector a) {return std::sqrt(dot(a,a));}
inline Vec3 normalized(Vector a) {
  const auto size=length(a);
  if (!(size>0)) throw std::runtime_error("Solid has a zero surface normal");
  return {float(a.x/size),float(a.y/size),float(a.z/size)};
}
inline std::array<std::uint32_t,3> indices(Triangle t) {return {t.a,t.b,t.c};}
inline std::uint32_t& index(Triangle& t,unsigned corner) {return corner==0 ? t.a : corner==1 ? t.b : t.c;}
struct Face {Vector unit;std::array<Vector,3> weighted;};
inline Face face(const Mesh& mesh,Triangle t,core::SolidSmoothing mode,bool weighted=true) {
  const auto ids=indices(t);
  const auto normal=cross(difference(mesh.vertices[t.b],mesh.vertices[t.a]),
                          difference(mesh.vertices[t.c],mesh.vertices[t.a]));
  const auto area=length(normal); // Twice area; the common factor cancels on normalization.
  if (!(area>0)) throw std::runtime_error("Cannot smooth a degenerate solid triangle");
  Face result{normal*(1/area),{}};
  if (!weighted) return result;
  for (unsigned c=0;c<3;++c) {
    double weight=1;
    if (mode==core::SolidSmoothing::angle || mode==core::SolidSmoothing::angle_area) {
      const auto a=difference(mesh.vertices[ids[(c+1)%3]],mesh.vertices[ids[c]]);
      const auto b=difference(mesh.vertices[ids[(c+2)%3]],mesh.vertices[ids[c]]);
      weight=std::atan2(length(cross(a,b)),dot(a,b));
    }
    if (mode!=core::SolidSmoothing::angle) weight*=area;
    if (mode==core::SolidSmoothing::square_area) weight*=area;
    result.weighted[c]=result.unit*weight;
  }
  return result;
}
inline bool shared_edge(Triangle a,Triangle b,std::uint32_t vertex) {
  for (const auto x:indices(a)) if (x!=vertex)
    for (const auto y:indices(b)) if (x==y) return true;
  return false;
}
} // namespace smoothing_detail

// Phong weights use triangle corner angles and object-local face areas. Optional
// crease splitting leaves sharp extrusion caps/corners intact without unwelding
// the mesh used for ray intersections, watertightness and volume transport.
// Continuous unit normals can replace a single smooth fan, but never a crease.
inline void smooth_normals(Mesh& mesh,core::SolidSmoothing mode,double smoothing_angle=180,
                           std::span<const Vec3> continuous={}) {
  using namespace smoothing_detail;
  mesh.normals.clear();mesh.normal_triangles.clear();
  const bool curved=!continuous.empty();
  if (curved && continuous.size()!=mesh.vertices.size()) throw std::runtime_error("Solid curved normal count mismatch");
  if (smoothing_angle>=180) {
    if (curved) {mesh.normals.assign(continuous.begin(),continuous.end());return;}
    std::vector<Vector> sum(mesh.vertices.size());
    for (const auto t:mesh.triangles) {
      const auto f=face(mesh,t,mode);const auto ids=indices(t);
      for (unsigned c=0;c<3;++c) sum[ids[c]]+=f.weighted[c];
    }
    for (const auto n:sum) mesh.normals.push_back(normalized(n));
    return;
  }
  struct Corner {std::size_t face;unsigned corner;};
  const auto threshold=std::cos(smoothing_angle*3.14159265358979323846/180);
  std::vector<Face> faces;
  faces.reserve(mesh.triangles.size());mesh.normals.reserve(mesh.vertices.size());
  std::vector<std::size_t> offsets(mesh.vertices.size()+1);
  for (const auto t:mesh.triangles) for (const auto vertex:indices(t)) ++offsets[vertex+1];
  for (std::size_t i=1;i<offsets.size();++i) offsets[i]+=offsets[i-1];
  auto next_corner=offsets;
  std::vector<Corner> adjacent(mesh.triangles.size()*3);
  std::vector<bool> weighted(mesh.triangles.size(),!curved);
  mesh.normal_triangles.resize(mesh.triangles.size());
  for (std::size_t f=0;f<mesh.triangles.size();++f) {
    faces.push_back(face(mesh,mesh.triangles[f],mode,!curved));
    const auto ids=indices(mesh.triangles[f]);
    for (unsigned c=0;c<3;++c) adjacent[next_corner[ids[c]]++]={f,c};
  }
  std::vector<unsigned char> visited;
  std::vector<std::size_t> group;
  for (std::uint32_t vertex=0;vertex<mesh.vertices.size();++vertex) {
    const std::span<const Corner> corners(adjacent.data()+offsets[vertex],offsets[vertex+1]-offsets[vertex]);
    visited.assign(corners.size(),0);
    for (std::size_t seed=0;seed<corners.size();++seed) {
      if (visited[seed]) continue;
      group.clear();group.push_back(seed);visited[seed]=true;
      for (std::size_t cursor=0;cursor<group.size();++cursor) {
        const auto current=corners[group[cursor]].face;
        for (std::size_t next=0;next<corners.size();++next) {
          const auto candidate=corners[next].face;
          if (!visited[next] && smoothing_angle>0 && dot(faces[current].unit,faces[candidate].unit)>=threshold &&
              shared_edge(mesh.triangles[current],mesh.triangles[candidate],vertex)) {
            visited[next]=true;group.push_back(next);
          }
        }
      }
      const auto normal_index=std::uint32_t(mesh.normals.size());
      if (curved && group.size()==corners.size()) mesh.normals.push_back(continuous[vertex]);
      else {
        Vector sum;
        for (const auto member:group) {
          const auto corner=corners[member];
          if (!weighted[corner.face]) {
            faces[corner.face]=face(mesh,mesh.triangles[corner.face],mode);weighted[corner.face]=true;
          }
          sum+=faces[corner.face].weighted[corner.corner];
        }
        mesh.normals.push_back(normalized(sum));
      }
      const auto shared=mesh.normals[normal_index];
      for (const auto member:group) {
        const auto corner=corners[member];
        auto corner_index=normal_index;
        // Each neighbour in a chain is within the angle, but its ends can differ by far more,
        // and area weights let the large faces decide. A face the shared normal points behind
        // would shade as if lit from inside, so it keeps its own normal.
        if (dot({shared.x,shared.y,shared.z},faces[corner.face].unit)<=1e-3) {
          corner_index=std::uint32_t(mesh.normals.size());mesh.normals.push_back(normalized(faces[corner.face].unit));
        }
        index(mesh.normal_triangles[corner.face],corner.corner)=corner_index;
      }
    }
  }
}
// The algorithms above build in a +Y-up frame with +Z toward the viewer. Vecto's
// solid frame is +Y down with +Z away from the viewer: (x,y,z) -> (x,-y,-z) is a
// rotation about X, so winding and outward normals stay valid. Subtracting from +0
// keeps the resting plane at +0 rather than -0.
inline void to_page_frame(Mesh& mesh) {
  for (auto& p:mesh.vertices) {p.y=0.f-p.y;p.z=0.f-p.z;}
  for (auto& n:mesh.normals) {n.y=0.f-n.y;n.z=0.f-n.z;}
}
} // namespace vecto::solid
