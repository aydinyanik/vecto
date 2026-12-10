#include "skottie_preview.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "modules/skottie/include/Skottie.h"
#include "modules/skresources/include/SkResources.h"
#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"
#include "vecto/image_io/image_io.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace vecto::renderer {
namespace {
class Log final : public skottie::Logger {
 public:
  std::string error;
  void log(Level,const char message[],const char*) override {
    if(error.empty())error=std::string(message).substr(0,2048);
  }
};
std::vector<std::uint8_t> base64(std::string_view text) {
  std::vector<std::uint8_t> bytes;unsigned value{},bits{};
  for(const char c:text) {
    if(c=='=')break;
    const auto* found=std::strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/",c);
    if(!c || !found)throw std::runtime_error("Invalid base64 image data");
    value=(value<<6)|unsigned(found-"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/");bits+=6;
    if(bits>=8) {bits-=8;bytes.push_back(std::uint8_t(value>>bits));}
  }
  return bytes;
}
class StaticImage final : public skresources::ImageAsset {
 public:
  explicit StaticImage(sk_sp<SkImage> value):image_(std::move(value)) {}
  bool isMultiFrame() override {return false;}
  FrameData getFrameData(float) override {return {image_,SkSamplingOptions(SkFilterMode::kLinear),SkMatrix::I(),SizeFit::kFill};}
 private:
  sk_sp<SkImage> image_;
};
// Decodes PNG assets through the shared image codec. Skottie draws in the
// player's sRGB-encoded space, so pixels stay untagged sRGB-encoded premultiplied.
class Images final : public skresources::ResourceProvider {
 public:
  explicit Images(const SkottieAnimation::Sidecars& sidecars):sidecars_(sidecars) {}
  mutable std::string error;
  sk_sp<skresources::ImageAsset> loadImageAsset(const char path[],const char name[],const char[]) const override {
    try {
      const std::string_view file(name),prefix("data:image/png;base64,");
      std::vector<std::uint8_t> owned;std::span<const std::uint8_t> bytes;
      if(file.starts_with(prefix)) {owned=base64(file.substr(prefix.size()));bytes=owned;}
      else if(sidecars_)bytes=sidecars_(std::string(path)+std::string(file));
      if(bytes.empty())throw std::runtime_error("Missing image asset "+std::string(path)+std::string(file));
      const auto decoded=image_io::decode(bytes,image_io::InputSpace::automatic,{},{},"lottie-asset.png");
      const auto w=decoded.metadata.width,h=decoded.metadata.height;
      if(decoded.pixels.size()!=std::size_t(w)*h)throw std::runtime_error("Unresolved image asset color profile");
      std::vector<std::array<float,4>> encoded(decoded.pixels.size());
      const auto srgb=[](double v){v=std::clamp(v,0.,1.);return float(v<=.0031308?12.92*v:1.055*std::pow(v,1/2.4)-.055);};
      for(std::size_t i=0;i<encoded.size();++i) {
        const auto& p=decoded.pixels[i];const double a=p[3];
        encoded[i]=a>0?std::array<float,4>{float(srgb(p[0]/a)*a),float(srgb(p[1]/a)*a),float(srgb(p[2]/a)*a),float(a)}:std::array<float,4>{};
      }
      const auto info=SkImageInfo::Make(int(w),int(h),kRGBA_F32_SkColorType,kPremul_SkAlphaType);
      auto image=SkImages::RasterFromPixmapCopy(SkPixmap(info,encoded.data(),w*sizeof(encoded[0])));
      if(!image)throw std::runtime_error("Image asset upload failed");
      return sk_make_sp<StaticImage>(std::move(image));
    } catch(const std::exception& failure) {
      if(error.empty())error=failure.what();
      return nullptr;
    }
  }
 private:
  const SkottieAnimation::Sidecars& sidecars_;
};
}
struct SkottieAnimation::Impl {sk_sp<skottie::Animation> animation;Timing timing;};
struct SkottieAnimation::Frame final : CanvasPreview {
  std::shared_ptr<SkottieAnimation> owner;
  double time{};bool fit{};TransparencyBackground background{};
  void draw(SkCanvas& canvas,std::uint32_t width,std::uint32_t height,double device_scale) const override {
    auto& animation=*owner->impl_->animation;
    const auto size=animation.size();
    const auto scale=fit?std::min(double(width)/size.width(),double(height)/size.height()):device_scale;
    const auto bounds=SkRect::MakeXYWH(float((width-size.width()*scale)/2),float((height-size.height()*scale)/2),
        float(size.width()*scale),float(size.height()*scale));
    canvas.clear(SkColor4f{.0144f,.0152f,.0137f,1});
    CanvasOverlay decoration;decoration.transparency_background=background;
    const auto* canvas_overlay=&decoration;const core::CanvasProjection* output_projection=nullptr;
    const SkPoint document_origin{0,0};  // the preview's checker stays window-anchored
    #include "skia_transparency_background.inc"
    // Lottie composites in sRGB. Vecto's untagged working surface is linear:
    // convert the completed player layer once, before the shared OCIO display pass.
    SkPaint to_working;to_working.setColorFilter(SkColorFilters::SRGBToLinearGamma());
    canvas.saveLayer(&bounds,&to_working);
    using clock=std::chrono::steady_clock;const auto begin=clock::now();
    animation.seekFrame(time);const auto sought=clock::now();
    animation.render(&canvas,&bounds);const auto rendered=clock::now();canvas.restore();
    auto& timing=owner->impl_->timing;++timing.frames;
    timing.last_seek_ms=std::chrono::duration<double,std::milli>(sought-begin).count();
    timing.last_render_ms=std::chrono::duration<double,std::milli>(rendered-sought).count();
    timing.max_seek_ms=std::max(timing.max_seek_ms,timing.last_seek_ms);
    timing.max_render_ms=std::max(timing.max_render_ms,timing.last_render_ms);
  }
};
SkottieAnimation::SkottieAnimation():impl_(std::make_unique<Impl>()) {}
SkottieAnimation::~SkottieAnimation()=default;
std::shared_ptr<SkottieAnimation> SkottieAnimation::load(std::string_view json,const Sidecars& sidecars) {
  if(json.empty() || json.size()>64*1024*1024)throw std::runtime_error("Skottie requires a nonempty candidate within the 64 MiB JSON budget.");
  auto result=std::shared_ptr<SkottieAnimation>(new SkottieAnimation);
  auto log=sk_make_sp<Log>();
  auto images=sk_make_sp<Images>(sidecars);
  result->impl_->animation=skottie::Animation::Builder().setLogger(log).setResourceProvider(images).make(json.data(),json.size());
  if(!images->error.empty())throw std::runtime_error("Skottie image asset failed: "+images->error);
  if(!log->error.empty() || !result->impl_->animation)
    throw std::runtime_error("Skottie load failed: "+(log->error.empty()?std::string("invalid animation"):log->error));
  return result;
}
std::shared_ptr<const CanvasPreview> SkottieAnimation::frame(double time,bool fit,TransparencyBackground background) {
  auto frame=std::make_shared<Frame>();frame->owner=shared_from_this();frame->time=time;frame->fit=fit;frame->background=background;
  return frame;
}
SkottieAnimation::Timing SkottieAnimation::timing() const {return impl_->timing;}
} // namespace vecto::renderer
