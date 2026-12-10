#include "vecto/core/gltf_source.hpp"
#include "vecto/core/spatial.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <stdexcept>
namespace vecto::core {
namespace {
void normalize(std::array<double,4>& q) {
  double n=0; for (double v:q) n+=v*v;
  if (!std::isfinite(n) || n<1e-24) throw std::runtime_error("glTF quaternion is degenerate");
  n=std::sqrt(n); for (double& v:q) v/=n;
}
std::vector<double> sample(const GltfChannel& c,double t) {
  const auto keys=c.times.size(),n=c.components;
  if (!keys || !n) throw std::runtime_error("Empty glTF animation channel");
  const auto upper=std::upper_bound(c.times.begin(),c.times.end(),t);
  const auto a=upper==c.times.begin()?0:std::size_t(upper-c.times.begin()-1);
  const auto b=std::min(a+1,keys-1);
  const double dt=c.times[b]-c.times[a],u=dt>0?std::clamp((t-c.times[a])/dt,0.,1.):0.;
  const bool cubic=c.interpolation==GltfChannel::Interpolation::cubic;
  const auto offset=[&](std::size_t key) { return (key*(cubic?3:1)+(cubic?1:0))*n; };
  std::vector<double> value(n);
  if (c.path==GltfChannel::Path::rotation && !cubic && c.interpolation==GltfChannel::Interpolation::linear) {
    std::array<double,4> qa{},qb{};
    for (std::size_t k=0;k<4;++k) { qa[k]=c.values[offset(a)+k]; qb[k]=c.values[offset(b)+k]; }
    normalize(qa); normalize(qb); double dot=0;
    for (std::size_t k=0;k<4;++k) dot+=qa[k]*qb[k];
    if (dot<0) { dot=-dot; for (auto& v:qb) v=-v; }
    const double theta=std::acos(std::clamp(dot,-1.,1.));
    const double wa=theta<1e-6?1-u:std::sin((1-u)*theta)/std::sin(theta);
    const double wb=theta<1e-6?u:std::sin(u*theta)/std::sin(theta);
    for (std::size_t k=0;k<4;++k) value[k]=wa*qa[k]+wb*qb[k];
  } else for (std::size_t k=0;k<n;++k) {
    const double av=c.values[offset(a)+k],bv=c.values[offset(b)+k];
    if (c.interpolation==GltfChannel::Interpolation::step || a==b || t<=c.times.front()) value[k]=av;
    else if (!cubic) value[k]=av+(bv-av)*u;
    else {
      const double out=c.values[offset(a)+n+k],in=c.values[offset(b)-n+k];
      const double u2=u*u,u3=u2*u;
      value[k]=(2*u3-3*u2+1)*av+(u3-2*u2+u)*dt*out+(-2*u3+3*u2)*bv+(u3-u2)*dt*in;
    }
  }
  return value;
}
GltfMatrix local_matrix(const GltfNode& n) {
  if (n.matrix) return *n.matrix;
  auto q=n.rotation; normalize(q); const auto [x,y,z,w]=q;
  const auto [sx,sy,sz]=n.scale; const auto [tx,ty,tz]=n.translation;
  return {(1-2*y*y-2*z*z)*sx,(2*x*y-2*z*w)*sy,(2*x*z+2*y*w)*sz,tx,
          (2*x*y+2*z*w)*sx,(1-2*x*x-2*z*z)*sy,(2*y*z-2*x*w)*sz,ty,
          (2*x*z-2*y*w)*sx,(2*y*z+2*x*w)*sy,(1-2*x*x-2*y*y)*sz,tz,0,0,0,1};
}
}
GltfPose sample_gltf_pose(const GltfSource& source,std::optional<std::size_t> clip,double seconds) {
  if (!std::isfinite(seconds)) throw std::runtime_error("Nonfinite glTF source time");
  // Only small transforms/weights are copied; meshes and source channels remain immutable.
  auto nodes=source.nodes;
  if (clip) {
    if (*clip>=source.clips.size()) throw std::runtime_error("Missing glTF animation identity");
    for (const auto& channel:source.clips[*clip].channels) {
      auto& node=nodes.at(channel.node); const auto values=sample(channel,seconds);
      switch (channel.path) {
        case GltfChannel::Path::translation: std::copy_n(values.begin(),3,node.translation.begin()); break;
        case GltfChannel::Path::rotation: std::copy_n(values.begin(),4,node.rotation.begin()); break;
        case GltfChannel::Path::scale: std::copy_n(values.begin(),3,node.scale.begin()); break;
        case GltfChannel::Path::weights: node.weights=values; break;
      }
    }
  }
  GltfPose pose; pose.world.resize(nodes.size()); pose.weights.resize(nodes.size());
  std::vector<unsigned char> ready(nodes.size());
  const auto evaluate=[&](auto&& self,std::size_t i,unsigned depth)->void {
    if (depth>256 || ready[i]==1) throw std::runtime_error("Invalid glTF hierarchy");
    if (ready[i]==2) return;
    ready[i]=1; const auto& node=nodes[i]; auto local=local_matrix(node);
    if (node.parent) { self(self,*node.parent,depth+1); local=compose(SpatialMatrix{pose.world[*node.parent]},SpatialMatrix{local}).m; }
    for (double value:local) if (!std::isfinite(value)) throw std::runtime_error("glTF transform overflow");
    pose.world[i]=local; pose.weights[i]=node.weights;
    if (pose.weights[i].empty() && node.mesh) pose.weights[i]=source.meshes.at(*node.mesh).weights;
    ready[i]=2;
  };
  for (std::size_t i=0;i<nodes.size();++i) evaluate(evaluate,i,0);
  return pose;
}
std::vector<GltfMatrix> gltf_skin_palette(const GltfSource& source,const GltfPose& pose,std::size_t index) {
  const auto& node=source.nodes.at(index);
  if (!node.skin) return {};
  const auto mesh_inverse=inverse(SpatialMatrix{pose.world.at(index)});
  if (!mesh_inverse) throw std::runtime_error("Singular glTF skinned node transform");
  const auto& skin=source.skins.at(*node.skin); std::vector<GltfMatrix> palette; palette.reserve(skin.joints.size());
  for (std::size_t j=0;j<skin.joints.size();++j)
    palette.push_back(compose(compose(*mesh_inverse,SpatialMatrix{pose.world.at(skin.joints[j])}),SpatialMatrix{skin.inverse_bind[j]}).m);
  return palette;
}
}
