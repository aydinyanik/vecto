#include "vecto/platform/environment.hpp"
#include "geometry.hpp"
#include <filament/Engine.h>
#include <filament/VertexBuffer.h>
#include <filament/IndexBuffer.h>
#include <filament/MorphTargetBuffer.h>
#include <geometry/SurfaceOrientation.h>
#include <math/quat.h>
#include <math/mat3.h>
#include <limits>
#include <math/vec2.h>
#include <math/vec3.h>
#include <math/vec4.h>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
namespace vecto::renderer::gltf {
namespace {
using namespace filament;
template<class T> backend::BufferDescriptor upload(std::vector<T>&& data) {
  auto owner=std::make_unique<std::vector<T>>(std::move(data));
  backend::BufferDescriptor descriptor(owner->data(),owner->size()*sizeof(T));
  descriptor.setCallback([](void*,std::size_t,void* pointer) {delete static_cast<std::vector<T>*>(pointer);},owner.release());
  return descriptor;
}
struct Vertex final {
  math::float3 position;
  math::quatf tangent;
  math::float2 uv0,uv1;
  math::float4 color,weights;
  math::ushort4 joints;
};
static_assert(sizeof(DisplacementSteps)==64,"CUSTOM0..3 are four float4 at 16-byte offsets");
struct OrientationInput final {
  std::vector<math::float3> positions,normals;
  std::vector<math::float4> tangents;
  std::vector<math::float2> uv;
  std::vector<math::uint3> triangles;
};
std::unique_ptr<geometry::SurfaceOrientation> orientation(const core::GltfPrimitive& source,unsigned uv,
                                                        const core::GltfMorph* morph=nullptr) {
  OrientationInput data; const auto count=source.vertices.size();
  data.positions.resize(count); data.normals.resize(count); data.tangents.resize(count); data.uv.resize(count);
  data.triangles.resize(source.indices.size()/3);
  for (std::size_t i=0;i<count;++i) {
    const auto& v=source.vertices[i];
    data.positions[i]={v.position[0],v.position[1],v.position[2]}; data.normals[i]={v.normal[0],v.normal[1],v.normal[2]};
    data.tangents[i]={v.tangent[0],v.tangent[1],v.tangent[2],v.tangent[3]};
    // UV set 2 is the shared-layer sentinel for normal-only tangent frames.
    if (uv<v.uv.size()) data.uv[i]={v.uv[uv][0],v.uv[uv][1]};
    if (morph) {
      if (!morph->position.empty()) for (unsigned k=0;k<3;++k) data.positions[i][k]+=morph->position[i][k];
      if (!morph->normal.empty()) for (unsigned k=0;k<3;++k) data.normals[i][k]+=morph->normal[i][k];
      if (!morph->tangent.empty()) for (unsigned k=0;k<3;++k) data.tangents[i][k]+=morph->tangent[i][k];
    }
  }
  for (std::size_t i=0;i<data.triangles.size();++i) data.triangles[i]={source.indices[i*3],source.indices[i*3+1],source.indices[i*3+2]};
  geometry::SurfaceOrientation::Builder builder; builder.vertexCount(count);
  if (source.generated_normals && morph) builder.positions(data.positions.data()).triangleCount(data.triangles.size()).triangles(data.triangles.data());
  else {
    builder.normals(data.normals.data());
    if (source.has_tangents) builder.tangents(data.tangents.data());
    else if (uv<2 && (source.uv_sets&(1U<<uv))) builder.uvs(data.uv.data()).positions(data.positions.data()).triangleCount(data.triangles.size()).triangles(data.triangles.data());
  }
  std::unique_ptr<geometry::SurfaceOrientation> result(builder.build());
  if (!result) throw std::runtime_error("Cannot construct glTF tangent frames");
  return result;
}
// The admitted scene geometry budget includes this topology/UV cache and its two
// per-pose accumulators. Positions and normals are never cached across poses.
struct UvFrames final {
  struct Basis final {float s1{},s2{},t1{},t2{},inverse{};bool degenerate{};};
  std::vector<math::float2> uv;
  std::vector<std::uint32_t> indices;
  std::vector<Basis> basis;
  std::vector<math::float3> tangent,bitangent;
  unsigned set{~0u};
  void write(const core::GltfPrimitive& source,unsigned normal_uv,std::vector<Vertex>& output) {
    const auto count=source.vertices.size();
    bool changed=set!=normal_uv || indices!=source.indices || uv.size()!=count;
    if(!changed)for(std::size_t i=0;i<count;++i)if(uv[i].x!=source.vertices[i].uv[normal_uv][0] || uv[i].y!=source.vertices[i].uv[normal_uv][1]){changed=true;break;}
    if(changed) {
      set=normal_uv;indices=source.indices;uv.resize(count);basis.resize(indices.size()/3);
      for(std::size_t i=0;i<count;++i)uv[i]={source.vertices[i].uv[normal_uv][0],source.vertices[i].uv[normal_uv][1]};
      for(std::size_t i=0;i<basis.size();++i) {
        const auto a=uv[indices[i*3]],b=uv[indices[i*3+1]],c=uv[indices[i*3+2]];auto& v=basis[i];
        v.s1=b.x-a.x;v.s2=c.x-a.x;v.t1=b.y-a.y;v.t2=c.y-a.y;
        const float determinant=v.s1*v.t2-v.s2*v.t1;v.degenerate=determinant==0;v.inverse=v.degenerate?0:1.f/determinant;
      }
    }
    tangent.assign(count,{});bitangent.assign(count,{});
    for(std::size_t i=0;i<basis.size();++i) {
      const auto a=indices[i*3],b=indices[i*3+1],c=indices[i*3+2];const auto& v=basis[i];
      const auto p=[&](std::size_t j){const auto& q=source.vertices[j].position;return math::float3{q[0],q[1],q[2]};};
      math::float3 t,u;
      if(v.degenerate) {
        const auto& q=source.vertices[a].normal;const math::float3 n{q[0],q[1],q[2]};
        t=cross(n,math::float3{1,0,0});float length=dot(t,t);
        if(length<=std::numeric_limits<float>::epsilon()){t=cross(n,math::float3{0,1,0});length=dot(t,t);}
        t/=length;u=cross(n,t);
      } else {const auto x=p(b)-p(a),y=p(c)-p(a);t=(v.t2*x-v.t1*y)*v.inverse;u=(v.s1*y-v.s2*x)*v.inverse;}
      tangent[a]+=t;tangent[b]+=t;tangent[c]+=t;bitangent[a]+=u;bitangent[b]+=u;bitangent[c]+=u;
    }
    for(std::size_t i=0;i<count;++i) {
      const auto& q=source.vertices[i].normal;const math::float3 n{q[0],q[1],q[2]};const auto t=normalize(tangent[i]-n*dot(n,tangent[i]));
      const auto b=dot(cross(n,tangent[i]),bitangent[i])<0?cross(t,n):cross(n,t);
      output[i].tangent=math::mat3f::packTangentFrame({t,b,n});
    }
  }
};
std::vector<Vertex> vertex_data(const core::GltfPrimitive& source,unsigned normal_uv,UvFrames* frames=nullptr) {
  const auto start=std::chrono::steady_clock::now();
  const auto count=source.vertices.size();std::vector<Vertex> upload(count);
  for (std::size_t i=0;i<count;++i) {
    const auto& v=source.vertices[i]; auto& out=upload[i];
    out.position={v.position[0],v.position[1],v.position[2]}; out.uv0={v.uv[0][0],v.uv[0][1]}; out.uv1={v.uv[1][0],v.uv[1][1]};
    out.color={v.color[0],v.color[1],v.color[2],v.color[3]}; out.weights={v.weights[0],v.weights[1],v.weights[2],v.weights[3]};
    out.joints={v.joints[0],v.joints[1],v.joints[2],v.joints[3]};
  }
  const auto copied=std::chrono::steady_clock::now();
  if(count && frames && !source.has_tangents && normal_uv<2 && (source.uv_sets&(1u<<normal_uv)))frames->write(source,normal_uv,upload);
  else if (count) orientation(source,normal_uv)->getQuats(&upload[0].tangent,count,sizeof(Vertex));
  if(count && frames && !source.has_tangents && normal_uv<2 && (source.uv_sets&(1u<<normal_uv)) && vecto::platform::environment_set("VECTO_FILAMENT_TANGENT_VERIFY")) {
    const auto compare=[&](const core::GltfPrimitive& input,const std::vector<Vertex>& actual) {
      std::vector<math::quatf> expected(count);orientation(input,normal_uv)->getQuats(expected.data(),count);
      for(std::size_t i=0;i<count;++i)for(unsigned k=0;k<4;++k)
        if(!(std::abs(actual[i].tangent[k]-expected[i][k])<.00005f))throw std::runtime_error("Cached GLTF tangent differs from pinned orientation");
    };
    compare(source,upload);
    static thread_local bool degenerate_verified=false;
    if(!degenerate_verified) {
      auto degenerate=source;for(auto& vertex:degenerate.vertices)vertex.uv[normal_uv]={0,0};
      std::vector<Vertex> actual(count);UvFrames check;check.write(degenerate,normal_uv,actual);compare(degenerate,actual);
      // Reusing the same cache with the real UVs verifies UV-change invalidation.
      check.write(source,normal_uv,actual);compare(source,actual);degenerate_verified=true;
    }
  }
  if(vecto::platform::environment_set("VECTO_FILAMENT_LATENCY_TRACE"))std::fprintf(stderr,"Filament vertices count=%zu normal_uv=%u supplied_tangents=%d copy_ms=%.3f orientation_ms=%.3f\n",count,normal_uv,source.has_tangents,std::chrono::duration<double,std::milli>(copied-start).count(),std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-copied).count());
  return upload;
}
}
struct Geometry::State final {
  filament::Engine& engine;
  std::vector<Vertex> upload;
  UvFrames frames;
  std::vector<std::uint32_t> topology,indices,edges;
  unsigned normal_uv{};
  std::size_t index_count{};
  filament::VertexBuffer* vertices{};
  filament::IndexBuffer *triangles{},*lines{};
  filament::MorphTargetBuffer* morphs{};
  explicit State(filament::Engine& e):engine(e) {}
  ~State() {
    if (morphs) engine.destroy(morphs);
    if (lines) engine.destroy(lines);
    if (triangles) engine.destroy(triangles);
    if (vertices) engine.destroy(vertices);
  }
};
core::GltfPrimitive wire_primitive(const core::GltfPrimitive& source,const std::vector<std::uint8_t>& hidden,
                                   std::vector<WireCorner>& wire) {
  auto result=source;
  const auto corners=source.indices.size()/3*3;
  result.vertices.clear();
  result.vertices.reserve(corners);
  result.indices.resize(corners);
  for (auto& morph:result.morphs) {
    morph.position.clear();
    morph.normal.clear();
    morph.tangent.clear();
  }
  wire.assign(corners,{});
  for (std::size_t corner=0;corner<corners;++corner) {
    const auto index=source.indices[corner];
    result.vertices.push_back(source.vertices.at(index));
    result.indices[corner]=std::uint32_t(corner);
    for (std::size_t target=0;target<source.morphs.size();++target) {
      const auto& from=source.morphs[target];
      auto& to=result.morphs[target];
      if (!from.position.empty()) to.position.push_back(from.position.at(index));
      if (!from.normal.empty()) to.normal.push_back(from.normal.at(index));
      if (!from.tangent.empty()) to.tangent.push_back(from.tangent.at(index));
    }
    const auto face=corner/3;
    const auto bits=face<hidden.size()?hidden[face]:std::uint8_t{0};
    auto& value=wire[corner].value;
    value[corner%3]=1;
    value[3]=16.f+float(bits);
  }
  return result;
}
Geometry::Geometry(filament::Engine& engine,const core::GltfPrimitive& source,unsigned normal_uv,
                   std::vector<DisplacementSteps> steps,std::vector<WireCorner> wire)
    :state_(std::make_unique<State>(engine)) {
  using namespace filament; auto& s=*state_; const auto count=source.vertices.size();
  s.upload=vertex_data(source,normal_uv,&s.frames); s.indices=source.indices; s.index_count=s.indices.size(); s.edges.reserve(s.indices.size()*2);
  const bool diced=!steps.empty();
  const bool wired=!wire.empty();
  if (diced && steps.size()!=count) throw std::runtime_error("Diced glTF geometry needs one step record per vertex");
  if (wired && wire.size()!=count) throw std::runtime_error("Wireframe glTF geometry needs one corner record per vertex");
  static_assert(sizeof(WireCorner)==16,"CUSTOM4 is one float4");
  s.normal_uv=normal_uv; if (source.morphs.empty() && !diced) s.topology=source.indices;
  for (std::size_t i=0;i<s.indices.size();i+=3) {
    const auto a=s.indices[i],b=s.indices[i+1],c=s.indices[i+2]; s.edges.insert(s.edges.end(),{a,b,b,c,c,a});
  }
  auto builder=VertexBuffer::Builder();
  const std::uint8_t wire_buffer=diced?2:1;
  builder.vertexCount(std::uint32_t(count)).bufferCount(std::uint8_t(wire_buffer+(wired?1:0)))
      .attribute(VertexAttribute::POSITION,0,VertexBuffer::AttributeType::FLOAT3,offsetof(Vertex,position),sizeof(Vertex))
      .attribute(VertexAttribute::TANGENTS,0,VertexBuffer::AttributeType::FLOAT4,offsetof(Vertex,tangent),sizeof(Vertex))
      .attribute(VertexAttribute::UV0,0,VertexBuffer::AttributeType::FLOAT2,offsetof(Vertex,uv0),sizeof(Vertex))
      .attribute(VertexAttribute::UV1,0,VertexBuffer::AttributeType::FLOAT2,offsetof(Vertex,uv1),sizeof(Vertex))
      .attribute(VertexAttribute::COLOR,0,VertexBuffer::AttributeType::FLOAT4,offsetof(Vertex,color),sizeof(Vertex))
      .attribute(VertexAttribute::BONE_INDICES,0,VertexBuffer::AttributeType::USHORT4,offsetof(Vertex,joints),sizeof(Vertex))
      .attribute(VertexAttribute::BONE_WEIGHTS,0,VertexBuffer::AttributeType::FLOAT4,offsetof(Vertex,weights),sizeof(Vertex));
  // The interpreter packages require CUSTOM0..3 (generate_materials.py): a diced mesh's steps,
  // else an alias of the color the vertex stage does not read there.
  const std::array customs{VertexAttribute::CUSTOM0,VertexAttribute::CUSTOM1,VertexAttribute::CUSTOM2,VertexAttribute::CUSTOM3};
  for (std::uint32_t i=0;i<customs.size();++i) {
    if (diced) builder.attribute(customs[i],1,VertexBuffer::AttributeType::FLOAT4,i*16,sizeof(DisplacementSteps));
    else builder.attribute(customs[i],0,VertexBuffer::AttributeType::FLOAT4,offsetof(Vertex,color),sizeof(Vertex));
  }
  // The Wireframe node's corners (sgFillWireframe), else the color alias (no edges).
  if (wired) builder.attribute(VertexAttribute::CUSTOM4,wire_buffer,VertexBuffer::AttributeType::FLOAT4,0,sizeof(WireCorner));
  else builder.attribute(VertexAttribute::CUSTOM4,0,VertexBuffer::AttributeType::FLOAT4,offsetof(Vertex,color),sizeof(Vertex));
  s.vertices=builder.build(engine);
  s.triangles=IndexBuffer::Builder().indexCount(std::uint32_t(s.indices.size())).bufferType(IndexBuffer::IndexType::UINT).build(engine);
  s.lines=IndexBuffer::Builder().indexCount(std::uint32_t(s.edges.size())).bufferType(IndexBuffer::IndexType::UINT).build(engine);
  if (!s.vertices || !s.triangles || !s.lines) throw std::runtime_error("glTF GPU geometry allocation failed");
  s.vertices->setBufferAt(engine,0,upload(std::move(s.upload)));
  if (diced) s.vertices->setBufferAt(engine,1,upload(std::move(steps)));
  if (wired) s.vertices->setBufferAt(engine,wire_buffer,upload(std::move(wire)));
  s.triangles->setBuffer(engine,upload(std::move(s.indices)));
  s.lines->setBuffer(engine,upload(std::move(s.edges)));
  if (!source.morphs.empty()) {
    s.morphs=MorphTargetBuffer::Builder().vertexCount(count).count(source.morphs.size()).withPositions(true).withTangents(true).build(engine);
    if (!s.morphs) throw std::runtime_error("glTF GPU morph allocation failed");
    std::vector<math::float3> deltas(count); std::vector<math::short4> tangents(count);
    for (std::size_t target=0;target<source.morphs.size();++target) {
      const auto& morph=source.morphs[target];
      for (std::size_t i=0;i<count;++i) deltas[i]=morph.position.empty()?math::float3{}:math::float3{morph.position[i][0],morph.position[i][1],morph.position[i][2]};
      orientation(source,normal_uv,&morph)->getQuats(tangents.data(),count);
      s.morphs->setPositionsAt(engine,target,deltas.data(),count); s.morphs->setTangentsAt(engine,target,tangents.data(),count);
    }
  }
}
bool Geometry::update(const core::GltfPrimitive& source,unsigned normal_uv) {
  // Posed frames keep their topology; refill the existing vertex buffer instead
  // of reallocating vertex, triangle and edge buffers for every sampled pose.
  auto& s=*state_;
  if (!source.morphs.empty() || s.topology.empty() || normal_uv!=s.normal_uv || source.indices!=s.topology) return false;
  const auto begin=std::chrono::steady_clock::now();auto data=vertex_data(source,normal_uv,&s.frames);const auto prepared=std::chrono::steady_clock::now();
  s.vertices->setBufferAt(s.engine,0,upload(std::move(data)));
  if(vecto::platform::environment_set("VECTO_FILAMENT_LATENCY_TRACE"))std::fprintf(stderr,"Filament geometry vertices=%zu prepare_ms=%.3f upload_ms=%.3f\n",source.vertices.size(),std::chrono::duration<double,std::milli>(prepared-begin).count(),std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-prepared).count());
  return true;
}
Geometry::~Geometry()=default;
filament::VertexBuffer* Geometry::vertices() const {return state_->vertices;}
filament::IndexBuffer* Geometry::triangles() const {return state_->triangles;}
filament::IndexBuffer* Geometry::lines() const {return state_->lines;}
filament::MorphTargetBuffer* Geometry::morphs() const {return state_->morphs;}
std::size_t Geometry::triangle_indices() const {return state_->index_count;}
}
