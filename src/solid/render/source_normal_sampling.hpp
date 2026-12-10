#pragma once
namespace vecto::solid {
SOLID_DEVICE inline glm::vec3 source_normal(const TransportScene& scene,Hit hit,glm::vec3 normal,float footprint) {
  const auto& instance=scene.instances[hit.instance];const auto& map=scene.materials[instance.material].normal_map;
  // A diced mesh's tangent frame is its base surface's (diced_mesh.hpp).
  const auto surface=surface_hit(scene.meshes[instance.mesh],hit);
  const auto& mesh=*surface.mesh;const auto at=surface.hit;
  if(map.texture==~0u || !mesh.surface)return normal;
  const auto tri=mesh.triangles[at.triangle];const auto& a=mesh.surface[tri.a];const auto& b=mesh.surface[tri.b];const auto& c=mesh.surface[tri.c];
  glm::vec3 tangent;float sign=1;
  if(a.tangent[3]!=0 && !map.derive_tangent) {
    tangent=(1-at.u-at.v)*glm::vec3(a.tangent[0],a.tangent[1],a.tangent[2])+at.u*glm::vec3(b.tangent[0],b.tangent[1],b.tangent[2])+at.v*glm::vec3(c.tangent[0],c.tangent[1],c.tangent[2]);
    sign=a.tangent[3];
  } else {
    const glm::vec2 du(b.uv[map.uv][0]-a.uv[map.uv][0],b.uv[map.uv][1]-a.uv[map.uv][1]);
    const glm::vec2 dv(c.uv[map.uv][0]-a.uv[map.uv][0],c.uv[map.uv][1]-a.uv[map.uv][1]);
    const auto determinant=du.x*dv.y-du.y*dv.x;if(glm::abs(determinant)<1e-12f)return normal;
    tangent=((v(mesh.vertices[tri.b])-v(mesh.vertices[tri.a]))*dv.y-(v(mesh.vertices[tri.c])-v(mesh.vertices[tri.a]))*du.y)/determinant;
    sign=determinant<0 ? -1.f : 1.f;
  }
  const auto& m=instance.world_from_local.values;
  const glm::vec3 x(m[0],m[4],m[8]),y(m[1],m[5],m[9]),z(m[2],m[6],m[10]);
  tangent=tangent.x*x+tangent.y*y+tangent.z*z;tangent-=normal*glm::dot(normal,tangent);
  if(glm::dot(tangent,tangent)<1e-12f)return normal;
  tangent=glm::normalize(tangent);if(glm::dot(x,glm::cross(y,z))<0)sign=-sign;
  const auto bitangent=glm::cross(normal,tangent)*sign;
  auto texel=2.f*glm::vec3(source_sample(scene,hit,map,footprint))-1.f;
  const auto local=source_local_mapping(scene,hit,map);
  const auto tx=texel.x,ty=texel.y;
  texel.x=(local.normal_orientation[0]*tx+local.normal_orientation[1]*ty)*map.strength;
  texel.y=(local.normal_orientation[2]*tx+local.normal_orientation[3]*ty)*map.strength;
  const auto mapped=tangent*texel.x+bitangent*texel.y+normal*texel.z;
  return glm::dot(mapped,mapped)>1e-12f ? glm::normalize(mapped) : normal;
}
}
