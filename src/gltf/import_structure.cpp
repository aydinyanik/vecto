#include "import_context.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
namespace vecto::core::gltf_detail {
namespace {
template<class T> std::optional<std::size_t> identity(const T* p,const T* base) {
  return p?std::optional<std::size_t>(std::size_t(p-base)):std::nullopt;
}
template<std::size_t N> void copy_finite(std::array<double,N>& target,const float* value) {
  for (std::size_t i=0;i<N;++i) { require(std::isfinite(value[i]),"Nonfinite glTF transform"); target[i]=value[i]; }
}
}
void extract_structure(ImportContext& c,const cgltf_data& data) {
  auto& out=c.source;
  require(data.nodes_count<=c.limits.nodes && data.skins_count<=c.limits.nodes,"glTF hierarchy exceeds limit");
  c.resize(out.nodes,data.nodes_count); c.resize(out.skins,data.skins_count);
  c.resize(out.cameras,data.cameras_count); c.resize(out.lights,data.lights_count);
  require(data.cameras_count<=c.limits.nodes && data.lights_count<=c.limits.nodes,"glTF camera/light count exceeds limit");
  for (std::size_t i=0;i<data.nodes_count;++i) {
    c.check(); const auto& n=data.nodes[i]; auto& v=out.nodes[i]; v.name=c.name(n.name);
    v.parent=identity(n.parent,data.nodes); v.mesh=identity(n.mesh,data.meshes); v.skin=identity(n.skin,data.skins);
    v.camera=identity(n.camera,data.cameras); v.light=identity(n.light,data.lights);
    if (n.has_matrix) {
      for (float f:n.matrix) require(std::isfinite(f),"Nonfinite glTF matrix");
      v.matrix=matrix(n.matrix);
    }
    if (n.has_translation) copy_finite(v.translation,n.translation);
    if (n.has_rotation) copy_finite(v.rotation,n.rotation);
    if (n.has_scale) copy_finite(v.scale,n.scale);
    require(n.weights_count<=c.limits.morphs,"glTF node morph count exceeds limit"); c.resize(v.weights,n.weights_count);
    for (std::size_t k=0;k<n.weights_count;++k) { require(std::isfinite(n.weights[k]),"Nonfinite glTF morph weight"); v.weights[k]=n.weights[k]; }
    if (v.mesh && !v.weights.empty()) require(v.weights.size()==out.meshes[*v.mesh].weights.size(),"glTF node morph count mismatch");
    if (v.skin) require(v.mesh.has_value(),"glTF skin node has no mesh");
    auto* ancestor=n.parent; unsigned depth=0;
    while (ancestor) { require(++depth<=256 && ancestor!=&n,"Cyclic or excessively deep glTF hierarchy"); ancestor=ancestor->parent; }
  }
  for (std::size_t i=0;i<data.skins_count;++i) {
    const auto& s=data.skins[i]; auto& v=out.skins[i];
    require(s.joints_count>0 && s.joints_count<=c.limits.joints,"glTF skin joint count exceeds limit");
    c.resize(v.joints,s.joints_count); c.resize(v.inverse_bind,s.joints_count);
    require(!s.inverse_bind_matrices || s.inverse_bind_matrices->count==s.joints_count,"glTF inverse bind count mismatch");
    for (std::size_t j=0;j<s.joints_count;++j) {
      v.joints[j]=std::size_t(s.joints[j]-data.nodes); v.inverse_bind[j]=kGltfIdentity;
      if (s.inverse_bind_matrices) { float m[16]{}; floats(s.inverse_bind_matrices,j,m,16); v.inverse_bind[j]=matrix(m); }
    }
  }
  for (std::size_t i=0;i<data.cameras_count;++i) {
    const auto& camera=data.cameras[i]; auto& v=out.cameras[i]; v.name=c.name(camera.name);
    v.orthographic=camera.type==cgltf_camera_type_orthographic;
    if (v.orthographic) {
      const auto& p=camera.data.orthographic; v.xmag=p.xmag; v.ymag=p.ymag; v.near_plane=p.znear; v.far_plane=p.zfar;
      require(v.xmag>0 && v.ymag>0 && v.far_plane>v.near_plane,"Invalid glTF orthographic camera");
    } else {
      require(camera.type==cgltf_camera_type_perspective,"Unsupported glTF camera");
      const auto& p=camera.data.perspective; v.yfov=p.yfov; v.aspect=p.has_aspect_ratio?p.aspect_ratio:0;
      v.near_plane=p.znear; v.far_plane=p.has_zfar?p.zfar:0;
      require(v.yfov>0 && v.yfov<3.141592653589793 && v.near_plane>0 && (!v.far_plane || v.far_plane>v.near_plane),"Invalid glTF perspective camera");
    }
    for (double f:{v.xmag,v.ymag,v.near_plane,v.far_plane,v.yfov,v.aspect}) require(std::isfinite(f),"Nonfinite glTF camera");
  }
  for (std::size_t i=0;i<data.lights_count;++i) {
    const auto& l=data.lights[i]; auto& v=out.lights[i];
    require(l.type==cgltf_light_type_directional || l.type==cgltf_light_type_point || l.type==cgltf_light_type_spot,"Invalid glTF light type");
    v.kind=l.type==cgltf_light_type_directional?GltfLight::Kind::directional:l.type==cgltf_light_type_point?GltfLight::Kind::point:GltfLight::Kind::spot;
    std::copy_n(l.color,3,v.color.begin()); v.intensity=l.intensity; v.range=l.range;
    v.inner_angle=l.spot_inner_cone_angle; v.outer_angle=l.spot_outer_cone_angle;
    for (double f:{double(v.color[0]),double(v.color[1]),double(v.color[2]),v.intensity,v.range,v.inner_angle,v.outer_angle})
      require(std::isfinite(f) && f>=0,"Invalid glTF light value");
  }
  require(data.scenes_count>0 && data.scenes_count<=c.limits.nodes,"glTF has no scene or too many scenes");
  c.resize(out.scenes,data.scenes_count); out.default_scene=data.scene?std::size_t(data.scene-data.scenes):0;
  for (std::size_t i=0;i<data.scenes_count;++i) {
    const auto& s=data.scenes[i]; auto& v=out.scenes[i]; v.name=c.name(s.name); c.resize(v.roots,s.nodes_count);
    for (std::size_t j=0;j<s.nodes_count;++j) { require(!s.nodes[j]->parent,"glTF scene root has a parent"); v.roots[j]=std::size_t(s.nodes[j]-data.nodes); }
  }
}
void extract_animation(ImportContext& c,const cgltf_data& data) {
  auto& out=c.source; require(data.animations_count<=1024,"glTF clip count exceeds limit"); c.resize(out.clips,data.animations_count);
  std::size_t total_values=0;
  for (std::size_t i=0;i<data.animations_count;++i) {
    c.check(); const auto& animation=data.animations[i]; auto& clip=out.clips[i]; clip.name=c.name(animation.name);
    require(animation.channels_count<=c.limits.nodes*4,"glTF animation channel count exceeds limit");
    c.resize(clip.channels,animation.channels_count); clip.start=std::numeric_limits<double>::infinity();
    std::map<std::pair<std::size_t,int>,std::size_t> unique;
    std::size_t retained=0,duplicates=0;
    for (std::size_t j=0;j<animation.channels_count;++j) {
      c.check(); const auto& ch=animation.channels[j]; auto& v=clip.channels[retained];
      require(ch.target_node && ch.sampler && ch.sampler->input && ch.sampler->output,"Incomplete glTF animation channel");
      const auto& s=*ch.sampler; v.node=std::size_t(ch.target_node-data.nodes);
      require(!out.nodes[v.node].matrix,"Animated glTF node cannot use a matrix");
      switch (ch.target_path) {
        case cgltf_animation_path_type_translation: v.path=GltfChannel::Path::translation; v.components=3; break;
        case cgltf_animation_path_type_rotation: v.path=GltfChannel::Path::rotation; v.components=4; break;
        case cgltf_animation_path_type_scale: v.path=GltfChannel::Path::scale; v.components=3; break;
        case cgltf_animation_path_type_weights:
          require(ch.target_node->mesh,"glTF morph channel has no mesh"); v.path=GltfChannel::Path::weights;
          v.components=out.meshes[std::size_t(ch.target_node->mesh-data.meshes)].weights.size(); break;
        default: throw std::runtime_error("Unsupported glTF animation target");
      }
      require(v.components>0 && s.input->type==cgltf_type_scalar && s.input->count>0,"Invalid glTF animation inputs");
      switch (s.interpolation) {
        case cgltf_interpolation_type_linear: v.interpolation=GltfChannel::Interpolation::linear; break;
        case cgltf_interpolation_type_step: v.interpolation=GltfChannel::Interpolation::step; break;
        case cgltf_interpolation_type_cubic_spline: v.interpolation=GltfChannel::Interpolation::cubic; break;
        default: throw std::runtime_error("Unsupported glTF animation interpolation");
      }
      const std::size_t factor=v.interpolation==GltfChannel::Interpolation::cubic?3:1;
      require(s.input->count<=c.limits.animation_values/v.components/factor,"glTF animation exceeds value limit");
      const auto count=s.input->count*v.components*factor;
      require(total_values<=c.limits.animation_values-count,"glTF animations exceed combined value limit"); total_values+=count;
      const auto components=cgltf_num_components(s.output->type);
      require(components>0 && s.output->count==count/components && count%components==0,"glTF animation output count mismatch");
      require(v.path==GltfChannel::Path::weights?components==1:components==v.components,"glTF animation output type mismatch");
      c.resize(v.times,s.input->count); c.resize(v.values,count);
      for (std::size_t k=0;k<v.times.size();++k) {
        float time{}; floats(s.input,k,&time,1); require(time>=0 && (!k || time>v.times[k-1]),"glTF key times must strictly increase"); v.times[k]=time;
      }
      for (std::size_t k=0;k<s.output->count;++k) {
        if (k%4096==0) c.check();
        float value[4]{}; floats(s.output,k,value,components);
        for (std::size_t n=0;n<components;++n) v.values[k*components+n]=value[n];
      }
      if (v.path==GltfChannel::Path::rotation) for (std::size_t key=0;key<v.times.size();++key) {
        const auto offset=(key*factor+(factor==3?1:0))*4; double length=0;
        for (unsigned axis=0;axis<4;++axis) length+=v.values[offset+axis]*v.values[offset+axis];
        require(length>1e-24,"glTF rotation key is degenerate");
      }
      const auto [entry,inserted]=unique.emplace(std::pair{v.node,int(ch.target_path)},retained);
      if (!inserted) {
        const auto& previous=clip.channels[entry->second];
        const char* property=v.path==GltfChannel::Path::translation?"translation":
          v.path==GltfChannel::Path::rotation?"rotation":v.path==GltfChannel::Path::scale?"scale":"weights";
        require(previous.interpolation==v.interpolation && previous.components==v.components &&
                previous.times==v.times && previous.values==v.values,
                "Conflicting glTF animation channels in clip "+std::to_string(i)+" ("+clip.name+
                "), node "+std::to_string(v.node)+" ("+out.nodes[v.node].name+"), property "+property);
        // Recover only exact duplicates after full validation, without changing the source file.
        v=GltfChannel{}; ++duplicates; continue;
      }
      clip.start=std::min(clip.start,v.times.front()); clip.end=std::max(clip.end,v.times.back());
      ++retained;
    }
    clip.channels.resize(retained);
    if (duplicates) out.warnings.insert(out.warnings.begin(),"Ignored "+std::to_string(duplicates)+
      " identical duplicate animation channels in clip "+std::to_string(i)+" ("+clip.name+")");
    if (clip.channels.empty()) clip.start=clip.end=0;
  }
}
}
