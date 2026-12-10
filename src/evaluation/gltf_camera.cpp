#include "vecto/core/gltf_source.hpp"
#include <cmath>
#include <stdexcept>
namespace vecto::core {
GltfMatrix gltf_camera_projection(const GltfCamera& camera,double aspect) {
  if (!std::isfinite(aspect) || aspect<=0) throw std::runtime_error("Invalid glTF reference aspect");
  const double near=camera.near_plane,far=camera.far_plane;
  if (camera.orthographic) {
    double x=camera.xmag,y=camera.ymag;
    if (aspect>x/y) x=y*aspect; else y=x/aspect;
    return {1/x,0,0,0, 0,1/y,0,0, 0,0,-2/(far-near),-(far+near)/(far-near), 0,0,0,1};
  }
  double half=std::tan(camera.yfov/2);
  if (camera.aspect>aspect) half*=camera.aspect/aspect;
  return {1/(half*aspect),0,0,0, 0,1/half,0,0, 0,0,far?-(far+near)/(far-near):-1,far?-2*far*near/(far-near):-2*near, 0,0,-1,0};
}
}
