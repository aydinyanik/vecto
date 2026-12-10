#include "vecto/platform/environment.hpp"
#include "layer_participant_resolve.hpp"
#include "renderer/skia_blend_mode.hpp"
#include "renderer/skia_working_color.hpp"
#include "solid/render/solid_frame_input.hpp"
#include "solid/render/primary_composition.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
namespace vecto::renderer::gltf {
namespace {
void require(bool value,const char* reason){if(!value)throw std::runtime_error(reason);}
const core::Layer3DRegion& region(const solid::SolidFrameInput& frame) {
  require(frame.primary_region && frame.primary_region->program,"Participant composition requires a primary region");
  return frame.primary_region->program->regions.at(frame.primary_region->id.ordinal);
}
sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image?image->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kNearest)):SkShaders::Color(SK_ColorTRANSPARENT);
}
}
struct LayerParticipantResolve::State final {
  solid::SolidFrameInput frame;sk_sp<SkImage> prefix;
  std::vector<solid::PrimaryRasterSample> records;
  std::vector<float> opacities;
  std::vector<std::size_t> participants;unsigned sample{},samples{1};
  sk_sp<SkSurface> output,residual,publication;sk_sp<SkRuntimeEffect> effect;
  std::shared_ptr<core::ResourceBudget::Lease> lease;
  unsigned batch_samples()const {
    // Publish the first sample immediately, then amortize bridge and UI work.
    const auto rows=unsigned(records.size());
    return std::min({sample?4u:1u,samples-sample,64u/rows,8192u/(frame.height*rows)});
  }
};
// Shadow catchers are not participants here: Filament does not draw them, and the body
// builder applies their shadows to the prefix (Layer3DBodyBuilder::accept_raster_region).
bool LayerParticipantResolve::needed(const solid::SolidFrameInput& frame) {
  if(!frame.primary_region || !frame.primary_region->program)return false;
  const auto& program=*frame.primary_region->program;
  for(const auto id:region(frame).primary_participants) {
    const auto& p=program.participants.at(id);
    if(p.id.kind==core::Layer3DParticipantKind::catcher)continue;
    if(p.blend!=core::BlendMode::normal || (p.id.kind!=core::Layer3DParticipantKind::artwork && p.opacity!=1))return true;
  }
  return false;
}
LayerParticipantResolve::LayerParticipantResolve(const solid::SolidFrameInput& frame,sk_sp<SkImage> prefix,
    GrRecordingContext* context,const core::ResourceBudget& budget):state_(std::make_unique<State>()) {
  auto& s=*state_;s.frame=frame;s.prefix=std::move(prefix);
  for(const auto id:region(frame).primary_participants) {
    const auto& participant=frame.primary_region->program->participants.at(id);
    if(participant.id.kind==core::Layer3DParticipantKind::catcher)continue;
    s.participants.push_back(id);
    s.records.push_back({std::uint32_t(id),0});
    s.opacities.push_back(participant.id.kind==core::Layer3DParticipantKind::artwork?1:participant.opacity);
  }
  const auto count=s.participants.size();
  const auto record_count=s.records.size();
  require(context && count && count<=64 && record_count<=64 && frame.width && frame.width<=4096 && frame.height && record_count*frame.height<=8192,
      "Participant composition exceeds bounded GPU record capacity");
  require(!s.prefix || (unsigned(s.prefix->width())==frame.width && unsigned(s.prefix->height())==frame.height),"Participant prefix dimensions mismatch");
  // Ganesh's pinned Vulkan caps expose F16, not F32 render targets. Preserve
  // a compensated mean as high + residual, measured against the actual stored
  // high snapshot. Charge all three surfaces, COW and retirement plus prefix data.
  const auto burst_capacity=std::min({std::size_t(4),64/record_count,8192/(record_count*frame.height)});
  const auto bytes_per_pixel=80+16*(burst_capacity-1); // Deferred high/low COW per extra sample.
  s.lease=std::make_shared<core::ResourceBudget::Lease>(budget.reserve(std::size_t(frame.width)*frame.height*bytes_per_pixel,"Filament participant records"));
  const auto info=working_info(int(frame.width),int(frame.height));
  s.output=SkSurfaces::RenderTarget(context,skgpu::Budgeted::kYes,info);
  s.residual=SkSurfaces::RenderTarget(context,skgpu::Budgeted::kYes,info);
  s.publication=SkSurfaces::RenderTarget(context,skgpu::Budgeted::kYes,info);
  require(s.output && s.residual && s.publication,"Participant GPU surfaces unavailable");
  s.output->getCanvas()->clear(SK_ColorTRANSPARENT);s.residual->getCanvas()->clear(SK_ColorTRANSPARENT);
  const auto contributes=[&](auto id){
    const auto found=std::ranges::find(s.participants,id);
    return found!=s.participants.end() && s.opacities[std::size_t(found-s.participants.begin())]>0;
  };
  for(const auto& object:frame.objects)if(object.gltf && object.gltf->source && contributes(object.participant)) {
    // The look is the resolved Material's (shader-graph.md 4.6), never the file's own record.
    const auto* surface=solid::solid_frame_surface(object);
    if(surface && surface->surface.alpha==core::GltfAlpha::blend)
      s.samples=std::max(1u,frame.settings.sample_ceiling);
  }
  // Native solids emit one coverage result at the nearest surface. Their alpha
  // is uniform, so the capture shader shares a pixel/sample decision across all
  // of that participant's triangles instead of trying farther covered surfaces.
  for(const auto& object:frame.objects)if(!object.gltf && object.solid.material.base_color.alpha>0 &&
      object.solid.material.base_color.alpha<1 && contributes(object.participant))
    s.samples=std::max(1u,frame.settings.sample_ceiling);
  const auto n=std::to_string(count);
  std::string code="uniform shader records; uniform shader prefix; uniform float width; uniform float height; uniform float recordOffset;half4 recordAt(float2 p){return records.eval(p+float2(0,recordOffset));}";
  for(std::size_t i=0;i<count;++i)code+="uniform blender blend"+std::to_string(i)+";";
  code+="half4 main(float2 p){ int depth["+n+"]; half4 colors["+n+"];";
  for(std::size_t i=0;i<count;++i) {
    const auto index=std::to_string(i);const auto row=index;
    const float opacity=s.opacities[i];
    code+="{float2 q=p+float2(0,height*"+row+");float3 d=float3(recordAt(q+float2(width,0)).rgb);depth["+index+"]=int(d.x)+int(d.y)*2048+int(d.z)*4194304;colors["+index+"]=recordAt(q)*"+std::to_string(opacity)+";}";
  }
  code+="half4 initial=prefix.eval(p);half4 result=initial;for(int pass=0;pass<"+n+";++pass){int chosen=-1;int nearest=2147483647;";
  // Lowest positive reversed-Z depth is the farthest record. Ascending paint tie
  // resolves equal depths in authored order, independent of capture scheduling.
  std::vector<std::size_t> order(count);for(std::size_t i=0;i<count;++i)order[i]=i;
  std::stable_sort(order.begin(),order.end(),[&](auto a,auto b){return frame.primary_region->program->participants[s.participants[a]].paint_tie<frame.primary_region->program->participants[s.participants[b]].paint_tie;});
  for(const auto i:order){const auto index=std::to_string(i);code+="if(depth["+index+"]>0 && depth["+index+"]<nearest){chosen="+index+";nearest=depth["+index+"];}";}
  code+="if(chosen<0)break;";
  for(std::size_t i=0;i<count;++i) {
    const auto index=std::to_string(i);
    code+="if(chosen=="+index+")result=blend"+index+".eval(colors["+index+"],result);";
  }
  for(std::size_t i=0;i<count;++i){const auto index=std::to_string(i);code+="if(chosen=="+index+")depth["+index+"]=0;";}
  code+="}return result-initial;}";
  auto compiled=SkRuntimeEffect::MakeForShader(SkString(code));
  if(!compiled.effect)throw std::runtime_error("Participant resolve shader: "+std::string(compiled.errorText.c_str()));s.effect=std::move(compiled.effect);
}
LayerParticipantResolve::~LayerParticipantResolve()=default;
bool LayerParticipantResolve::complete()const{return state_->sample==state_->samples;}
std::shared_ptr<const solid::SolidFrameInput> LayerParticipantResolve::request()const {
  const auto& s=*state_;require(!complete(),"Participant capture requested after completion");
  auto frame=std::make_shared<solid::SolidFrameInput>(s.frame);frame->width*=2;frame->height*=unsigned(s.records.size())*s.batch_samples();
  auto batch=std::make_shared<solid::PrimaryRasterBatch>();batch->width=s.frame.width;batch->height=s.frame.height;
  for(unsigned i=0;i<s.batch_samples();++i)for(auto record:s.records){record.sample=s.sample+i;batch->records.push_back(record);}
  frame->raster_batch=std::move(batch);
  auto input=std::make_shared<solid::PrimaryRegionInput>(*frame->primary_region);input->width=frame->width;input->height=frame->height;frame->primary_region=std::move(input);
  solid::bind_frame_identity(*frame);return frame;
}
void LayerParticipantResolve::accept(const sk_sp<SkImage>& image) {
  auto& s=*state_;require(!complete() && image && unsigned(image->width())==s.frame.width*2 && unsigned(image->height())==s.frame.height*s.records.size()*s.batch_samples(),"Participant packed image dimensions mismatch");
  if(vecto::platform::environment_set("VECTO_FILAMENT_PARTICIPANT_DIAGNOSTIC")) {
    std::vector<std::array<float,4>> pixels(std::size_t(image->width())*image->height());
    const auto info=SkImageInfo::Make(image->width(),image->height(),kRGBA_F32_SkColorType,kPremul_SkAlphaType);
    require(image->readPixels(GrAsDirectContext(s.output->recordingContext()),info,pixels.data(),std::size_t(image->width())*16,0,0),"Participant diagnostic readback failed");
    for(std::size_t row=0;row<s.records.size();++row) {
      std::size_t color_count{},depth_count{},depth_alpha{};float max_color{},max_depth{};
      for(unsigned y=0;y<s.frame.height;++y)for(unsigned x=0;x<s.frame.width;++x) {
        const auto offset=(row*s.frame.height+y)*image->width()+x;const auto& c=pixels[offset];const auto& d=pixels[offset+s.frame.width];
        color_count+=c[3]>.01f;depth_count+=d[0]+d[1]+d[2]>0;depth_alpha+=d[3]>.01f;
        max_color=std::max({max_color,c[0],c[1],c[2]});max_depth=std::max({max_depth,d[0],d[1],d[2]});
      }
      std::fprintf(stderr,"Filament participant record=%zu id=%u sample=%u color_pixels=%zu color_max=%g depth_pixels=%zu depth_alpha=%zu depth_max=%g opacity=%g\n",row,s.records[row].participant,s.sample,color_count,max_color,depth_count,depth_alpha,max_depth,s.frame.primary_region->program->participants[s.records[row].participant].opacity);
    }
  }
  const auto batch_count=s.batch_samples();
  for(unsigned batch_index=0;batch_index<batch_count;++batch_index) {
  SkPaint paint;
  SkRuntimeShaderBuilder builder(s.effect);builder.child("records")=raw(image);builder.child("prefix")=raw(s.prefix);
  builder.uniform("width")=float(s.frame.width);builder.uniform("height")=float(s.frame.height);
  builder.uniform("recordOffset")=float(batch_index*s.frame.height*s.records.size());
  const core::BlendModeSpaceScope space(s.frame.primary_region->program->blend_space);
  for(std::size_t i=0;i<s.participants.size();++i)builder.child(("blend"+std::to_string(i)).c_str())=detail::blend_mode_blender(s.frame.primary_region->program->participants[s.participants[i]].blend);
  const auto source=builder.makeShader();require(bool(source),"Participant resolve shader unavailable");
  static const auto average=SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader source,oldHigh,oldLow,newHigh;
    uniform float weight;uniform int correction;
    float4 main(float2 p){
      float4 previous=float4(oldHigh.eval(p))+float4(oldLow.eval(p));
      float4 updated=previous+(float4(source.eval(p))-previous)*weight;
      return correction!=0?updated-float4(newHigh.eval(p)):updated;
    }
  )")).effect;
  require(bool(average),"Participant compensated average shader unavailable");
  const auto old_high=s.output->makeImageSnapshot(),old_low=s.residual->makeImageSnapshot();
  require(old_high && old_low,"Participant mean snapshots unavailable");
  SkRuntimeShaderBuilder averaging(average);averaging.child("source")=source;
  averaging.child("oldHigh")=raw(old_high);averaging.child("oldLow")=raw(old_low);
  averaging.child("newHigh")=raw({});averaging.uniform("weight")=1.f/float(s.sample+1);averaging.uniform("correction")=0;
  paint.setBlendMode(SkBlendMode::kSrc);paint.setShader(averaging.makeShader());
  s.output->getCanvas()->drawRect(SkRect::MakeWH(float(s.frame.width),float(s.frame.height)),paint);
  const auto high=s.output->makeImageSnapshot();require(bool(high),"Participant quantized high snapshot unavailable");
  averaging.child("newHigh")=raw(high);averaging.uniform("correction")=1;paint.setShader(averaging.makeShader());
  s.residual->getCanvas()->drawRect(SkRect::MakeWH(float(s.frame.width),float(s.frame.height)),paint);++s.sample;
  }
}
sk_sp<SkImage> LayerParticipantResolve::image()const {
  require(state_->sample>0,"Participant image requested before first complete sample");
  static const auto combine=SkRuntimeEffect::MakeForShader(SkString("uniform shader high,low;float4 main(float2 p){return float4(high.eval(p))+float4(low.eval(p));}")).effect;
  require(bool(combine),"Participant publication shader unavailable");SkRuntimeShaderBuilder combined(combine);
  combined.child("high")=raw(state_->output->makeImageSnapshot());combined.child("low")=raw(state_->residual->makeImageSnapshot());
  SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);paint.setShader(combined.makeShader());
  state_->publication->getCanvas()->drawRect(SkRect::MakeWH(float(state_->frame.width),float(state_->frame.height)),paint);
  struct Owner {std::shared_ptr<core::ResourceBudget::Lease> lease;sk_sp<SkImage> image;};
  auto owner=std::make_unique<Owner>();owner->lease=state_->lease;owner->image=state_->publication->makeImageSnapshot();
  GrBackendTexture texture;GrSurfaceOrigin origin{};
  require(owner->image && SkImages::GetBackendTextureFromImage(owner->image,&texture,true,&origin),"Participant snapshot texture unavailable");
  auto* context=GrAsDirectContext(state_->output->recordingContext());require(context,"Participant resolve requires a direct GPU context");
  auto result=SkImages::BorrowTextureFrom(context,texture,origin,kRGBA_F16_SkColorType,kPremul_SkAlphaType,nullptr,
      [](void* value){delete static_cast<Owner*>(value);},owner.release());
  require(bool(result),"Participant snapshot lifetime wrapper failed");return result;
}
}
