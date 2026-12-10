#include "import_context.hpp"
#include <algorithm>
#include <cmath>
namespace vecto::core::gltf_detail {
namespace {
const cgltf_accessor* attribute(const cgltf_attribute* attributes,std::size_t count,cgltf_attribute_type type,int index=0) {
  for (std::size_t i=0;i<count;++i) if (attributes[i].type==type && attributes[i].index==index) return attributes[i].data;
  return nullptr;
}
void normalize(std::array<float,3>& value) {
  const double length=std::sqrt(double(value[0])*value[0]+double(value[1])*value[1]+double(value[2])*value[2]);
  if (length>1e-20) for (auto& v:value) v=float(v/length); else value={0,1,0};
}
void flat_normals(ImportContext& context,GltfPrimitive& p) {
  const auto count=p.indices.size(),old_count=p.vertices.size();
  auto& source=context.source;
  require(count<=context.limits.vertices && source.vertices-old_count<=context.limits.vertices-count,
          "Flat-normal glTF expansion exceeds vertex budget");
  source.vertices=source.vertices-old_count+count;
  std::vector<GltfVertex> expanded; context.resize(expanded,count);
  for (std::size_t t=0;t<count;t+=3) {
    if (t%4095==0) context.check();
    for (unsigned k=0;k<3;++k) expanded[t+k]=p.vertices[p.indices[t+k]];
    const auto& a=expanded[t].position; const auto& b=expanded[t+1].position; const auto& c=expanded[t+2].position;
    std::array<double,3> u{},v{};
    for (unsigned k=0;k<3;++k) { u[k]=double(b[k])-a[k]; v[k]=double(c[k])-a[k]; }
    std::array<float,3> normal{float(u[1]*v[2]-u[2]*v[1]),float(u[2]*v[0]-u[0]*v[2]),float(u[0]*v[1]-u[1]*v[0])};
    normalize(normal); for (unsigned k=0;k<3;++k) expanded[t+k].normal=normal;
  }
  for (auto& morph:p.morphs) for (auto* values:{&morph.position,&morph.normal,&morph.tangent}) {
    if (values->empty()) continue;
    std::vector<std::array<float,3>> copy; context.resize(copy,count);
    for (std::size_t i=0;i<count;++i) copy[i]=(*values)[p.indices[i]];
    *values=std::move(copy);
  }
  p.vertices=std::move(expanded);
  for (std::size_t i=0;i<count;++i) p.indices[i]=std::uint32_t(i);
  p.generated_normals=true;
}
}
void extract_meshes(ImportContext& c,const cgltf_data& data) {
  require(data.meshes_count<=c.limits.nodes,"glTF mesh count exceeds limit"); c.resize(c.source.meshes,data.meshes_count);
  for (std::size_t i=0;i<data.meshes_count;++i) {
    c.check(); const auto& mesh=data.meshes[i]; auto& output=c.source.meshes[i]; output.name=c.name(mesh.name);
    require(mesh.primitives_count>0 && mesh.primitives_count<=10000,"glTF primitive count exceeds limit");
    std::size_t splats=0;
    for (std::size_t j=0;j<mesh.primitives_count;++j) if (is_splat_primitive(mesh.primitives[j])) ++splats;
    c.resize(output.primitives,mesh.primitives_count-splats);
    const auto morph_count=mesh.primitives[0].targets_count;
    require(morph_count<=c.limits.morphs && (!mesh.weights_count || mesh.weights_count==morph_count),"glTF morph count mismatch or limit exceeded");
    c.resize(output.weights,morph_count);
    for (std::size_t k=0;k<mesh.weights_count;++k) { require(std::isfinite(mesh.weights[k]),"Nonfinite glTF morph weight"); output.weights[k]=mesh.weights[k]; }
    for (std::size_t j=0,kept=0;j<mesh.primitives_count;++j) {
      c.check(); const auto& p=mesh.primitives[j];
      if (is_splat_primitive(p)) {
        const auto* position=attribute(p.attributes,p.attributes_count,cgltf_attribute_type_position);
        require(p.type==cgltf_primitive_type_points && position && position->count>0,"Invalid glTF Gaussian Splat primitive");
        c.source.splats.push_back({i,j,position->count});
        continue;
      }
      auto& v=output.primitives[kept++];
      require(p.type==cgltf_primitive_type_triangles,"glTF reference currently requires triangle primitives");
      require(!p.has_draco_mesh_compression,"Draco-compressed glTF meshes are unsupported");
      require(p.targets_count==morph_count,"glTF mesh primitive morph counts differ");
      const auto find=[&](cgltf_attribute_type type,int index=0) {return attribute(p.attributes,p.attributes_count,type,index);};
      const auto* position=find(cgltf_attribute_type_position);
      require(position && position->type==cgltf_type_vec3 && position->count>0,"glTF mesh has no positions");
      require(position->count<=c.limits.vertices && c.source.vertices<=c.limits.vertices-position->count,"glTF vertex budget exceeded");
      c.source.vertices+=position->count; c.resize(v.vertices,position->count);
      const auto* normal=find(cgltf_attribute_type_normal); const auto* tangent=find(cgltf_attribute_type_tangent);
      const auto* color=find(cgltf_attribute_type_color); const auto* joints=find(cgltf_attribute_type_joints);
      const auto* weights=find(cgltf_attribute_type_weights);
      require(bool(joints)==bool(weights),"glTF skin attributes incomplete");
      v.has_skin_attributes=joints!=nullptr;
      for (int uv=0;uv<2;++uv) if (find(cgltf_attribute_type_texcoord,uv)) v.uv_sets|=1U<<unsigned(uv);
      require(!find(cgltf_attribute_type_joints,1) && !find(cgltf_attribute_type_weights,1),"More than four joint influences are unsupported");
      for (std::size_t k=0;k<v.vertices.size();++k) {
        if (k%4096==0) c.check();
        auto& vertex=v.vertices[k]; floats(position,k,vertex.position.data(),3);
        if (normal) { floats(normal,k,vertex.normal.data(),3); normalize(vertex.normal); }
        if (tangent) floats(tangent,k,vertex.tangent.data(),4);
        if (color) { require(color->type==cgltf_type_vec3 || color->type==cgltf_type_vec4,"Invalid glTF vertex color"); floats(color,k,vertex.color.data(),cgltf_num_components(color->type)); }
        for (int uv=0;uv<2;++uv) if (const auto* a=find(cgltf_attribute_type_texcoord,uv)) floats(a,k,vertex.uv[std::size_t(uv)].data(),2);
        if (joints) {
          cgltf_uint values[4]{}; uints(joints,k,values,4);
          floats(weights,k,vertex.weights.data(),4); double sum=0;
          for (unsigned n=0;n<4;++n) {
            require(values[n]<c.limits.joints && vertex.weights[n]>=0,"glTF joint or weight out of range");
            vertex.joints[n]=std::uint16_t(values[n]); sum+=vertex.weights[n];
          }
          require(sum>0,"glTF vertex has zero skin weight"); for (auto& w:vertex.weights) w=float(w/sum);
        }
      }
      const auto indices=p.indices?p.indices->count:position->count;
      require(indices%3==0 && indices/3<=c.limits.triangles && c.source.triangles<=c.limits.triangles-indices/3,"glTF triangle budget exceeded");
      c.source.triangles+=indices/3; c.resize(v.indices,indices);
      for (std::size_t k=0;k<indices;++k) {
        if (k%4096==0) c.check();
        const auto value=p.indices?index_value(p.indices,k):k;
        require(value<v.vertices.size(),"glTF triangle index out of range"); v.indices[k]=std::uint32_t(value);
      }
      v.has_tangents=tangent!=nullptr;
      if (p.material) v.material=std::size_t(p.material-data.materials);
      c.resize(v.morphs,morph_count);
      for (std::size_t m=0;m<morph_count;++m) {
        const auto& target=p.targets[m]; auto& dest=v.morphs[m];
        const auto copy=[&](cgltf_attribute_type type,std::vector<std::array<float,3>>& values) {
          const auto* a=attribute(target.attributes,target.attributes_count,type);
          if (!a) return;
          require(a->count==position->count && a->type==cgltf_type_vec3,"glTF morph accessor mismatch"); c.resize(values,a->count);
          for (std::size_t k=0;k<values.size();++k) { if (k%4096==0) c.check(); floats(a,k,values[k].data(),3); }
        };
        copy(cgltf_attribute_type_position,dest.position); copy(cgltf_attribute_type_normal,dest.normal); copy(cgltf_attribute_type_tangent,dest.tangent);
      }
      if (!normal) flat_normals(c,v);
      const auto include=[](GltfBounds& bounds,const std::array<float,3>& p) {
        if (!bounds.valid) { for (unsigned axis=0;axis<3;++axis) bounds.minimum[axis]=bounds.maximum[axis]=p[axis]; bounds.valid=true; }
        else for (unsigned axis=0;axis<3;++axis) { bounds.minimum[axis]=std::min(bounds.minimum[axis],double(p[axis])); bounds.maximum[axis]=std::max(bounds.maximum[axis],double(p[axis])); }
      };
      if (v.has_skin_attributes) c.resize(v.joint_bounds,c.limits.joints);
      for (const auto& vertex:v.vertices) {
        include(v.bounds,vertex.position);
        if (v.has_skin_attributes) for (unsigned n=0;n<4;++n) if (vertex.weights[n]>0) include(v.joint_bounds[vertex.joints[n]],vertex.position);
      }
      c.resize(v.morph_extent,v.morphs.size());
      for (std::size_t m=0;m<v.morphs.size();++m) for (const auto& delta:v.morphs[m].position)
        for (unsigned axis=0;axis<3;++axis) v.morph_extent[m][axis]=std::max(v.morph_extent[m][axis],std::abs(double(delta[axis])));
    }
  }
}
}
