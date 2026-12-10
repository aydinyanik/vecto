#include "layer_lens_resolve.hpp"
#include "renderer/skia_camera_lens.hpp"
#include "renderer/skia_lens_distortion.hpp"
#include "renderer/skia_working_color.hpp"
#include "renderer/skia_layer_3d_export.hpp"
#include "renderer/linux/solid_vulkan_interop.hpp"
#include "solid/render/scene.hpp"
#include "solid/render/solid_frame_input.hpp"
#include "solid/render/primary_composition.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkShader.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkTileMode.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
namespace vecto::renderer::gltf {
namespace {
void require(bool ok,const char* reason) {if(!ok)throw std::runtime_error(reason);}
SkPath polygon(const std::vector<core::Point>& points) {
  SkPathBuilder path;
  for(std::size_t i=0;i<points.size();++i) {
    if(i)path.lineTo(float(points[i].x),float(points[i].y));
    else path.moveTo(float(points[i].x),float(points[i].y));
  }
  path.close();return path.detach();
}
}
struct LayerLensResolve::State final {
  std::shared_ptr<core::ResourceBudget::Lease> lease;
  sk_sp<SkSurface> output;
  detail::CameraLensPlan plan;
  core::CameraLensEffect adapter;
  core::EvaluationQuality quality;
  SkMatrix to_raw;
  double density{};
  unsigned width{},height{};
  std::size_t level{};
  LensReceiverImages receivers;
  std::shared_ptr<core::ResourceBudget::Lease> receiver_lease;
  sk_sp<SkSurface> receiver_surface;
  sk_sp<SkImage> receiver_image;
  std::shared_ptr<const solid::CanvasTexture> receiver_texture;
  std::size_t receiver_level{~std::size_t{}};
  std::shared_ptr<const solid::CanvasTexture> map_receiver(const sk_sp<SkImage>& raw,core::RenderingSpace space) {
    if(!raw)return {};
    const auto& current=plan.levels[level];
    const core::Rect bounds{current.source.x,current.source.y,width/current.scale,height/current.scale};
    SkMatrix raw_to_device;require(to_raw.invert(&raw_to_device),"Receiver raw film mapping is singular");
    SkMatrix input_matrix;input_matrix.setConcat(SkMatrix::Translate(float(-bounds.x),float(-bounds.y)),raw_to_device);
    const auto child=raw->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kLinear),&input_matrix);
    core::EvaluatedEffect effect;effect.type=core::EffectType::lens_distortion;effect.lens_distortion=adapter.settings;
    effect.lens_distortion.direction=core::LensDirection::correct;
    effect.lens_reference_bounds=adapter.reference;effect.lens_source_bounds=plan.output;effect.lens_output_bounds=bounds;
    const auto shader=detail::lens_distortion_shader(effect,bounds,plan.output,1,quality,child);
    require(bool(shader),"Receiver inverse lens shader unavailable");
    auto& surface=receiver_surface;auto& canvas=*surface->getCanvas();
    canvas.clear(SK_ColorTRANSPARENT);SkAutoCanvasRestore restore(&canvas,true);canvas.scale(float(current.scale),float(current.scale));
    SkPaint paint;paint.setShader(shader);paint.setBlendMode(SkBlendMode::kSrc);canvas.drawRect(SkRect::MakeWH(float(bounds.width),float(bounds.height)),paint);
    // Keep the allocation charge through queued GPU reads of the source alias.
    struct ImageOwner final {std::shared_ptr<core::ResourceBudget::Lease> lease;sk_sp<SkImage> image;};
    auto image_owner=std::make_unique<ImageOwner>();image_owner->lease=receiver_lease;image_owner->image=surface->makeImageSnapshot();
    GrBackendTexture texture;GrSurfaceOrigin origin{};
    require(image_owner->image && SkImages::GetBackendTextureFromImage(image_owner->image,&texture,true,&origin),"Receiver lens prefix texture unavailable");
    auto* context=GrAsDirectContext(surface->recordingContext());require(context,"Receiver lens requires a direct GPU context");
    auto image=SkImages::BorrowTextureFrom(context,texture,origin,kRGBA_F16_SkColorType,kPremul_SkAlphaType,nullptr,
        [](void* resource){delete static_cast<ImageOwner*>(resource);},image_owner.release());
    require(bool(image),"Receiver lens prefix lifetime wrapper failed");receiver_image=image;
    const auto device=linux_platform::shared_device_uuid();require(bool(device),"Receiver lens GPU device unavailable");
    struct ExportOwner final {std::shared_ptr<core::ResourceBudget::Lease> lease;std::shared_ptr<const solid::CanvasTexture> texture;};
    auto owner=std::make_shared<ExportOwner>();owner->lease=receiver_lease;owner->texture=export_layer_3d_prefix(image,space,*device);
    require(owner->texture && owner->texture->external,"Receiver lens GPU prefix export failed");
    return std::shared_ptr<const solid::CanvasTexture>(owner,owner->texture.get());
  }
};
LayerLensResolve::LayerLensResolve(const solid::SolidFrameInput& frame,GrRecordingContext* context,
    const core::ResourceBudget& budget,core::EvaluationQuality quality,unsigned retained_width,unsigned retained_height,LensReceiverImages receivers)
    :state_(std::make_unique<State>()) {
  auto& s=*state_;s.quality=quality;s.receivers=std::move(receivers);
  require(context && frame.width && frame.height,"Lens resolve requires a GPU film");
  const auto& f=frame.film;const double det=f.xx*f.yy-f.xy*f.yx;
  require(std::isfinite(det) && std::abs(det)>1e-12,"Lens film mapping is singular");
  const double a=frame.width*f.yy/det,b=-frame.width*f.xy/det,c=-frame.height*f.yx/det,d=frame.height*f.xx/det;
  const double sum=a*a+b*b+c*c+d*d;
  s.density=std::sqrt(.5*(sum+std::sqrt(std::max(0.,sum*sum-4*(a*d-b*c)*(a*d-b*c)))));
  require(std::isfinite(s.density) && s.density>0,"Lens film sampling is invalid");
  const auto lens=core::spatial_lens(frame.camera,{});require(bool(lens),"Lens resolve requires a distorted camera");
  auto device=*lens;device.lens.center.x*=s.density;device.lens.center.y*=s.density;device.lens.focal*=s.density;
  const auto adapter=core::camera_lens_effect(device.lens);require(bool(adapter),"Lens shader adapter is unavailable");s.adapter=*adapter;
  const double x0=std::min({f.x0,f.x0+f.xx,f.x0+f.xy,f.x0+f.xx+f.xy});
  const double x1=std::max({f.x0,f.x0+f.xx,f.x0+f.xy,f.x0+f.xx+f.xy});
  const double y0=std::min({f.y0,f.y0+f.yx,f.y0+f.yy,f.y0+f.yx+f.yy});
  const double y1=std::max({f.y0,f.y0+f.yx,f.y0+f.yy,f.y0+f.yx+f.yy});
  const core::Rect clip{x0*s.density,y0*s.density,(x1-x0)*s.density,(y1-y0)*s.density};
  const double pixels=std::max(double(1<<20),2.*frame.width*frame.height);
  auto plan=detail::camera_lens_plan(device,std::nullopt,clip,pixels);
  if(plan)s.plan=std::move(*plan);
  require(s.plan.levels.size()<=4,"Lens plan exceeds its level bound");
  s.width=retained_width;s.height=retained_height;
  for(auto& level:s.plan.levels) {
    const auto r=SkRect::MakeXYWH(float(level.source.x),float(level.source.y),float(level.source.width),float(level.source.height)).roundOut();
    level.source={double(r.left()),double(r.top()),double(r.width()),double(r.height())};
    const double width=std::max(1.,std::ceil(r.width()*level.scale)),height=std::max(1.,std::ceil(r.height()*level.scale));
    require(std::isfinite(width) && std::isfinite(height) && width<=16384 && height<=16384,"Lens level exceeds maximum dimensions");
    s.width=std::max(s.width,unsigned(width));s.height=std::max(s.height,unsigned(height));
  }
  require(s.width<=16384 && s.height<=16384 && frame.width<=16384 && frame.height<=16384,"Lens film exceeds maximum dimensions");
  s.to_raw.setAll(float(a/s.density),float(b/s.density),float(-a*f.x0-b*f.y0),
      float(c/s.density),float(d/s.density),float(-c*f.x0-d*f.y0),0,0,1);
  s.lease=std::make_shared<core::ResourceBudget::Lease>(budget.reserve(std::size_t(frame.width)*frame.height*8,"Filament lens resolve"));
  s.output=SkSurfaces::RenderTarget(context,skgpu::Budgeted::kYes,working_info(int(frame.width),int(frame.height)));
  require(bool(s.output),"Lens resolve GPU allocation failed");s.output->getCanvas()->clear(SK_ColorTRANSPARENT);
  if(s.receivers.prefix) {
    // Raw snapshots, scratch copy-on-write overlap, and previous/current exported pairs.
    // Aliases keep this bounded charge alive through deferred GPU retirement.
    const auto bytes=std::size_t(frame.width)*frame.height*16+std::size_t(s.width)*s.height*64;
    s.receiver_lease=std::make_shared<core::ResourceBudget::Lease>(budget.reserve(bytes,"Filament lens receiver prefixes"));
    s.receiver_surface=SkSurfaces::RenderTarget(context,skgpu::Budgeted::kYes,working_info(int(s.width),int(s.height)));
    require(bool(s.receiver_surface),"Receiver lens prefix scratch allocation failed");
  }
}
LayerLensResolve::~LayerLensResolve()=default;
sk_sp<SkImage> LayerLensResolve::prefix_image() const{return state_->receiver_image;}
unsigned LayerLensResolve::width() const{return state_->width;}
unsigned LayerLensResolve::height() const{return state_->height;}
bool LayerLensResolve::complete() const{return state_->level==state_->plan.levels.size();}
std::shared_ptr<const solid::SolidFrameInput> LayerLensResolve::request(const solid::SolidFrameInput& source) const {
  require(!complete(),"Lens resolve has no pending level");auto& s=*state_;const auto& level=s.plan.levels[s.level];
  auto frame=std::make_shared<solid::SolidFrameInput>(source);
  frame->width=s.width;frame->height=s.height;
  frame->film={s.width/(level.scale*s.density),0,level.source.x/s.density,0,
      s.height/(level.scale*s.density),level.source.y/s.density};
  frame->material_field_lens=core::camera_view_lens(source.camera);
  auto& camera=frame->camera.lens;camera.lens_model=core::LensModelKind::brown_conrady;
  camera.distortion_k1=0;camera.distortion_k2=0;camera.distortion_k3=0;camera.distortion_p1=0;camera.distortion_p2=0;
  if(source.primary_region) {
    auto region=std::make_shared<solid::PrimaryRegionInput>(*source.primary_region);
    region->mapping=frame->film;region->width=frame->width;region->height=frame->height;
    if(region->prefix) {
      require(bool(s.receivers.prefix),"Receiver lens raw prefix snapshot is missing");
      if(s.receiver_level!=s.level) {
        s.receiver_texture=s.map_receiver(s.receivers.prefix,region->program->rendering_space);
        s.receiver_level=s.level;
      }
      region->prefix=s.receiver_texture;
    }
    frame->primary_region=std::move(region);
  }
  solid::bind_frame_identity(*frame);return frame;
}
void LayerLensResolve::accept(const sk_sp<SkImage>& image) {
  auto& s=*state_;require(!complete() && image && unsigned(image->width())==s.width && unsigned(image->height())==s.height,
      "Lens level image does not match its request");
  const auto& level=s.plan.levels[s.level];
  const core::Rect bounds{level.source.x,level.source.y,s.width/level.scale,s.height/level.scale};
  core::EvaluatedEffect effect;effect.type=core::EffectType::lens_distortion;effect.lens_distortion=s.adapter.settings;
  effect.lens_reference_bounds=s.adapter.reference;effect.lens_source_bounds=bounds;effect.lens_output_bounds=s.plan.output;
  const auto input_matrix=SkMatrix::Scale(float(1/level.scale),float(1/level.scale));
  const auto child=image->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kLinear),&input_matrix);
  const auto shader=detail::lens_distortion_shader(effect,bounds,bounds,1,s.quality,child);
  require(bool(shader),"Lens resolve shader unavailable");
  auto& canvas=*s.output->getCanvas();SkAutoCanvasRestore restore(&canvas,true);canvas.setMatrix(s.to_raw);
  if(!level.region.empty())canvas.clipPath(polygon(level.region),SkClipOp::kIntersect,false);
  for(std::size_t i=0;i<s.level;++i)canvas.clipPath(polygon(s.plan.levels[i].region),SkClipOp::kDifference,false);
  canvas.translate(float(bounds.x),float(bounds.y));SkPaint paint;paint.setShader(shader);paint.setBlendMode(SkBlendMode::kSrc);
  const auto& out=s.plan.output;
  canvas.drawRect(SkRect::MakeXYWH(float(out.x-bounds.x),float(out.y-bounds.y),float(out.width),float(out.height)),paint);
  ++s.level;
}
sk_sp<SkImage> LayerLensResolve::image() const {
  require(complete(),"Lens image requested before all levels completed");
  // The body may retain this image after the resolver is reset. Keep the charge
  // and source allocation alive through every deferred GPU read of the alias.
  struct Owner final {std::shared_ptr<core::ResourceBudget::Lease> lease;sk_sp<SkImage> image;};
  auto owner=std::make_unique<Owner>();owner->lease=state_->lease;owner->image=state_->output->makeImageSnapshot();
  GrBackendTexture texture;GrSurfaceOrigin origin{};
  require(owner->image && SkImages::GetBackendTextureFromImage(owner->image,&texture,true,&origin),"Lens snapshot texture unavailable");
  auto* context=GrAsDirectContext(state_->output->recordingContext());
  require(context,"Lens resolve requires a direct GPU context");
  auto result=SkImages::BorrowTextureFrom(context,texture,origin,kRGBA_F16_SkColorType,kPremul_SkAlphaType,nullptr,
      [](void* resource){delete static_cast<Owner*>(resource);},owner.release());
  require(bool(result),"Lens snapshot lifetime wrapper failed");return result;
}
}
