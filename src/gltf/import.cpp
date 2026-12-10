#include "import_context.hpp"
#include "vecto/color/icc.hpp"
#include <algorithm>
#include <array>
#include <string_view>
namespace vecto::core {
std::shared_ptr<const GltfSource> load_gltf_source(const std::filesystem::path& path,const ResourceBudget& budget,
                                                std::stop_token stop,GltfImportLimits limits) {
  using namespace gltf_detail;
  auto result=std::make_shared<GltfSource>(); ImportContext context(budget,stop,limits,*result,path.parent_path());
  context.check(); const auto filename=path.u8string(); cgltf_data* raw{};
  context.skipped=splat_buffer_ranges(path);
  const auto parsed=cgltf_parse_file(&context.options,reinterpret_cast<const char*>(filename.c_str()),&raw);
  std::unique_ptr<cgltf_data,decltype(&cgltf_free)> data(raw,cgltf_free);
  context.check(); require(parsed==cgltf_result_success,"Cannot parse glTF/GLB (invalid, missing, or over budget)");
  require(data->buffers_count<=1024 && data->buffer_views_count<=100000 && data->accessors_count<=100000,"glTF resource count exceeds limit");
  constexpr std::array supported{std::string_view("KHR_materials_unlit"),std::string_view("KHR_texture_transform"),
      std::string_view("KHR_lights_punctual"),std::string_view("KHR_materials_emissive_strength"),
      std::string_view("KHR_gaussian_splatting")};
  const auto supports=[&](std::string_view extension) {return std::find(supported.begin(),supported.end(),extension)!=supported.end();};
  for (std::size_t i=0;i<data->extensions_required_count;++i)
    if (!supports(data->extensions_required[i])) throw std::runtime_error("Unsupported required glTF extension: "+std::string(data->extensions_required[i]));
  for (std::size_t i=0;i<data->extensions_used_count;++i)
    if (!supports(data->extensions_used[i])) result->warnings.push_back("Optional extension ignored: "+context.name(data->extensions_used[i]));
  const auto loaded=cgltf_load_buffers(&context.options,data.get(),reinterpret_cast<const char*>(filename.c_str()));
  context.check(); require(loaded==cgltf_result_success,"Cannot load bounded local glTF buffers");
  validate_buffers(context,*data);
  require(cgltf_validate(data.get())==cgltf_result_success,"Invalid glTF buffer/accessor structure");
  extract_meshes(context,*data); extract_materials(context,*data); extract_structure(context,*data); extract_animation(context,*data);
  for (const auto& node:result->nodes) if (node.skin && node.mesh) {
    const auto count=result->skins[*node.skin].joints.size();
    for (const auto& primitive:result->meshes[*node.mesh].primitives) {
      require(primitive.has_skin_attributes,"glTF skinned primitive lacks joints/weights");
      for (const auto& vertex:primitive.vertices) for (unsigned k=0;k<4;++k)
        require(vertex.joints[k]<count,"glTF vertex joint exceeds its skin");
    }
  }
  for (const auto& mesh:result->meshes) for (const auto& primitive:mesh.primitives) if (primitive.material) {
    const auto& m=result->materials[*primitive.material];
    for (const auto* binding:{&m.base_map,&m.metal_rough_map,&m.normal_map,&m.emissive_map,&m.occlusion_map})
      require(!binding->texture || (primitive.uv_sets&(1U<<binding->uv)),"glTF material references missing UV coordinates");
  }
  context.check();
  result->fingerprint=color::icc::sha256_hex({reinterpret_cast<const std::uint8_t*>(context.digests.data()),context.digests.size()});
  // Catch invalid hierarchy/quaternions before a source can enter a document.
  (void)sample_gltf_pose(*result,std::nullopt,0);
  return result;
}
}
