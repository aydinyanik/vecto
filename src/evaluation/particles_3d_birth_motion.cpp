#include "particles_3d_birth_motion.hpp"
#include "vecto/core/transform_prefix.hpp"
#include <algorithm>
#include <stdexcept>

namespace vecto::core {
namespace {
SpatialMatrix translation(double x,double y,double z) {
  SpatialMatrix result;result.m[3]=x;result.m[7]=y;result.m[11]=z;return result;
}
SpatialMatrix coefficients(const std::array<double,6>& a) {
  return spatial_matrix(AffineTransform{a[0],a[1],a[2],a[3],a[4],a[5]});
}
class Program final {
 public:
  explicit Program(std::size_t maximum_bytes):maximum_bytes_(maximum_bytes) {}
  Particle3DBirthSegment segment;
  void matrix(SpatialMatrix a,SpatialMatrix b) {
    if(a==b) {pending_=compose(pending_,a);return;}
    flush();Particle3DBirthOperation op;
    std::copy_n(a.m.begin(),12,op.first.begin());std::copy_n(b.m.begin(),12,op.last.begin());
    append(op);
  }
  void channels(std::uint32_t kind,std::array<double,3> a,std::array<double,3> b) {
    if(kind==1) {
      // Move the large common position into CPU-double constant composition.
      pending_=compose(pending_,translation(a[0],a[1],a[2]));
      for(unsigned i=0;i<3;++i){b[i]-=a[i];a[i]=0;}
    }
    if(a==b) {
      TransformIntent t;t.spatial.enabled=true;
      if(kind==2){t.spatial.rotation_x=a[0];t.spatial.rotation_y=a[1];t.rotation=a[2];}
      if(kind==3){t.scale={a[0],a[1]};t.spatial.scale_z=a[2];}
      pending_=compose(pending_,spatial_matrix(t));return;
    }
    flush();Particle3DBirthOperation op;op.kind=kind;
    std::copy(a.begin(),a.end(),op.first.begin());std::copy(b.begin(),b.end(),op.last.begin());
    append(op);
  }
  void transform(TransformIntent a,TransformIntent b) {
    matrix(a.animation_space?coefficients(*a.animation_space):SpatialMatrix{},
        b.animation_space?coefficients(*b.animation_space):SpatialMatrix{});
    if(a.prefixes.size()!=b.prefixes.size())throw std::runtime_error("Particle birth transform prefix topology changed inside a tick");
    for(std::size_t i=0;i<a.prefixes.size();++i)
      transform(transform_prefix_local(a.prefixes[i]),transform_prefix_local(b.prefixes[i]));
    a.animation_space.reset();b.animation_space.reset();a.prefixes.clear();b.prefixes.clear();
    if(!a.spatial.enabled && !b.spatial.enabled && (a.affine || b.affine)) {
      matrix(spatial_matrix(a),spatial_matrix(b));return;
    }
    const auto residual=[](TransformIntent& t) {
      SpatialMatrix result;
      if(t.affine && t.spatial.enabled) {
        auto plain=t;plain.affine.reset();plain.spatial.enabled=false;
        if(const auto inv=inverse(affine_from(plain)))result=compose(coefficients(*t.affine),spatial_matrix(*inv));
        else {
          // Match spatial_matrix's singular XY compensation branch exactly.
          result=compose(coefficients(*t.affine),translation(t.origin.x,t.origin.y,t.spatial.position_z));
          t.position={};t.spatial.position_z=0;t.rotation=0;t.scale={1,1};t.spatial.scale_z=1;
        }
      }
      return result;
    };
    matrix(residual(a),residual(b));
    const auto position=[](const TransformIntent& t){return std::array{t.position.x,t.position.y,t.spatial.enabled?t.spatial.position_z:0.};};
    const auto rotation=[](const TransformIntent& t){return std::array{t.spatial.enabled?t.spatial.rotation_x:0.,t.spatial.enabled?t.spatial.rotation_y:0.,t.rotation};};
    const auto scale=[](const TransformIntent& t){return std::array{t.scale.x,t.scale.y,t.spatial.enabled?t.spatial.scale_z:1.};};
    const auto pivot=[](const TransformIntent& t){return std::array{-t.origin.x,-t.origin.y,t.spatial.enabled?-t.spatial.origin_z:0.};};
    channels(1,position(a),position(b));channels(2,rotation(a),rotation(b));
    channels(3,scale(a),scale(b));channels(1,pivot(a),pivot(b));
  }
  void flush() {
    if(pending_==SpatialMatrix{})return;
    Particle3DBirthOperation op;std::copy_n(pending_.m.begin(),12,op.first.begin());op.last=op.first;
    append(op);pending_={};
  }
 private:
  SpatialMatrix pending_;
  std::size_t maximum_bytes_{};
  void append(const Particle3DBirthOperation& op) {
    if(segment.operations.size()==segment.operations.capacity()) {
      const auto old=segment.operations.capacity(),next=old?2*old:1;
      if((old+next)*sizeof(op)>maximum_bytes_)
        throw std::runtime_error("3D particle birth motion exceeds the 67108864-byte CPU metadata limit. Reduce Pre-roll, Tick Rate, Substeps or transform keys.");
      segment.operations.reserve(next);
    }
    segment.operations.push_back(op);
  }
};
}
Particle3DBirthSegment particle_3d_birth_segment(const Document& first,const Document& last,
    const Uuid& emitter,const Uuid& system,SpatialPoint origin,double start,double end,
    const SpatialMatrix* local_birth_frame,std::size_t maximum_bytes) {
  Program program(maximum_bytes);program.segment.start=start;program.segment.end=end;
  const auto initial=local_birth_frame?*local_birth_frame:translation(-origin.x,-origin.y,-origin.z);
  program.matrix(initial,initial);
  std::vector<Uuid> chain;
  for(auto id=std::optional{emitter};id;id=first.parent_of(*id)) {
    if(local_birth_frame && *id==system)break;
    if(chain.size()>4096)throw std::runtime_error("Particle birth hierarchy exceeds 4096 levels");
    const auto* group=first.find_group(*id);
    if(group && group->alembic_proxy) {
      auto a=spatial_world(first,*id).value_or(SpatialMatrix{}),b=spatial_world(last,*id).value_or(SpatialMatrix{});
      if(local_birth_frame) {
        const auto ia=inverse(spatial_world(first,system).value_or(SpatialMatrix{}));
        const auto ib=inverse(spatial_world(last,system).value_or(SpatialMatrix{}));
        if(!ia || !ib)throw std::runtime_error("Particle Local birth motion requires an invertible system frame");
        a=compose(*ia,a);b=compose(*ib,b);
      }
      program.matrix(a,b);break;
    }
    chain.push_back(*id);
  }
  for(auto i=chain.rbegin();i!=chain.rend();++i) {
    const auto* a=first.transform_of(*i);const auto* b=last.transform_of(*i);
    if(!a || !b)throw std::runtime_error("Particle birth transform is missing");
    program.channels(1,{0,0,first.rig_depth(*i)},{0,0,last.rig_depth(*i)});
    const auto* ma=first.rig_mapping(*i);const auto* mb=last.rig_mapping(*i);
    program.matrix(ma?spatial_matrix(*ma):SpatialMatrix{},mb?spatial_matrix(*mb):SpatialMatrix{});
    program.transform(*a,*b);
  }
  program.flush();return std::move(program.segment);
}
std::size_t particle_3d_birth_bytes(const Particle3DBirthMotion& motion) {
  std::size_t bytes=sizeof(motion)+motion.segments.capacity()*sizeof(Particle3DBirthSegment);
  for(const auto& segment:motion.segments)bytes+=segment.operations.capacity()*sizeof(Particle3DBirthOperation);
  return bytes;
}
} // namespace vecto::core
