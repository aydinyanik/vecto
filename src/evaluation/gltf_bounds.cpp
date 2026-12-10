#include "vecto/core/gltf_source.hpp"
#include <algorithm>
#include <cmath>
namespace vecto::core {
namespace {
void include(GltfBounds& out,const std::array<double,3>& p) {
  if (!out.valid) { out.minimum=out.maximum=p; out.valid=true; }
  else for (unsigned axis=0;axis<3;++axis) {
    out.minimum[axis]=std::min(out.minimum[axis],p[axis]); out.maximum[axis]=std::max(out.maximum[axis],p[axis]);
  }
}
void transformed(GltfBounds& out,const GltfBounds& in,const GltfMatrix& matrix,const std::array<double,3>& expansion) {
  if (!in.valid) return;
  for (unsigned corner=0;corner<8;++corner) {
    std::array<double,3> point{},mapped{};
    for (unsigned axis=0;axis<3;++axis) point[axis]=(corner&(1U<<axis))?in.maximum[axis]+expansion[axis]:in.minimum[axis]-expansion[axis];
    for (unsigned axis=0;axis<3;++axis) mapped[axis]=matrix[axis*4]*point[0]+matrix[axis*4+1]*point[1]+matrix[axis*4+2]*point[2]+matrix[axis*4+3];
    include(out,mapped);
  }
}
}
GltfBounds gltf_node_bounds(const GltfSource& source,const GltfPose& pose,std::size_t index) {
  GltfBounds out; const auto& node=source.nodes.at(index); if (!node.mesh) return out;
  const auto palette=gltf_skin_palette(source,pose,index); const auto& weights=pose.weights.at(index);
  for (const auto& primitive:source.meshes.at(*node.mesh).primitives) {
    std::array<double,3> expansion{};
    for (std::size_t m=0;m<primitive.morph_extent.size();++m) {
      const double weight=m<weights.size()?std::abs(weights[m]):0;
      for (unsigned axis=0;axis<3;++axis) expansion[axis]+=primitive.morph_extent[m][axis]*weight;
    }
    if (palette.empty()) transformed(out,primitive.bounds,kGltfIdentity,expansion);
    else for (std::size_t joint=0;joint<palette.size();++joint)
      transformed(out,primitive.joint_bounds.at(joint),palette[joint],expansion);
  }
  return out;
}
}
