#include "vecto/platform/environment.hpp"
#include "skia_material_field.hpp"
#include "skia_field_pass_shader.hpp"
#include "linux/solid_vulkan_interop.hpp"
#include "solid/render/scene.hpp"
#include "solid/render/external_artwork.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
namespace vecto::renderer {
sk_sp<SkShader> material_field_shader(const core::MaterialFieldMap& map) {
  if((!map.program && !map.program_v && !map.program_rotation) || !map.width || !map.height || map.bounds.empty())return {};
  const auto channel=[&](const auto& program,double low,double high) {
    if(!program)return SkShaders::Color(SkColor4f{0,0,0,1},nullptr);
    core::EvaluatedEffect::ParameterMap parameter;parameter.pass_program=program;
    const double extent=high-low;
    return detail::field_pass_parameter_shader(parameter,map.bounds,1,extent>0?1/extent:0,extent>0?-low/extent:0);
  };
  auto u=channel(map.program,map.minimum,map.maximum),v=channel(map.program_v,map.minimum_v,map.maximum_v);
  auto r=channel(map.program_rotation,map.minimum_rotation,map.maximum_rotation);
  if(!u || !v || !r)return {};
  static const auto effect=SkRuntimeEffect::MakeForShader(SkString(
      "uniform shader u; uniform shader v; uniform shader r; half4 main(float2 p) { return half4(u.eval(p).r,v.eval(p).r,r.eval(p).r,1); }")).effect;
  if(!effect)throw std::runtime_error("Material Field channel shader failed");
  SkRuntimeShaderBuilder builder(effect);builder.child("u")=std::move(u);builder.child("v")=std::move(v);builder.child("r")=std::move(r);
  auto shader=builder.makeShader();
  return shader ? shader->makeWithLocalMatrix(SkMatrix::Scale(float(map.width/map.bounds.width),float(map.height/map.bounds.height))) : nullptr;
}
std::shared_ptr<const solid::CanvasTexture> MaterialFieldBakeCache::get(std::shared_ptr<const core::MaterialFieldMap> map,const char* renderer) {
  renderer_=renderer;
  if(!map || (!map->program && !map->program_v && !map->program_rotation))return {};
  std::erase_if(entries_,[&](const auto& pair) {
    const bool expired=pair.second.source.expired() || pair.second.texture.expired();
    if(expired)++stats_.retired;
    return expired;
  });
  if(const auto it=entries_.find(map.get());it!=entries_.end())if(auto texture=it->second.texture.lock()) {++stats_.hits;trace("hit");return texture;}
  if(!map->width || !map->height || map->width>512 || map->height>512)throw std::runtime_error("Material Field bake extent exceeds limit");
  const auto device=linux_platform::shared_device_uuid();
  if(!device || !linux_platform::external_interop_available())return {};
  const auto shader=material_field_shader(*map);if(!shader)return {};
  const auto began=std::chrono::steady_clock::now();
  std::string error;
  auto exported=linux_platform::render_exported_artwork(map->width,map->height,[&](SkCanvas& canvas) {
    SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);paint.setShader(shader);
    canvas.drawRect(SkRect::MakeWH(float(map->width),float(map->height)),paint);
  },error,[budget=budget_](std::size_t bytes) {return budget->reserve(solid::RenderAllocation::textures,bytes);});
  if(!exported)throw std::runtime_error("Material Field bake failed: "+error);
  auto external=std::make_shared<solid::ExternalArtwork>();
  external->memory_fd=exported->image.memory_fd;external->ready_fd=exported->ready_fd;
  external->bytes=exported->image.bytes;external->dedicated=exported->image.dedicated;
  external->width=map->width;external->height=map->height;external->device_uuid=*device;
  external->raw_data=true;external->allocation=exported->image.allocation;
  auto texture=std::make_shared<solid::CanvasTexture>();texture->width=map->width;texture->height=map->height;
  texture->external=std::move(external);texture->field_source=map;
  entries_[map.get()]={map,texture};++stats_.misses;
  stats_.bake_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-began).count();
  trace("bake");
  return texture;
}
void MaterialFieldBakeCache::clear() {stats_.retired+=entries_.size();entries_.clear();trace("clear");}
void MaterialFieldBakeCache::trace(const char* event) const {
  if(vecto::platform::environment_set("VECTO_FIELD_MAP_TRACE"))std::fprintf(stderr,"Field map renderer=%s event=%s bake_ms=%.3f hits=%zu misses=%zu retired=%zu resident_bytes=%zu\n",renderer_.c_str(),event,stats_.bake_ms,stats_.hits,stats_.misses,stats_.retired,budget_->bytes());
}
MaterialFieldBakeCache::Stats MaterialFieldBakeCache::stats() const {auto result=stats_;result.resident_bytes=budget_->bytes();return result;}
}
