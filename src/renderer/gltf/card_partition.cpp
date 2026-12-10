#include "card_partition.hpp"
#include "solid/render/scene.hpp"
#include "solid/render/ray_camera.hpp"
#include "vecto/core/gltf_source.hpp"
#include <glm/geometric.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <utility>
namespace vecto::renderer::gltf {
namespace {
using Point=glm::dvec3;
constexpr std::size_t none=std::numeric_limits<std::size_t>::max();
constexpr std::size_t max_fragments=32768,max_vertices=65536,max_plane_tests=1048576;
Point map(const solid::Transform& transform,Point p) {
  const auto& m=transform.values;
  return {m[0]*p.x+m[1]*p.y+m[2]*p.z+m[3],m[4]*p.x+m[5]*p.y+m[6]*p.z+m[7],m[8]*p.x+m[9]*p.y+m[10]*p.z+m[11]};
}
bool unit_card(const solid::Mesh& mesh) {
  return mesh.vertices.size()==4 && mesh.triangles.size()==2 &&
      std::ranges::all_of(mesh.vertices,[](const auto p){return p.y==0 && std::abs(p.x)==1 && std::abs(p.z)==1;});
}
struct Bounds final {Point low{},high{};};
Bounds bounds(const solid::Mesh& mesh) {
  Bounds result;bool first=true;
  for(const auto p:mesh.vertices) {
    const Point point{p.x,p.y,p.z};
    if(first){result.low=result.high=point;first=false;}
    else for(unsigned i=0;i<3;++i){result.low[i]=std::min(result.low[i],point[i]);result.high[i]=std::max(result.high[i],point[i]);}
  }
  return result;
}
struct Vertex final {Point position;core::GltfVertex attributes;};
using Polygon=std::vector<Vertex>;
Vertex interpolate(const Vertex& a,const Vertex& b,double t) {
  Vertex v;v.position=a.position+(b.position-a.position)*t;
  const auto mix=[t](float x,float y){return float(double(x)+(double(y)-x)*t);};
  for(unsigned i=0;i<3;++i)v.attributes.normal[i]=mix(a.attributes.normal[i],b.attributes.normal[i]);
  const Point normal{v.attributes.normal[0],v.attributes.normal[1],v.attributes.normal[2]};
  // Opposing valid source normals may cancel exactly at the new split vertex.
  // Keep a deterministic endpoint normal instead of passing a zero tangent frame.
  if(glm::dot(normal,normal)<1e-24)v.attributes.normal=t<=.5?a.attributes.normal:b.attributes.normal;
  for(unsigned i=0;i<4;++i) {
    v.attributes.tangent[i]=mix(a.attributes.tangent[i],b.attributes.tangent[i]);
    v.attributes.color[i]=mix(a.attributes.color[i],b.attributes.color[i]);
  }
  for(unsigned set=0;set<2;++set)for(unsigned i=0;i<2;++i)v.attributes.uv[set][i]=mix(a.attributes.uv[set][i],b.attributes.uv[set][i]);
  return v;
}
struct Plane final {Point origin{},normal{};double epsilon{};};
Plane plane(const Polygon& polygon,const solid::Transform& transform) {
  Plane result;result.origin=map(transform,polygon[0].position);
  const auto x=map(transform,polygon[1].position)-result.origin,z=map(transform,polygon[2].position)-result.origin;
  result.normal=glm::cross(x,z);const double length=glm::length(result.normal);
  if(!std::isfinite(length))throw std::runtime_error("Filament alpha plane has a nonfinite transform");
  if(length>0)result.normal/=length;
  result.epsilon=1e-7*std::max({1.,glm::length(x),glm::length(z)});return result;
}
int camera_side(const Plane& plane,const solid::RayCamera& camera) {
  const auto& m=camera.world_from_view;const Point forward{m[2],m[6],m[10]};
  double side=camera.orthographic?-glm::dot(forward,plane.normal):glm::dot(Point{m[3],m[7],m[11]}-plane.origin,plane.normal);
  if(side==0)side=-glm::dot(forward,plane.normal);
  return side>=0?1:0;
}
Polygon card() {
  Polygon result;
  for(const Point p:std::array<Point,4>{{{-1,0,-1},{-1,0,1},{1,0,1},{1,0,-1}}}) {
    Vertex v;v.position=p;v.attributes.normal={0,1,0};v.attributes.uv[0]={float((p.x+1)*.5),float((p.z+1)*.5)};result.push_back(v);
  }
  return result;
}
Polygon triangle(const solid::Mesh& mesh,std::size_t face) {
  const auto t=mesh.triangles[face];const std::array indices{t.a,t.b,t.c};
  const auto n=mesh.normal_triangles.empty()?t:mesh.normal_triangles.at(face);const std::array normals{n.a,n.b,n.c};
  const auto a=mesh.vertices.at(t.a),b=mesh.vertices.at(t.b),c=mesh.vertices.at(t.c);
  const auto flat=glm::cross(Point{b.x-a.x,b.y-a.y,b.z-a.z},Point{c.x-a.x,c.y-a.y,c.z-a.z});
  Polygon result;result.reserve(3);
  for(unsigned i=0;i<3;++i) {
    Vertex v;const auto p=mesh.vertices.at(indices[i]);v.position={p.x,p.y,p.z};
    if(mesh.normals.empty())v.attributes.normal={float(flat.x),float(flat.y),float(flat.z)};
    else {const auto normal=mesh.normals.at(normals[i]);v.attributes.normal={normal.x,normal.y,normal.z};}
    if(!mesh.surface.empty()) {
      const auto& surface=mesh.surface.at(indices[i]);
      for(unsigned j=0;j<4;++j){v.attributes.tangent[j]=surface.tangent[j];v.attributes.color[j]=surface.color[j];}
      for(unsigned set=0;set<2;++set)for(unsigned j=0;j<2;++j)v.attributes.uv[set][j]=surface.uv[set][j];
    }
    result.push_back(v);
  }
  return result;
}
CardPartition::Fragment append(core::GltfPrimitive& target,const Polygon& polygon,std::size_t group) {
  CardPartition::Fragment result;result.group=group;result.offset=static_cast<std::uint32_t>(target.indices.size());
  const auto base=static_cast<std::uint32_t>(target.vertices.size());bool first=true;
  for(const auto& vertex:polygon) {
    auto v=vertex.attributes;
    const Point normal{v.normal[0],v.normal[1],v.normal[2]};const auto magnitude=glm::length(normal);
    if(magnitude>0)for(unsigned axis=0;axis<3;++axis)v.normal[axis]=float(normal[axis]/magnitude);
    if(target.has_tangents && magnitude>0) {
      const auto n=normal/magnitude;Point tangent{v.tangent[0],v.tangent[1],v.tangent[2]};
      tangent-=n*glm::dot(n,tangent);auto length=glm::length(tangent);
      // Opposing input tangents can cancel at a split. Use a stable orthogonal
      // frame there; otherwise preserve the interpolated direction and handedness.
      if(!(length>1e-12)) {tangent=glm::cross(n,std::abs(n.x)<.9?Point{1,0,0}:Point{0,1,0});length=glm::length(tangent);}
      for(unsigned axis=0;axis<3;++axis)v.tangent[axis]=float(tangent[axis]/length);
    }
    v.tangent[3]=v.tangent[3]<0?-1.f:1.f;
    for(unsigned axis=0;axis<3;++axis) {
      v.position[axis]=float(vertex.position[axis]);
      if(first)result.minimum[axis]=result.maximum[axis]=v.position[axis];
      else {result.minimum[axis]=std::min(result.minimum[axis],v.position[axis]);result.maximum[axis]=std::max(result.maximum[axis],v.position[axis]);}
      if(!target.bounds.valid)target.bounds.minimum[axis]=target.bounds.maximum[axis]=v.position[axis];
      else {target.bounds.minimum[axis]=std::min(target.bounds.minimum[axis],double(v.position[axis]));target.bounds.maximum[axis]=std::max(target.bounds.maximum[axis],double(v.position[axis]));}
    }
    first=false;target.bounds.valid=true;target.vertices.push_back(v);
  }
  for(std::uint32_t i=1;i+1<polygon.size();++i)target.indices.insert(target.indices.end(),{base,base+i,base+i+1});
  result.count=static_cast<std::uint32_t>(target.indices.size())-result.offset;return result;
}
}
struct CardPartition::State final {
  struct Source final {
    std::size_t instance{};solid::Transform transform;
    std::shared_ptr<const solid::Mesh> mesh;std::uint32_t paint_tie{},region{};bool artwork{};
    bool operator==(const Source&) const=default;
  };
  struct Node final {Plane plane;std::array<std::size_t,2> children{none,none};std::vector<std::size_t> coplanar;};
  std::vector<Source> sources;
  std::vector<Bounds> local_bounds;
  std::vector<bool> selected;
  std::vector<Node> nodes;
  std::map<std::uint32_t,std::size_t> roots;
  std::vector<Fragment> fragments;
  std::vector<Group> groups;
  std::vector<std::uint32_t> paint_ties;
};
CardPartition::CardPartition():state_(std::make_unique<State>()){}
CardPartition::~CardPartition()=default;
bool CardPartition::active() const{return !state_->nodes.empty();}
const std::vector<CardPartition::Fragment>& CardPartition::fragments() const{return state_->fragments;}
const std::vector<CardPartition::Group>& CardPartition::groups() const{return state_->groups;}
bool CardPartition::update(const solid::Scene& scene,const solid::RayCamera& camera) {
  auto next=std::make_unique<State>();
  for(std::size_t i=0;i<scene.instances.size();++i) {
    const auto& instance=scene.instances[i];const auto& material=scene.materials.at(instance.material);
    const bool artwork=material.canvas_texture!=~0u;
    if((instance.visibility_mask&solid::kVisibilityCamera) && instance.light_index==~0u && (artwork || (material.gltf && material.alpha_mode==2))) {
      if(next->sources.size()>=max_fragments)throw std::runtime_error("Filament alpha participant capacity exceeded");
      next->sources.push_back({i,instance.world_from_local,scene.meshes.at(instance.mesh),instance.paint_tie,instance.primary_region,artwork});
    }
  }
  const bool same=next->sources==state_->sources;
  if(same){next->local_bounds=state_->local_bounds;next->selected=state_->selected;}
  else {
    std::map<const solid::Mesh*,Bounds> cached;
    for(std::size_t i=0;i<state_->sources.size();++i)cached.emplace(state_->sources[i].mesh.get(),state_->local_bounds[i]);
    for(const auto& source:next->sources) {
      auto found=cached.find(source.mesh.get());
      if(found==cached.end())found=cached.emplace(source.mesh.get(),bounds(*source.mesh)).first;
      next->local_bounds.push_back(found->second);next->selected.push_back(source.artwork);
    }
  }
  struct Interval final {std::size_t source;double near,far;};
  std::map<std::uint32_t,std::vector<Interval>> regions;
  const Point forward{camera.world_from_view[2],camera.world_from_view[6],camera.world_from_view[10]};
  for(std::size_t i=0;i<next->sources.size();++i) {
    const auto& source=next->sources[i];const auto& box=next->local_bounds[i];const auto center=(box.low+box.high)*.5,half=(box.high-box.low)*.5;
    const auto world=map(source.transform,center);double extent{};
    for(unsigned axis=0;axis<3;++axis){auto point=center;point[axis]+=half[axis];extent+=std::abs(glm::dot(map(source.transform,point)-world,forward));}
    const auto depth=glm::dot(world,forward);regions[source.region].push_back({i,depth-extent,depth+extent});
  }
  for(auto& [region,intervals]:regions) {
    static_cast<void>(region);std::ranges::sort(intervals,[](const auto& a,const auto& b){return a.far>b.far;});
    for(std::size_t begin=0;begin<intervals.size();) {
      std::size_t end=begin+1;double near=intervals[begin].near;bool anchor=next->selected[intervals[begin].source];
      while(end<intervals.size()) {
        const double epsilon=1e-6*std::max({1.,std::abs(near),std::abs(intervals[end].far)});
        if(near>intervals[end].far+epsilon)break;
        near=std::min(near,intervals[end].near);anchor=anchor || next->selected[intervals[end].source];++end;
      }
      if(anchor)for(auto i=begin;i<end;++i)next->selected[intervals[i].source]=true;
      begin=end;
    }
  }
  if(same && next->selected==state_->selected)return false;
  if(std::ranges::count(next->selected,true)<2){state_=std::move(next);return true;}
  std::size_t vertices{},tests{},input_vertices{};
  struct Pending final {std::size_t node;Polygon polygon;};
  for(std::size_t source_index=0;source_index<next->sources.size();++source_index) {
    if(!next->selected[source_index])continue;
    const auto& source=next->sources[source_index];
    if(source.artwork && !unit_card(*source.mesh))throw std::runtime_error("Filament artwork partition requires canonical planes");
    const auto faces=source.artwork?1:source.mesh->triangles.size();const auto corners=source.artwork?4u:3u;
    if(faces>(max_vertices-input_vertices)/corners)throw std::runtime_error("Filament alpha source exceeds partition geometry budget");
    input_vertices+=faces*corners;
    const auto group=next->groups.size();auto geometry=std::make_shared<core::GltfPrimitive>();
    geometry->uv_sets=source.artwork?1:source.mesh->surface.empty()?0:3;
    geometry->has_tangents=!source.artwork && !source.mesh->surface.empty() && std::ranges::all_of(source.mesh->surface,[](const auto& v){return v.tangent[3]!=0;});
    next->groups.push_back({source.instance,geometry,{}});
    for(std::size_t face=0;face<faces;++face) {
      auto polygon=source.artwork?card():triangle(*source.mesh,face);const auto source_plane=plane(polygon,source.transform);
      if(glm::dot(source_plane.normal,source_plane.normal)==0)continue; // Zero-area input has no raster coverage.
      auto root=next->roots.find(source.region);
      if(root==next->roots.end()) {
        if(next->nodes.size()>=max_fragments)throw std::runtime_error("Filament alpha partition node budget exceeded");
        root=next->roots.emplace(source.region,next->nodes.size()).first;next->nodes.push_back({source_plane,{none,none},{}});
      }
      std::size_t pending_vertices=polygon.size();std::vector<Pending> pending;pending.push_back({root->second,std::move(polygon)});
      while(!pending.empty()) {
        auto item=std::move(pending.back());pending.pop_back();pending_vertices-=item.polygon.size();tests+=item.polygon.size();
        if(tests>max_plane_tests)throw std::runtime_error("Filament alpha partition complexity budget exceeded");
        const auto splitter=next->nodes[item.node].plane;
        std::vector<double> distances;distances.reserve(item.polygon.size());bool negative{},positive{};
        for(const auto& vertex:item.polygon) {
          double distance=glm::dot(map(source.transform,vertex.position)-splitter.origin,splitter.normal);
          if(std::abs(distance)<=splitter.epsilon)distance=0;
          negative|=distance<0;positive|=distance>0;distances.push_back(distance);
        }
        if(!negative && !positive) {
          if(next->fragments.size()>=max_fragments || item.polygon.size()>max_vertices-vertices)
            throw std::runtime_error("Filament alpha partition geometry budget exceeded");
          vertices+=item.polygon.size();next->nodes[item.node].coplanar.push_back(next->fragments.size());
          next->groups[group].fragments.push_back(next->fragments.size());next->fragments.push_back(append(*geometry,item.polygon,group));next->paint_ties.push_back(source.paint_tie);continue;
        }
        std::array<Polygon,2> halves;
        if(negative && positive) {
          for(std::size_t i=0;i<item.polygon.size();++i) {
            const auto j=(i+1)%item.polygon.size();const auto& a=item.polygon[i];const auto& b=item.polygon[j];const auto da=distances[i],db=distances[j];
            if(da<=0)halves[0].push_back(a);
            if(da>=0)halves[1].push_back(a);
            if((da<0 && db>0) || (da>0 && db<0)) {
              const auto intersection=interpolate(a,b,da/(da-db));halves[0].push_back(intersection);halves[1].push_back(intersection);
            }
          }
        } else halves[positive?1:0]=std::move(item.polygon);
        for(unsigned side=0;side<2;++side)if(halves[side].size()>=3) {
          auto child=next->nodes[item.node].children[side];
          if(child==none) {
            if(next->nodes.size()>=max_fragments)throw std::runtime_error("Filament alpha partition node budget exceeded");
            child=next->nodes.size();next->nodes[item.node].children[side]=child;next->nodes.push_back({source_plane,{none,none},{}});
          }
          if(halves[side].size()>max_vertices-vertices-pending_vertices)throw std::runtime_error("Filament alpha partition staging budget exceeded");
          pending_vertices+=halves[side].size();pending.push_back({child,std::move(halves[side])});
        }
      }
    }
  }
  for(auto& node:next->nodes)std::stable_sort(node.coplanar.begin(),node.coplanar.end(),[&](auto a,auto b){return next->paint_ties[a]<next->paint_ties[b];});
  state_=std::move(next);return true;
}
std::vector<std::uint16_t> CardPartition::blend_order(const solid::RayCamera& camera) const {
  const auto& state=*state_;std::vector<std::uint16_t> result(state.fragments.size());
  struct Visit final {std::size_t node;bool emit;};
  std::vector<Visit> stack;std::size_t rank{};
  for(const auto& [region,root]:state.roots) {static_cast<void>(region);stack.push_back({root,false});}
  while(!stack.empty()) {
    const auto visit=stack.back();stack.pop_back();const auto& node=state.nodes[visit.node];
    if(visit.emit){for(const auto fragment:node.coplanar)result[fragment]=static_cast<std::uint16_t>(rank++);continue;}
    const auto near=static_cast<unsigned>(camera_side(node.plane,camera)),far=1u-near;
    if(node.children[near]!=none)stack.push_back({node.children[near],false});
    stack.push_back({visit.node,true});
    if(node.children[far]!=none)stack.push_back({node.children[far],false});
  }
  return result;
}
}
