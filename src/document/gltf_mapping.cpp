#include "vecto/core/gltf_mapping.hpp"
#include <cmath>
#include <algorithm>
#include <numbers>
#include <stdexcept>
namespace vecto::core {
bool valid_gltf_mapping(const GltfMapping& m) noexcept {
  if(m.uv < -1 || m.uv>1 || m.wrap_u < -1 || m.wrap_u>2 || m.wrap_v < -1 || m.wrap_v>2)return false;
  for(double value:{m.offset[0],m.offset[1],m.scale[0],m.scale[1],m.rotation})
    if(!std::isfinite(value) || std::abs(value)>1000000)return false;
  return true;
}
GltfMappedTexture compose_gltf_mapping(const GltfTextureBinding& b,const GltfTexture* sampler,const GltfMapping& tag) {
  if(b.uv>1 || b.wrap_u < -1 || b.wrap_u>2 || b.wrap_v < -1 || b.wrap_v>2)throw std::runtime_error("Invalid texture UV or wrap");
  if(!valid_gltf_mapping(tag))throw std::runtime_error("Invalid material tag mapping");
  const double c=std::cos(b.rotation),s=std::sin(b.rotation);
  const double r=tag.rotation*std::numbers::pi/180.,tc=std::cos(r),ts=std::sin(r);
  std::array<double,6> a{c*b.scale[0],-s*b.scale[1],b.offset[0],s*b.scale[0],c*b.scale[1],b.offset[1]};
  if(b.evaluated_transform)for(std::size_t i=0;i<a.size();++i)a[i]=(*b.evaluated_transform)[i];
  const double x=tc*tag.scale[0],y=-ts*tag.scale[1],z=ts*tag.scale[0],w=tc*tag.scale[1];
  const std::array<double,6> m{x*a[0]+y*a[3],x*a[1]+y*a[4],x*a[2]+y*a[5]+tag.offset[0],
    z*a[0]+w*a[3],z*a[1]+w*a[4],z*a[2]+w*a[5]+tag.offset[1]};
  GltfMappedTexture result;
  for(std::size_t i=0;i<m.size();++i) {
    if(!std::isfinite(m[i]) || std::abs(m[i])>1e30)throw std::runtime_error("Invalid texture mapping");
    result.transform[i]=float(m[i]);
  }
  // Orthogonal polar factor of the composed linear transform. Its transpose
  // rotates/reflection-corrects normals without amplifying texture frequency.
  const double det=m[0]*m[4]-m[1]*m[3];
  const double sign=det<0?-1.:1.;
  const double u=m[0]+sign*m[4],v=m[3]-sign*m[1],length=std::hypot(u,v);
  const double magnitude=std::max({std::abs(m[0]),std::abs(m[1]),std::abs(m[3]),std::abs(m[4])});
  if(std::abs(det)<=1e-12*magnitude*magnitude || length==0)result.normal_orientation={0,0,0,0};
  else result.normal_orientation={float(u/length),float(v/length),float(-sign*v/length),float(sign*u/length)};
  // A DirectX normal map's green points down: its tangent-space y is the glTF one negated.
  if(b.flip_green) {result.normal_orientation[1]=-result.normal_orientation[1];result.normal_orientation[3]=-result.normal_orientation[3];}
  result.uv=tag.uv<0?b.uv:unsigned(tag.uv);
  const auto wrap=[](int mode,int imported) {return mode<0?imported:mode==1?33071:mode==2?33648:10497;};
  result.wrap_s=wrap(tag.wrap_u,wrap(b.wrap_u,sampler?sampler->wrap_s:10497));
  result.wrap_t=wrap(tag.wrap_v,wrap(b.wrap_v,sampler?sampler->wrap_t:10497));
  return result;
}
}
