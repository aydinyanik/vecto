#pragma once
#include "scene.hpp"
#include <cmath>
#include <stdexcept>

namespace vecto::solid {
// The shared quad spans [-1,1] in local XZ with a +Y normal. Its authored
// transform is also the sampling distribution, including parent scale/shear.
inline void append_area_light(Scene& scene, Instance instance) {
  const auto& m=instance.world_from_local.values;
  const Vec3 u{m[0],m[4],m[8]}, v{m[2],m[6],m[10]};
  Vec3 n{v.y*u.z-v.z*u.y,v.z*u.x-v.x*u.z,v.x*u.y-v.y*u.x};
  const auto length=std::sqrt(n.x*n.x+n.y*n.y+n.z*n.z);
  if (!std::isfinite(length) || length<=0) throw std::runtime_error("Invalid area light surface");
  const auto sign=n.x*m[1]+n.y*m[5]+n.z*m[9]<0 ? -1.f : 1.f;
  n={sign*n.x/length,sign*n.y/length,sign*n.z/length};
  instance.light_index=static_cast<std::uint32_t>(scene.lights.size());
  scene.lights.push_back({{m[3],m[7],m[11]},u,v,n,4*length,static_cast<std::uint32_t>(scene.instances.size())});
  scene.instances.push_back(instance);
}
}
