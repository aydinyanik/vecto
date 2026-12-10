#include "gltf_mesh_transport.hpp"
#include "color.hpp"
#include "vecto/core/spatial.hpp"
#include <cmath>
#include <algorithm>
namespace vecto::solid {
core::ContentFingerprint gltf_mesh_fingerprint(const SolidFrameObject& object) {
  const auto& frame=*object.gltf;
  core::ContentHasher hash;
  hash << "glTF mesh" << frame.source->fingerprint << object.gltf_node << object.gltf_primitive
       ;
  for(const auto weight:frame.pose->weights.at(object.gltf_node))hash << weight;
  for(const auto& matrix:core::gltf_skin_palette(*frame.source,*frame.pose,object.gltf_node))
    for(const auto value:matrix)hash << value;
  return hash.finish();
}
Mesh make_gltf_mesh(const SolidFrameObject& object) {
  const auto& frame=*object.gltf;const auto& source=*frame.source;
  const auto& primitive=source.meshes.at(*source.nodes.at(object.gltf_node).mesh).primitives.at(object.gltf_primitive);
  const auto& weights=frame.pose->weights.at(object.gltf_node);
  const auto palette=core::gltf_skin_palette(source,*frame.pose,object.gltf_node);
  Mesh mesh;mesh.vertices.reserve(primitive.vertices.size());mesh.normals.reserve(primitive.vertices.size());
  mesh.surface.reserve(primitive.vertices.size());
  for(std::size_t i=0;i<primitive.vertices.size();++i) {
    const auto& vertex=primitive.vertices[i];
    core::SpatialPoint p{vertex.position[0],vertex.position[1],vertex.position[2]};
    float tangent_sign=vertex.tangent[3];
    core::SpatialPoint t{vertex.tangent[0],vertex.tangent[1],vertex.tangent[2]};
    core::SpatialPoint n{vertex.normal[0],vertex.normal[1],vertex.normal[2]};
    for(std::size_t m=0;m<primitive.morphs.size() && m<weights.size();++m) {
      const auto& morph=primitive.morphs[m];const auto w=weights[m];
      if(!morph.position.empty()) {p.x+=morph.position[i][0]*w;p.y+=morph.position[i][1]*w;p.z+=morph.position[i][2]*w;}
      if(!morph.tangent.empty()) {t.x+=morph.tangent[i][0]*w;t.y+=morph.tangent[i][1]*w;t.z+=morph.tangent[i][2]*w;}
      if(!morph.normal.empty()) {n.x+=morph.normal[i][0]*w;n.y+=morph.normal[i][1]*w;n.z+=morph.normal[i][2]*w;}
    }
    if(!palette.empty() && primitive.has_skin_attributes) {
      core::SpatialMatrix blend;blend.m.fill(0);blend.m[15]=1;
      for(unsigned j=0;j<4;++j) if(vertex.weights[j]>0) {
        const auto& transform=palette.at(vertex.joints[j]);
        for(unsigned k=0;k<12;++k)blend.m[k]+=transform[k]*vertex.weights[j];
      }
      p=blend.map(p);
      const auto& b=blend.m;
      const core::SpatialPoint c0{b[5]*b[10]-b[6]*b[9],b[6]*b[8]-b[4]*b[10],b[4]*b[9]-b[5]*b[8]};
      const core::SpatialPoint c1{b[2]*b[9]-b[1]*b[10],b[0]*b[10]-b[2]*b[8],b[1]*b[8]-b[0]*b[9]};
      const core::SpatialPoint c2{b[1]*b[6]-b[2]*b[5],b[2]*b[4]-b[0]*b[6],b[0]*b[5]-b[1]*b[4]};
      const double determinant=b[0]*c0.x+b[1]*c0.y+b[2]*c0.z;
      if(determinant<0)tangent_sign=-tangent_sign;
      t={b[0]*t.x+b[1]*t.y+b[2]*t.z,b[4]*t.x+b[5]*t.y+b[6]*t.z,b[8]*t.x+b[9]*t.y+b[10]*t.z};
      const double scale=std::max({1.,std::abs(b[0]),std::abs(b[1]),std::abs(b[2]),std::abs(b[4]),
          std::abs(b[5]),std::abs(b[6]),std::abs(b[8]),std::abs(b[9]),std::abs(b[10])});
      if(std::isfinite(determinant) && std::abs(determinant)>1e-10*scale*scale*scale) {
        // The cofactor matrix is inverse-transpose times determinant. Normalization
        // removes its magnitude; retain its sign for mirrored skin transforms.
        const double sign=determinant<0 ? -1. : 1.;
        n={sign*(c0.x*n.x+c0.y*n.y+c0.z*n.z),sign*(c1.x*n.x+c1.y*n.y+c1.z*n.z),
            sign*(c2.x*n.x+c2.y*n.y+c2.z*n.z)};
      } else if(const auto inverse=core::inverse(blend)) {
        // Keep the established pivoted singular/ill-conditioned behavior.
        const auto& m=inverse->m;
        n={m[0]*n.x+m[4]*n.y+m[8]*n.z,m[1]*n.x+m[5]*n.y+m[9]*n.z,m[2]*n.x+m[6]*n.y+m[10]*n.z};
      }
    }
    const auto length=std::sqrt(n.x*n.x+n.y*n.y+n.z*n.z);
    if(length>0) {n.x/=length;n.y/=length;n.z/=length;}
    SurfaceVertex attributes;
    for(unsigned u=0;u<2;++u) for(unsigned k=0;k<2;++k) attributes.uv[u][k]=vertex.uv[u][k];
    for(unsigned k=0;k<4;++k) attributes.color[k]=vertex.color[k];
    attributes.tangent[0]=float(t.x);attributes.tangent[1]=float(t.y);attributes.tangent[2]=float(t.z);
    attributes.tangent[3]=primitive.has_tangents ? tangent_sign : 0;
    mesh.surface.push_back(attributes);
    mesh.vertices.push_back({float(p.x),float(p.y),float(p.z)});
    mesh.normals.push_back({float(n.x),float(n.y),float(n.z)});
  }
  mesh.triangles.reserve(primitive.indices.size()/3);
  for(std::size_t i=0;i<primitive.indices.size();i+=3)
    mesh.triangles.push_back({primitive.indices[i],primitive.indices[i+1],primitive.indices[i+2]});
  return mesh;
}
const core::ResolvedSurfaceMaterial* solid_frame_surface(const SolidFrameObject& object) {
  if(!object.gltf)return object.surface_material.get();
  const auto& assignments=object.gltf->surface_materials;
  return object.gltf_node<assignments.size() && object.gltf_primitive<assignments[object.gltf_node].size()
    ? &assignments[object.gltf_node][object.gltf_primitive] : nullptr;
}
Material gltf_surface_material(const SolidFrameObject& object,core::RenderingSpace space) {
  const auto* resolved=solid_frame_surface(object);
  // A surface's look comes only from its resolved Material (shader-graph.md 4.6); without one,
  // an imported primitive shows the untextured fallback as a 3D primitive does.
  const auto authored=resolved ? resolved->surface : core::fallback_surface_material(false);
  const auto transform=color::rgb_transform(color::LinearRgbSpace::rec709,color::rendering_rgb_space(space));
  Material material;material.gltf=true;material.double_sided=authored.double_sided;
  if(resolved)material.surface_identity={resolved->material.handle(),resolved->tag.handle()};
  material.unlit=authored.unlit;material.alpha_mode=unsigned(authored.alpha);material.alpha_cutoff=authored.alpha_cutoff;
  // Displacement (SG-007): document units to World units; the tracers dice every mesh whose
  // program has a `displacement` segment (diced_mesh.hpp). A constant one offsets the mesh
  // instead (solid_scene_cache.cpp).
  material.displacement_scale=authored.displacement_scale*kWorldUnitsPerPixel;
  material.displacement_midlevel=authored.displacement_midlevel;
  material.displacement_offset=authored.displacement_offset*kWorldUnitsPerPixel;
  material.thin_walled=true;
  if(!object.gltf) {
    // A 3D primitive is a closed solid: its interior refracts and scatters, as an extruded
    // Solid's material does; its Material's Double Sided decides whether back faces draw.
    // Its ambient occlusion stays its own. Without a Material it draws both faces.
    if(!resolved || resolved->material.empty())material.double_sided=true;
    material.thin_walled=false;
    material.ao_strength=float(object.solid.ao.strength);
    material.ao_radius=std::min(float(object.solid.ao.radius)*kWorldUnitsPerPixel,10000.f);
  }
  material.color=convert_rgb({authored.base_color[0],authored.base_color[1],authored.base_color[2]},transform);
  material.emission=convert_rgb({authored.emissive[0],authored.emissive[1],authored.emissive[2]},transform);
  material.source_color={authored.base_color[0],authored.base_color[1],authored.base_color[2]};
  material.source_emission={authored.emissive[0],authored.emissive[1],authored.emissive[2]};
  for(unsigned i=0;i<9;++i) material.source_to_working[i]=float(transform.m[i]);
  material.roughness=authored.roughness;material.metalness=authored.metallic;
  // The advanced surface shades as a 3D object's Material does (solid_scene_cache.cpp).
  material.coat=authored.coat;material.transmission=authored.transmission;material.ior=authored.ior;
  material.subsurface_weight=authored.subsurface_weight;
  material.subsurface_radius=std::clamp(authored.subsurface_radius*kWorldUnitsPerPixel,.0001f,10000.f);
  // OpenPBR geometry_opacity: a constant Opacity, whatever the viewport's Alpha Mode.
  material.opacity=std::clamp(authored.base_color[3],0.f,1.f);
  // OpenPBR layer settings (shader-graph.md 5.7). A wired per-frame value can leave the
  // inspector's range, so each is clamped to OpenPBR's.
  const auto unit=[](float value) { return std::clamp(value,0.f,1.f); };
  const auto reflectance=[&](const std::array<float,3>& rgb) {
    return convert_rgb({unit(rgb[0]),unit(rgb[1]),unit(rgb[2])},transform);
  };
  material.transmission_color=reflectance(authored.transmission_color);
  material.transmission_depth=std::clamp(authored.transmission_depth*kWorldUnitsPerPixel,0.f,10000.f);
  auto& layers=material.layers;
  layers.diffuse_roughness=unit(authored.diffuse_roughness);
  layers.specular_weight=unit(authored.specular);
  layers.specular_color=reflectance(authored.specular_color);
  layers.coat_color=reflectance(authored.coat_color);
  layers.coat_roughness=unit(authored.coat_roughness);
  layers.coat_ior=std::clamp(authored.coat_ior,1.f,3.f);
  layers.coat_darkening=unit(authored.coat_darkening);
  layers.thin_film_weight=unit(authored.thin_film);
  layers.thin_film_thickness=std::clamp(authored.thin_film_thickness,0.f,2000.f)*.001f; // nm to OpenPBR micrometres
  layers.thin_film_ior=std::clamp(authored.thin_film_ior,1.f,3.f);
  return material;
}
}
