#include "vecto/core/alembic_source.hpp"
#include "vecto/core/spatial.hpp"
#include <algorithm>
#include <numbers>

namespace vecto::core {
namespace {
using Vector = std::array<double, 3>;
using Quaternion = std::array<double, 4>; // w,x,y,z
double dot(Vector a, Vector b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
Vector cross(Vector a, Vector b) { return {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]}; }
Vector scale(Vector a, double s) { for (auto& v : a) v *= s; return a; }
Vector subtract(Vector a, Vector b) { for (unsigned i=0;i<3;++i) a[i]-=b[i]; return a; }
struct AffineParts { SpatialMatrix rotation, stretch; };
std::optional<AffineParts> factor(SpatialMatrix matrix) {
  // Signed QR: proper rotation plus upper-triangular scale/shear. Reflection
  // stays on Z, so equal-parity endpoints use the same continuous branch.
  const auto& m=matrix.m;
  const Vector x{m[0],m[4],m[8]}, y{m[1],m[5],m[9]}, z{m[2],m[6],m[10]};
  const double sx=std::sqrt(dot(x,x));
  if (!(sx>1e-12)) return {};
  const auto qx=scale(x,1/sx);
  const double xy=dot(qx,y);
  const auto orthogonal=subtract(y,scale(qx,xy));
  const double sy=std::sqrt(dot(orthogonal,orthogonal));
  if (!(sy>1e-12)) return {};
  const auto qy=scale(orthogonal,1/sy), qz=cross(qx,qy);
  const double sz=dot(qz,z);
  if (std::abs(sz)<1e-12) return {};
  return AffineParts{{{qx[0],qy[0],qz[0],0, qx[1],qy[1],qz[1],0, qx[2],qy[2],qz[2],0, 0,0,0,1}},
      {{sx,xy,dot(qx,z),0, 0,sy,dot(qy,z),0, 0,0,sz,0, 0,0,0,1}}};
}
Quaternion quaternion(const SpatialMatrix& matrix) {
  const auto& m=matrix.m;
  Quaternion q{};
  const double trace=m[0]+m[5]+m[10];
  if (trace>0) {
    const double s=std::sqrt(trace+1)*2;
    q={s/4,(m[9]-m[6])/s,(m[2]-m[8])/s,(m[4]-m[1])/s};
  } else {
    const unsigned i=m[0]>m[5] ? (m[0]>m[10]?0:2) : (m[5]>m[10]?1:2);
    const unsigned j=(i+1)%3,k=(i+2)%3;
    const double s=std::sqrt(1+m[i*4+i]-m[j*4+j]-m[k*4+k])*2;
    q[0]=(m[k*4+j]-m[j*4+k])/s; q[i+1]=s/4;
    q[j+1]=(m[j*4+i]+m[i*4+j])/s; q[k+1]=(m[k*4+i]+m[i*4+k])/s;
  }
  return q;
}
SpatialMatrix rotation(Quaternion a, Quaternion b, double t) {
  double cosine{}; for(unsigned i=0;i<4;++i) cosine+=a[i]*b[i];
  if(cosine<0) { for(auto& v:b) v=-v; cosine=-cosine; }
  double wa=1-t,wb=t;
  if(cosine<0.9995) {
    const double angle=std::acos(std::clamp(cosine,-1.,1.)),s=std::sin(angle);
    wa=std::sin((1-t)*angle)/s; wb=std::sin(t*angle)/s;
  }
  Quaternion q{}; double norm{};
  for(unsigned i=0;i<4;++i) { q[i]=wa*a[i]+wb*b[i]; norm+=q[i]*q[i]; }
  for(auto& v:q) v/=std::sqrt(norm);
  const auto [w,x,y,z]=q;
  return {{1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w),0,
      2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w),0,
      2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y),0, 0,0,0,1}};
}
SpatialMatrix affine_between(SpatialMatrix a, SpatialMatrix b, double t, std::string& diagnostic) {
  const auto pa=factor(a),pb=factor(b);
  if(!pa || !pb || std::signbit(pa->stretch.m[10])!=std::signbit(pb->stretch.m[10])) {
    diagnostic="Singular or changing-parity matrix segment held at its lower sample";
    return a;
  }
  auto stretch=pa->stretch;
  for(unsigned i=0;i<16;++i) stretch.m[i]=std::lerp(stretch.m[i],pb->stretch.m[i],t);
  auto result=compose(rotation(quaternion(pa->rotation),quaternion(pb->rotation),t),stretch);
  for(unsigned r=0;r<3;++r) result.m[r*4+3]=std::lerp(a.m[r*4+3],b.m[r*4+3],t);
  return result;
}
SpatialMatrix operation_matrix(const AlembicOperation& op) {
  SpatialMatrix result;
  const auto& c=op.channels;
  if(op.kind==AlembicOperationKind::matrix) { std::copy_n(c.begin(),16,result.m.begin()); return result; }
  if(op.kind==AlembicOperationKind::translate) { result.m[3]=c[0]; result.m[7]=c[1]; result.m[11]=c[2]; return result; }
  if(op.kind==AlembicOperationKind::scale) { result.m[0]=c[0]; result.m[5]=c[1]; result.m[10]=c[2]; return result; }
  Vector axis{}; double angle=c[0];
  if(op.kind==AlembicOperationKind::rotate) { axis={c[0],c[1],c[2]}; angle=c[3]; }
  else axis[op.kind==AlembicOperationKind::rotate_x ? 0 : op.kind==AlembicOperationKind::rotate_y ? 1 : 2]=1;
  const double length=std::sqrt(dot(axis,axis));
  if(length<1e-12) return result;
  axis=scale(axis,1/length);
  const auto [x,y,z]=axis;
  const double radians=angle*std::numbers::pi/180, s=std::sin(radians),cosa=std::cos(radians),v=1-cosa;
  return {{x*x*v+cosa,x*y*v-z*s,x*z*v+y*s,0,
           y*x*v+z*s,y*y*v+cosa,y*z*v-x*s,0,
           z*x*v-y*s,z*y*v+x*s,z*z*v+cosa,0, 0,0,0,1}};
}
template<class T> std::pair<std::size_t,double> interval(const std::vector<T>& values,double time) {
  const auto upper=std::ranges::upper_bound(values,time,{},&T::seconds);
  const auto index=upper==values.begin()?0:static_cast<std::size_t>(upper-values.begin()-1);
  if(index+1==values.size() || time<=values[index].seconds) return {index,0};
  return {index,(time-values[index].seconds)/(values[index+1].seconds-values[index].seconds)};
}
SpatialMatrix transform_at(const AlembicSourceNode& node,double time,bool& inherits,std::string& diagnostic) {
  if(node.transforms.empty()) return {};
  const auto [index,t]=interval(node.transforms,time);
  const auto& a=node.transforms[index]; inherits=a.inherits;
  if(t==0) return {a.matrix};
  const auto& b=node.transforms[index+1];
  bool compatible=a.operations.size()==b.operations.size();
  for(std::size_t i=0;compatible && i<a.operations.size();++i)
    compatible=a.operations[i].kind==b.operations[i].kind && a.operations[i].hint==b.operations[i].hint &&
               a.operations[i].channels.size()==b.operations[i].channels.size();
  if(!compatible) { diagnostic="Incompatible transform operation stacks use Step sampling"; return {a.matrix}; }
  SpatialMatrix result;
  for(std::size_t i=0;i<a.operations.size();++i) {
    auto op=a.operations[i];
    SpatialMatrix matrix;
    if(op.kind==AlembicOperationKind::matrix)
      matrix=affine_between(operation_matrix(op),operation_matrix(b.operations[i]),t,diagnostic);
    else {
      for(std::size_t k=0;k<op.channels.size();++k) op.channels[k]=std::lerp(op.channels[k],b.operations[i].channels[k],t);
      matrix=operation_matrix(op);
    }
    result=compose(result,matrix);
  }
  return result;
}
} // namespace

AlembicPose sample_alembic_pose(const AlembicSource& source,std::size_t node,double seconds) {
  AlembicPose result;
  if(node>=source.nodes.size() || !std::isfinite(seconds)) {
    result.diagnostic="Alembic source sample is unavailable"; return result;
  }
  std::vector<std::size_t> chain;
  for(auto index=std::optional{node};index;index=source.nodes[*index].parent) chain.push_back(*index);
  SpatialMatrix world;
  for(auto it=chain.rbegin();it!=chain.rend();++it) {
    bool inherits=true;
    const auto local=transform_at(source.nodes[*it],seconds,inherits,result.diagnostic);
    world=compose(inherits?world:SpatialMatrix{},local);
  }
  // Convert every source-local frame from Y-up/-Z to Y-down/+Z. Native children
  // use that converted basis too; camera-local +Z forward therefore needs no TRS shim.
  const SpatialMatrix basis{{1,0,0,0, 0,-1,0,0, 0,0,-1,0, 0,0,0,1}};
  world=compose(basis,compose(world,basis));
  for(unsigned r=0;r<3;++r) world.m[r*4+3]*=96/2.54;
  result.matrix=world.m;
  const auto& values=source.nodes[node].cameras;
  if(!values.empty()) {
    const auto [index,t]=interval(values,seconds);
    result.lens=values[index].lens;
    if(t!=0) for(const auto& spec:kCameraNumbers)
      result.lens.*spec.member=std::lerp(result.lens.*spec.member,values[index+1].lens.*spec.member,t);
  }
  for(const auto index:chain) {
    const auto& visibility=source.nodes[index].visibility;
    if(visibility.empty()) continue;
    const auto value=visibility[interval(visibility,seconds).first].value;
    if(value!=-1) { result.visible=value==1; break; }
  }
  if(source.nodes[node].schema==AlembicSchema::camera && !rigid(world))
    result.diagnostic="Alembic camera ancestry contains unsupported scale, shear or reflection";
  return result;
}
} // namespace vecto::core
