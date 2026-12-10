#include "skia_color_analysis.hpp"
#include "vecto/core/hsv_curves.hpp"
#include "vecto/core/paint_layer.hpp"
#include "skia_scene_draw.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace vecto::renderer {
namespace {
const sk_sp<SkRuntimeEffect>& program() {
  static const auto effect=SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader source;
    uniform float2 extent,grid,pickPosition,pickDx,pickDy;
    uniform float picking;
    half4 main(float2 p) {
      if (p.y<grid.y) return source.eval((floor(p)+.5)*extent/grid);
      if (p.x>1 || picking==0) return half4(0);
      float4 sum=float4(0);
      for (int y=0;y<9;++y) for (int x=0;x<9;++x) {
        float2 at=pickPosition+pickDx*(float(x)/4-1)+pickDy*(float(y)/4-1);
        if (all(greaterThanEqual(at,float2(0))) && all(lessThan(at,extent))) sum+=float4(source.eval(at));
      }
      return half4(sum/81);
    }
  )")).effect;
  return effect;
}
double encode(double x) {const double a=std::abs(x);return std::copysign(a<=.0031308?12.92*a:1.055*std::pow(a,1/2.4)-.055,x);}
struct Readback {application::HistogramWork work;int nx{},ny{};std::uint64_t pixels{};};
void complete(void* opaque,std::unique_ptr<const SkImage::AsyncReadResult> pixels) {
  std::unique_ptr<Readback> read(static_cast<Readback*>(opaque));
  std::shared_ptr<application::HistogramResult> result;
  if (pixels && pixels->count()==1) {
    result=std::make_shared<application::HistogramResult>();
    result->request=read->work.request;result->input_generation=read->work.input_generation;
    result->samples=std::uint64_t(read->nx)*read->ny;result->raster_pixels=read->pixels;result->approximate=result->samples<read->pixels;
    auto color=std::make_shared<application::ColorAnalysisResult>();
    const auto pixel=[&](int x,int y) {
      std::array<std::uint16_t,4> packed;
      const auto* row=static_cast<const char*>(pixels->data(0))+std::size_t(y)*pixels->rowBytes(0);
      std::memcpy(packed.data(),row+std::size_t(x)*sizeof(packed),sizeof(packed));
      std::array<double,4> p{};for (std::size_t c=0;c<4;++c) p[c]=core::paint_half_to_float(packed[c]);
      if (p[3]>1e-8) for (std::size_t c=0;c<3;++c) p[c]/=p[3];
      return p;
    };
    for (int y=0;y<read->ny;++y) for (int x=0;x<read->nx;++x) {
      const auto p=pixel(x,y);if (p[3]<=0 || !std::ranges::all_of(p,[](double v) {return std::isfinite(v);})) continue;
      const double weight=read->work.request.coverage_weighted?std::clamp(p[3],0.0,1.0):1;
      const std::array<double,3> rgb{encode(p[0]),encode(p[1]),encode(p[2])};const auto hsv=core::rgb_hsv(rgb);
      const double luma=.2126*p[0]+.7152*p[1]+.0722*p[2];
      for (std::size_t c=0;c<4;++c) {
        const double v=c==3?p[3]:read->work.request.domain==application::HistogramDomain::linear_srgb?p[c]:rgb[c];
        if (v<0) result->below[c]+=weight;else if(v>1) result->above[c]+=weight;
        else {result->bins[c][std::min(255u,unsigned(v*256))]+=weight;result->weight[c]+=weight;}
      }
      const std::array<double,3> components{hsv[0],hsv[1],luma};
      for (std::size_t c=0;c<3;++c) color->distribution[c][std::min(255u,unsigned(std::clamp(components[c],0.0,1.0)*256))]+=weight;
      // Encoded Rec.709 Y' waveform and Cb/Cr vectorscope; grid is explicitly SDR.
      const double yp=.2126*rgb[0]+.7152*rgb[1]+.0722*rgb[2];
      const auto bin=[](double v) {return std::clamp(int(v*64),0,63);};
      color->waveform[bin(yp)*64+std::min(63,x*64/read->nx)]+=float(weight);
      color->vectorscope[bin((rgb[2]-yp)/1.8556+.5)*64+bin((rgb[0]-yp)/1.5748+.5)]+=float(weight);
    }
    if (read->work.request.pick) {const auto p=pixel(0,read->ny);if (p[3]>1e-8) color->sample=p;}
    result->color=std::move(color);
  }
  application::HistogramService::instance().complete(read->work,std::move(result));
}
}
void reduce_color_analysis(SkCanvas& canvas,const sk_sp<SkImage>& image,const application::HistogramWork& work,
    core::Rect bounds,double scale,const core::AffineTransform& world,SceneDrawMetrics& metrics) {
  const auto fail=[&] {application::HistogramService::instance().complete(work,{});};
  if (!image || !program()) {fail();return;}
  const auto side=std::max(1,int(std::sqrt(work.request.sample_budget)));
  const int nx=std::min(image->width(),side),ny=std::min(image->height(),side);
  auto surface=canvas.makeSurface(SkImageInfo::Make(nx,ny+1,kRGBA_F16_SkColorType,kPremul_SkAlphaType));
  if (!surface) {fail();return;}
  SkRuntimeShaderBuilder builder(program());
  builder.child("source")=image->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions{});
  builder.uniform("extent")=SkV2{float(image->width()),float(image->height())};builder.uniform("grid")=SkV2{float(nx),float(ny)};
  builder.uniform("picking")=work.request.pick?1.f:0.f;
  SkV2 position{},dx{},dy{};
  if (work.request.pick) {
    const auto inverse=core::inverse(world);if (!inverse) {fail();return;}
    const auto& pick=*work.request.pick;const auto p=core::transform_point(*inverse,pick.world);
    position={float((p.x-bounds.x)*scale),float((p.y-bounds.y)*scale)};
    dx={float(inverse->a*pick.radius*scale),float(inverse->b*pick.radius*scale)};
    dy={float(inverse->c*pick.radius*scale),float(inverse->d*pick.radius*scale)};
  }
  builder.uniform("pickPosition")=position;builder.uniform("pickDx")=dx;builder.uniform("pickDy")=dy;
  SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);paint.setShader(builder.makeShader());surface->getCanvas()->drawPaint(paint);
  auto* context=GrAsDirectContext(surface->recordingContext());if (!context || context->abandoned()) {fail();return;}
  // Optional monitoring only: <=33 KiB, admitted/throttled by HistogramService.
  // Reduction and picking never read the full image or block effect evaluation.
  ++metrics.gpu_readbacks;
  surface->asyncRescaleAndReadPixels(surface->imageInfo(),SkIRect::MakeWH(nx,ny+1),SkSurface::RescaleGamma::kSrc,
      SkSurface::RescaleMode::kNearest,complete,new Readback{work,nx,ny,std::uint64_t(image->width())*image->height()});
}
} // namespace vecto::renderer
