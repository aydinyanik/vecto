#pragma once
#include "image_io_internal.hpp"
#include "icc_profile.hpp"
#include "cmyk_codec.hpp"
#include "vecto/color/icc.hpp"
#include <OpenImageIO/imageio.h>
#include <algorithm>
#include <cmath>
#include <memory>

namespace vecto::image_io::detail {
// One format/color implementation shared by memory Draft and streamed Final.
class OutputScanlines final {
 public:
  OutputScanlines(OIIO::ImageOutput& writer, std::uint32_t width, std::uint32_t height,
      std::string extension, std::optional<color::Pixel> background, int quality, int png_level,
      ExrCompression exr_compression, float dwa_level, bool full_float, std::stop_token stop,
      core::OutputColorProfile profile = core::ColorProfile::srgb, int bit_depth = 8, bool values = false)
      : writer_(writer), width_(width), height_(height), exr_(extension=="exr"), values_(values), profile_(profile.built_in),
        custom_(profile.custom()),
        full_float_(full_float), sixteen_(extension=="tif" || (extension=="png" && bit_depth==16)),
        channels_(extension=="jpg"?3:4), background_(background),
        stop_(stop), row_(width), bytes_(std::size_t(width)*channels_) {
    if(!width || !height || width>16384 || height>16384 || quality<1 || quality>100 ||
        png_level<0 || png_level>9 || exr_compression_name(exr_compression)=="invalid" ||
        !std::isfinite(dwa_level) || dwa_level<1 || dwa_level>500 ||
        (bit_depth!=8 && bit_depth!=16) || (bit_depth==16 && extension!="png"))
      throw std::runtime_error("Invalid output dimensions or compression settings");
    if(values_ && (custom_ || profile_!=core::ColorProfile::srgb))
      throw std::runtime_error("Data channel files are written with no color transform and declare sRGB");
    if(background_) {
      for(auto value:*background_) if(!std::isfinite(value)) throw std::runtime_error("Export background must be finite");
      if((*background_)[3]!=1) throw std::runtime_error("Export background must be opaque");
    }
    writer_.threads(1);
    spec_=OIIO::ImageSpec(int(width),int(height),channels_,exr_ ?
        (full_float_?OIIO::TypeDesc::FLOAT:OIIO::TypeDesc::HALF) :
        sixteen_ ? OIIO::TypeDesc::UINT16 : OIIO::TypeDesc::UINT8);
    if(sixteen_) words_.resize(bytes_.size());
    spec_.alpha_channel=channels_==4?3:-1;
    spec_.attribute("Software","Vecto"); spec_.attribute("Orientation",1);
    if(exr_) {
      spec_.attribute("oiio:ColorSpace","lin_rec709_scene");
      spec_.attribute("compression",std::string(exr_compression_name(exr_compression)));
      if(exr_compression==ExrCompression::dwaa || exr_compression==ExrCompression::dwab)
        spec_.attribute("openexr:dwaCompressionLevel",dwa_level);
      const float chromaticities[]{.64F,.33F,.30F,.60F,.15F,.06F,.3127F,.3290F};
      spec_.attribute("chromaticities",OIIO::TypeDesc(OIIO::TypeDesc::FLOAT,8),chromaticities);
    } else if(custom_) {
      // Custom destination: one ICC adapter transform (bounded shared cache, compiled
      // on this worker); the resource's own bytes are embedded unchanged.
      if(profile.cmyk()) throw std::runtime_error(extension=="tif" ?
          "CMYK output profiles deliver through the CMYK TIFF writer" :
          kCmykRgbFormatError);
      const auto& resource=*profile.icc.resource;
      if(resource.bytes.empty())
        throw std::runtime_error("Custom output ICC profile is unresolved: the document has no ICC resource for sha256 "+
            resource.sha256.substr(0,12)+"; choose another output profile in Artboard Settings");
      const auto loaded=color::icc::load(resource.bytes);
      if(loaded->info.sha256!=resource.sha256)
        throw std::runtime_error("Custom output ICC profile resource is corrupt (content digest mismatch)");
      if(!loaded->info.rgb_destination)
        throw std::runtime_error("Custom output ICC profile is not a supported RGB destination: "+loaded->info.unsupported_reason);
      icc_=color::icc::shared_transform_cache().get({.source{},.destination{loaded},
          .intent=color::icc::RenderingIntent::relative_colorimetric,.black_point_compensation=false,.proof{}});
      spec_.attribute("oiio:ColorSpace","icc-embedded");
      spec_.attribute("ICCProfile",OIIO::TypeDesc(OIIO::TypeDesc::UINT8,int(resource.bytes.size())),resource.bytes.data());
      spec_.attribute("oiio:UnassociatedAlpha",1); spec_.attribute("Exif:ColorSpace",65535);
      if(extension=="png") spec_.attribute("png:compressionLevel",png_level);
      spec_.attribute("CompressionQuality",quality); spec_.attribute("jpeg:subsampling","4:4:4");
    } else if(profile_!=core::ColorProfile::srgb) {
      // Wide-gamut delivery embeds a matching generated ICC profile; a non-sRGB
      // color-space name keeps OIIO from also writing contradictory sRGB/cICP tags.
      const auto icc=detail::built_in_icc_profile(profile_);
      spec_.attribute("oiio:ColorSpace","icc-embedded");
      spec_.attribute("ICCProfile",OIIO::TypeDesc(OIIO::TypeDesc::UINT8,int(icc.size())),icc.data());
      spec_.attribute("oiio:UnassociatedAlpha",1); spec_.attribute("Exif:ColorSpace",65535); // EXIF "uncalibrated"
      if(extension=="png") spec_.attribute("png:compressionLevel",png_level);
      spec_.attribute("CompressionQuality",quality); spec_.attribute("jpeg:subsampling","4:4:4");
    } else {
      spec_.attribute("oiio:ColorSpace","srgb_rec709_scene");
      spec_.attribute("oiio:UnassociatedAlpha",1); spec_.attribute("Exif:ColorSpace",1);
      if(extension=="png") spec_.attribute("png:compressionLevel",png_level);
      spec_.attribute("CompressionQuality",quality); spec_.attribute("jpeg:subsampling","4:4:4");
      conversion_=std::make_unique<color::Processor>(color::Direction::working_to_srgb);
    }
    if(extension=="tif") {
      // TIFF has no sRGB declaration, so every profile, sRGB included, is embedded.
      // Straight alpha is written as an unassociated ExtraSample; deflate is lossless.
      if(!custom_ && profile_==core::ColorProfile::srgb) {
        const auto icc=detail::built_in_icc_profile(profile_);
        spec_.attribute("ICCProfile",OIIO::TypeDesc(OIIO::TypeDesc::UINT8,int(icc.size())),icc.data());
      }
      spec_.attribute("compression","zip");
    }
  }
  // A memory IOProxy is attached only here: OIIO treats a writer with an open
  // write proxy as opened, and its destructor then finalizes the codec state
  // (libjpeg crashes on the never-initialized compressor), so writers are created
  // without a proxy and any pre-open validation failure destroys them safely.
  void open(const std::string& filename, OIIO::Filesystem::IOProxy* proxy = nullptr) {
    cancelled(stop_);
    if(proxy && !writer_.set_ioproxy(proxy)) fail("open");
    if(!writer_.open(filename,spec_)) fail("open");
  }
  void set_resolution(double ppi) {
    if(!std::isfinite(ppi) || ppi<=0) throw std::runtime_error("Invalid output print resolution");
    spec_.attribute("XResolution",static_cast<float>(ppi));
    spec_.attribute("YResolution",static_cast<float>(ppi));
    spec_.attribute("ResolutionUnit","in");
    spec_.attribute("PixelAspectRatio",1.0F);
  }
  void set_description(const std::string& value) {
    if(!value.empty()) spec_.attribute("ImageDescription",value);
  }
  void write(std::uint32_t first, std::span<const color::Pixel> pixels) {
    if(first!=next_ || pixels.empty() || pixels.size()%width_ || pixels.size()/width_>height_-next_)
      throw std::runtime_error("Output producer must supply consecutive complete scanlines");
    for(std::size_t offset=0;offset<pixels.size();offset+=width_) {
      cancelled(stop_);
      std::copy_n(pixels.begin()+offset,width_,row_.begin());
      for(auto& pixel:row_) {
        for(auto value:pixel) if(!std::isfinite(value) || (exr_ && !full_float_ && std::abs(value)>65504))
          throw std::runtime_error("Export sample is nonfinite or exceeds selected precision");
        if(pixel[3]<0 || pixel[3]>1) throw std::runtime_error("Export alpha must be in [0,1]");
        // Zero-alpha light survives premultiplied EXR and flattening; straight files cannot hold it.
        if(pixel[3]==0 && !exr_ && !background_) pixel={};
        if(!exr_ && background_) {
          const auto alpha=pixel[3];
          for(int c=0;c<3;++c) pixel[c]+=(*background_)[c]*(1-alpha);
          pixel[3]=1;
        }
        if(channels_==3 && pixel[3]<1 && !background_)
          throw std::runtime_error("JPEG requires an explicit background for translucent images");
      }
      if(exr_) {
        if(!writer_.write_scanline(int(next_),0,OIIO::TypeDesc::FLOAT,row_.data())) fail("write");
      } else if(values_) {
        // Data channel files: the stored numbers, straight, with no color transform.
        for(std::size_t x=0;x<width_;++x) {
          const auto alpha=row_[x][3];
          for(int c=0;c<channels_;++c) store(x*channels_+c,c==3?alpha:(alpha>0?row_[x][c]/alpha:0));
        }
        write_samples();
      } else if(icc_) {
        // Straight RGB through the ICC adapter; clipping in destination encoding.
        for(auto& pixel:row_) for(int c=0;c<3;++c) pixel[c]=pixel[3]>0?pixel[c]/pixel[3]:0;
        icc_->apply(row_);
        for(std::size_t x=0;x<width_;++x) for(int c=0;c<channels_;++c) store(x*channels_+c,row_[x][c]);
        write_samples();
      } else if(!conversion_) {
        // Destination clipping happens only here, at the declared output boundary.
        const auto space=core::profile_color_space(profile_,false);
        for(std::size_t x=0;x<width_;++x) {
          const auto alpha=row_[x][3];
          const auto straight=[&](int c){ return alpha>0?double(row_[x][c])/alpha:0.0; };
          const auto c=core::color_in_space({straight(0),straight(1),straight(2),1,core::ColorSpace::linear_srgb},space);
          const double values[]{c.red,c.green,c.blue,alpha};
          for(int k=0;k<channels_;++k) store(x*channels_+k,values[k]);
        }
        write_samples();
      } else {
        conversion_->apply(row_,true);
        for(std::size_t x=0;x<width_;++x) for(int c=0;c<channels_;++c) {
          const auto alpha=row_[x][3];
          const float value=c==3?alpha:(alpha>0?row_[x][c]/alpha:0);
          store(x*channels_+c,value);
        }
        write_samples();
      }
      ++next_;
    }
  }
  void close() {
    if(next_!=height_) throw std::runtime_error("Output producer did not supply the full frame");
    if(!writer_.close() || writer_.has_error()) fail("close");
    cancelled(stop_);
  }
 private:
  void store(std::size_t index,double value) {
    value=std::clamp(value,0.,1.);
    if(sixteen_) words_[index]=std::uint16_t(std::lround(value*65535));
    else bytes_[index]=std::uint8_t(std::lround(value*255));
  }
  void write_samples() {
    const bool written=sixteen_ ? writer_.write_scanline(int(next_),0,OIIO::TypeDesc::UINT16,words_.data()) :
        writer_.write_scanline(int(next_),0,OIIO::TypeDesc::UINT8,bytes_.data());
    if(!written) fail("write");
  }
  [[noreturn]] void fail(const char* operation) {
    throw std::runtime_error(std::string("Image export ")+operation+" failed: "+writer_.geterror());
  }
  OIIO::ImageOutput& writer_;
  std::uint32_t width_, height_, next_{};
  bool exr_;
  bool values_;
  core::ColorProfile profile_;
  bool custom_;
  bool full_float_;
  bool sixteen_; // 16-bit PNG or TIFF samples.
  int channels_;
  std::optional<color::Pixel> background_;
  std::stop_token stop_;
  OIIO::ImageSpec spec_;
  std::unique_ptr<color::Processor> conversion_;
  std::shared_ptr<const color::icc::Transform> icc_;
  std::vector<color::Pixel> row_;
  std::vector<std::uint8_t> bytes_;
  std::vector<std::uint16_t> words_;
};
} // namespace vecto::image_io::detail
