#include "particles_3d_object_color.hpp"
#include "shader_graph_resolve.hpp"
#include "vecto/core/appearance_entry_evaluation.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/half_float.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/surface_material_family.hpp"
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <string>
#include <utility>

namespace vecto::core {
namespace {
std::atomic<Particle3DTextureDecoder> decoder{nullptr};

// A surface's colour as particles inherit it: its Material's constant Base Color. A graph's
// textures and varying outputs are not sampled here (Materials on particles, shader-graph.md
// SG-005), so a textured Material gives its Surface Output's own Base Color value.
Particle3DPartColor part_color(const SurfaceValues& surface) {
  Particle3DPartColor result;
  result.factor=surface.base_color;
  return result;
}
} // namespace

void set_particle_3d_texture_decoder(Particle3DTextureDecoder value) noexcept {decoder.store(value);}
Particle3DTextureDecoder particle_3d_texture_decoder() noexcept {return decoder.load();}

std::array<std::uint32_t,2> particle_3d_half_color(const std::array<float,4>& c) noexcept {
  const auto h=[](float value){return std::uint32_t(float_to_half(std::isfinite(value)?std::max(value,0.f):0.f));};
  return {h(c[0])|h(c[1])<<16,h(c[2])|h(c[3])<<16};
}

std::vector<std::vector<Particle3DPartColor>> particle_3d_model_colors(const Document& document,const ImageIntent& image) {
  const auto& source=*image.gltf_source;
  std::vector<std::vector<Particle3DPartColor>> result(source.nodes.size());
  std::vector<const GroupIntent*> proxies(source.nodes.size(),nullptr);
  for(const auto& group:document.groups())if(group.gltf_proxy && group.gltf_proxy->reference==image.id && group.gltf_proxy->node<proxies.size())
    proxies[group.gltf_proxy->node]=&group;
  for(std::size_t node=0;node<source.nodes.size();++node) {
    if(!source.nodes[node].mesh)continue;
    const auto& primitives=source.meshes.at(*source.nodes[node].mesh).primitives;
    for(std::size_t primitive=0;primitive<primitives.size();++primitive) {
      // Material tags decide on proxied nodes (as the frame the renderers draw resolves them),
      // their graphs giving the values (gltf_frame.cpp). The colours are static: the graph at
      // frame 0. A missing texture source changes no constant, so its warning is not needed.
      if(proxies[node]) {
        auto resolved=document.surface_materials.resolve(proxies[node]->id,{image.id,image.digest,node,primitive},false);
        (void)apply_shader_graph(document,image.id,0,resolved);
        result[node].push_back(part_color(resolved.surface));
      } else {
        // Without a Material tag decision the surface shows the untextured fallback, as in the
        // renderers; the file's own material record is never its look.
        result[node].push_back(part_color(fallback_surface_material(false)));
      }
    }
  }
  return result;
}

void hash_particle_3d_color(ContentHasher& hash,const Particle3DPartColor& color) {
  for(const float value:color.factor)hash << value;
  hash << (color.texture?color.texture->digest:0U);
  for(const float value:color.transform)hash << value;
  hash << color.uv << color.wrap_s << color.wrap_t << color.linear;
}

std::uint32_t particle_3d_color_block(Particle3DShapeSource& table,const Particle3DPartColor& color) {
  auto& out=table.words;
  const auto offset=std::uint32_t(out.size());
  const auto factor=particle_3d_half_color(color.factor);
  out.push_back(factor[0]);out.push_back(factor[1]);
  if(color.texture) {
    auto found=std::ranges::find(table.textures,color.texture);
    if(found==table.textures.end()){table.textures.push_back(color.texture);found=table.textures.end()-1;}
    table.texture_words.push_back({std::uint32_t(out.size()),std::uint32_t(found-table.textures.begin())});
  }
  out.push_back(UINT32_MAX); // The renderer writes the texture's first texel word here.
  out.push_back(color.texture?color.texture->width:0U);out.push_back(color.texture?color.texture->height:0U);
  out.push_back((color.wrap_s&0xffffU)|(color.wrap_t&0xffffU)<<16);out.push_back(color.linear?1U:0U);
  for(const float value:color.transform)out.push_back(std::bit_cast<std::uint32_t>(value));
  return offset;
}

void particle_3d_color_vertex(std::vector<std::uint32_t>& out,const std::array<float,2>& uv,const std::array<float,4>& color) {
  out.push_back(std::bit_cast<std::uint32_t>(uv[0]));out.push_back(std::bit_cast<std::uint32_t>(uv[1]));
  const auto half=particle_3d_half_color(color);out.push_back(half[0]);out.push_back(half[1]);
}

std::array<float,4> particle_3d_linear_color(const Color& color) noexcept {
  const auto linear=color_in_space(color,ColorSpace::linear_srgb);
  return {float(linear.red),float(linear.green),float(linear.blue),float(linear.alpha)};
}

Particle3DPaint particle_3d_item_paint(const std::shared_ptr<const std::vector<DrawItem>>& items,std::size_t index,bool stroke) {
  Particle3DPaint result{items,index};
  const auto& item=items->at(index);
  const EvaluatedAppearanceEntry *fill=nullptr,*outline=nullptr;
  // The topmost entry of each kind (later entries draw over earlier ones), Style tags last.
  const auto visit=[&](const auto& entries) {
    for(const auto& entry:entries) {
      if(entry.kind==AppearanceEntryKind::stroke)outline=&entry;
      else if(entry.kind==AppearanceEntryKind::fill)fill=&entry;
    }
  };
  visit(item.appearance_program);
  for(const auto& style:item.style_program)visit(style.entries);
  result.entry=stroke?(outline?outline:fill):(fill?fill:outline);
  if(result.entry)result.uniform=!result.entry->path_length_material && result.entry->material.type==FillMaterialType::solid;
  return result;
}

std::array<float,4> particle_3d_paint_color(const Particle3DPaint& paint,Point point,double along) {
  if(!paint.entry)return {1,1,1,1};
  const auto& item=paint.items->at(paint.item);
  const auto color=paint.uniform?color_in_space(paint.entry->color,ColorSpace::linear_srgb):Color{};
  if(paint.uniform)return {float(color.red),float(color.green),float(color.blue),float(color.alpha)};
  const auto sampled=sample_appearance_entry_color(*paint.entry,item,transform_point(item.world_matrix,point),along);
  return {float(sampled.red),float(sampled.green),float(sampled.blue),float(sampled.alpha)};
}
} // namespace vecto::core
