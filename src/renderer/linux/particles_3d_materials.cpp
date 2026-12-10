#include "particles_3d_materials.hpp"
#include "particles_3d_layers.hpp"
#include "vecto/core/shader_program.hpp"
#include "vecto/core/shader_camera_view.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
namespace vecto::renderer::particles3d {
namespace {
constexpr std::size_t kLookMaterialWord=10;  // Life sample 0, word 2: read by no kernel.
// Words 32-48: Texture Coordinate's camera (core::shader::ShaderCamera) for particle World.
constexpr std::size_t kCameraWord=32;
constexpr std::size_t kRecordWords=52;

void push(std::vector<std::uint32_t>& table,float value) {table.push_back(std::bit_cast<std::uint32_t>(value));}

// Object Info Random of the 3D Particle System: the path tracer's per-object hash
// (gltf_material_transport.cpp) of its UUID text, instance 0.
float object_random(const core::Uuid& owner) {
  std::uint32_t h=2166136261u;
  for(const char c:owner.text())h=(h^std::uint8_t(c))*16777619u;
  h=h*747796405u+2891336453u;
  h=((h>>((h>>28u)+4u))^h)*277803737u;
  h=(h>>22u)^h;
  return float(h>>8u)*(1.f/16777216.f);
}

// The camera as particle_material.glsl reads it, in World (stable-origin-relative) coordinates:
// the eye of a perspective camera, else the direction toward an orthographic one.
std::array<float,4> camera_toward(const core::Particle3DFrame& frame) {
  const auto rows=projection_rows(frame.camera,frame.output_from_world);
  const auto r=[&](int row,int column){return double(rows[std::size_t(row*4+column)]);};
  const double det=r(0,0)*(r(1,1)*r(2,2)-r(1,2)*r(2,1))-r(0,1)*(r(1,0)*r(2,2)-r(1,2)*r(2,0))+
      r(0,2)*(r(1,0)*r(2,1)-r(1,1)*r(2,0));
  const bool orthographic=std::abs(r(2,0))+std::abs(r(2,1))+std::abs(r(2,2))<1e-12 || std::abs(det)<1e-18;
  if(orthographic) {
    // Camera depth grows away from the camera.
    const double length=std::sqrt(r(3,0)*r(3,0)+r(3,1)*r(3,1)+r(3,2)*r(3,2));
    if(!(length>0))return {0,0,-1,1};
    return {float(-r(3,0)/length),float(-r(3,1)/length),float(-r(3,2)/length),1};
  }
  // The eye: where the x, y and w rows all vanish (Cramer's rule on -translation).
  const std::array<double,3> b{-r(0,3),-r(1,3),-r(2,3)};
  const auto solve=[&](int column) {
    std::array<std::array<double,3>,3> m{};
    for(int i=0;i<3;++i)for(int j=0;j<3;++j)m[std::size_t(i)][std::size_t(j)]=j==column?b[std::size_t(i)]:r(i,j);
    const double d=m[0][0]*(m[1][1]*m[2][2]-m[1][2]*m[2][1])-m[0][1]*(m[1][0]*m[2][2]-m[1][2]*m[2][0])+
        m[0][2]*(m[1][0]*m[2][1]-m[1][1]*m[2][0]);
    return float(d/det);
  };
  return {solve(0),solve(1),solve(2),0};
}
} // namespace

bool particle_materials(const core::Particle3DFrame& frame) noexcept {
  return std::ranges::any_of(frame.looks,[](const core::Particle3DLook& look){return look.material.has_value();});
}

void append_particle_materials(const core::Particle3DFrame& frame,std::vector<std::uint32_t>& table,
    std::size_t looks,std::size_t stride) {
  if(!particle_materials(frame))return;
  // Stored Local positions to World: the inverse of the World output map after the Local one.
  const auto world_from_output=core::inverse(frame.output_from_world).value_or(core::SpatialMatrix{});
  const auto world_from_local=core::compose(world_from_output,frame.output_from_local);
  const auto origin=world_from_local.map({});
  const auto toward=camera_toward(frame);
  // Texture Coordinate Camera and Window (shader-graph.md 5.3) of particle World points.
  const auto camera=core::shader::shader_camera(frame.camera,frame.output_from_world);
  const float random=object_random(frame.owner);
  for(std::size_t look=0;look<frame.looks.size();++look) {
    const auto& material=frame.looks[look].material;
    if(!material)continue;
    const auto record=table.size();
    table[looks+look*stride+kLookMaterialWord]=std::uint32_t(record);
    for(float value:material->base_color)push(table,value);
    push(table,material->opacity);
    for(float value:material->emission)push(table,value);
    table.push_back((material->unlit?1u:0u)|(toward[3]!=0?2u:0u)|(material->from_object?4u:0u));
    table.push_back(0u);  // Program words, below.
    table.push_back(0u);  // Pool.
    for(std::size_t k=0;k<3;++k)push(table,toward[k]);
    push(table,random);
    push(table,float(origin.x));push(table,float(origin.y));push(table,float(origin.z));
    table.push_back(0u);
    for(std::size_t row=0;row<3;++row)
      for(std::size_t column=0;column<4;++column)push(table,float(world_from_local.m[row*4+column]));
    table.resize(record+kCameraWord,0u);
    for(float value:camera.camera_from_world)push(table,value);
    for(float value:camera.projection)push(table,value);
    push(table,camera.mode);
    table.resize(record+kRecordWords,0u);
    if(const auto& program=material->program) {
      table[record+8]=std::uint32_t(table.size());
      table.insert(table.end(),program->words.begin(),program->words.end());
      table[record+9]=std::uint32_t(table.size());
      for(float value:program->pool)push(table,value);
    }
  }
}
} // namespace vecto::renderer::particles3d
