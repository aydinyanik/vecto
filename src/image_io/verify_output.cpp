#include "stream_output_internal.hpp"
#include "icc_profile.hpp"
#include "vecto/color/icc.hpp"
#include <OpenImageIO/imageio.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>

namespace vecto::image_io {
namespace {
void validate_png_tag(const std::filesystem::path& file,std::uint64_t size,bool expect_srgb,int bit_depth) {
  std::ifstream input(file,std::ios::binary);
  std::array<unsigned char,8> header{};
  input.read(reinterpret_cast<char*>(header.data()),header.size());
  if(!input || std::memcmp(header.data(),"\211PNG\r\n\032\n",8)) throw std::runtime_error("Invalid output PNG signature");
  bool rgba{},srgb{},iccp{},cicp{};
  for(std::uint64_t offset=8;offset+12<=size;) {
    input.read(reinterpret_cast<char*>(header.data()),header.size());
    if(!input) break;
    const auto count=(std::uint32_t(header[0])<<24)|(std::uint32_t(header[1])<<16)|(std::uint32_t(header[2])<<8)|header[3];
    if(count>size-offset-12) throw std::runtime_error("Invalid output PNG chunk length");
    if(offset==8 && !std::memcmp(header.data()+4,"IHDR",4) && count==13) {
      std::array<unsigned char,13> ihdr{}; input.read(reinterpret_cast<char*>(ihdr.data()),ihdr.size());
      rgba=input && ihdr[8]==bit_depth && ihdr[9]==6 && ihdr[12]==0;
    }
    if(!std::memcmp(header.data()+4,"sRGB",4) && count==1) srgb=true;
    if(!std::memcmp(header.data()+4,"iCCP",4)) iccp=true;
    if(!std::memcmp(header.data()+4,"cICP",4)) cicp=true;
    offset+=count+12; input.seekg(static_cast<std::streamoff>(offset));
    if(!std::memcmp(header.data()+4,"IDAT",4)) break; // Required tag precedes image data.
  }
  if(!rgba || (expect_srgb ? !srgb : srgb || cicp || !iccp))
    throw std::runtime_error("Encoded PNG did not retain noninterlaced RGBA at its bit depth and its declared profile metadata");
}
// ICC-005 CMYK TIFF: raw separated CMYK ink (no alpha) at the requested depth,
// uncompressed, embedding the requested CMYK identity. The bounded preview reads the
// ink back through the same CMYK input route as placed images.
DecodedImage verify_cmyk_tiff(const std::filesystem::path& file,std::uint32_t width,
    std::uint32_t height,const FileOutputOptions& options,std::stop_token stop) {
  if(options.format!=FileOutputFormat::tiff || !options.profile.custom() ||
      (options.bit_depth!=8 && options.bit_depth!=16))
    throw std::runtime_error("Invalid CMYK TIFF verification request");
  auto reader=OIIO::ImageInput::create("tif");
  if(!reader) throw std::runtime_error("Output verification codec is unavailable");
  reader->threads(1);
  OIIO::ImageSpec config,spec;
  config.attribute("oiio:Threads",1); config.attribute("oiio:RawColor",1);
  if(!reader->open(detail::output_filename(file),spec,config))
    throw std::runtime_error("Output verification open failed: "+reader->geterror());
  const auto precision=options.bit_depth==16?OIIO::TypeDesc::UINT16:OIIO::TypeDesc::UINT8;
  // Four separated channels with InkSet CMYK carry no alpha (OIIO still guesses
  // channel 3 without ExtraSamples; a fifth ink or alpha reports "color separated").
  if(spec.width!=int(width) || spec.height!=int(height) || spec.nchannels!=4 ||
      spec.deep || spec.depth!=1 || spec.tile_width || spec.x || spec.y || spec.format!=precision ||
      spec.get_int_attribute("Orientation",1)!=1 || spec.get_string_attribute("tiff:ColorSpace")!="CMYK" ||
      spec.get_string_attribute("compression")!="none")
    throw std::runtime_error("Encoded CMYK TIFF dimensions, ink channels, precision or compression do not match request");
  for(const auto& format:spec.channelformats) if(format!=precision)
    throw std::runtime_error("Encoded output has unexpected per-channel precision");
  const auto* icc=spec.find_attribute("ICCProfile");
  const auto loaded=icc?color::icc::load({static_cast<const std::uint8_t*>(icc->data()),
      static_cast<const std::uint8_t*>(icc->data())+icc->type().size()}):nullptr;
  if(!loaded || loaded->info.sha256!=options.profile.icc->sha256 || !loaded->info.cmyk_source)
    throw std::runtime_error("Encoded CMYK TIFF did not embed its requested CMYK ICC profile");
  const auto transform=color::icc::shared_transform_cache().get({.source{loaded}, .destination{}, .proof{}});
  const double ratio=std::min({1.,512./width,320./height});
  DecodedImage preview;
  auto& m=preview.metadata;
  m.source_width=width; m.source_height=height;
  m.width=std::max(1U,std::uint32_t(width*ratio)); m.height=std::max(1U,std::uint32_t(height*ratio));
  m.channels=4; m.format=reader->format_name(); m.interpretation=Interpretation::tagged_cmyk;
  preview.pixels.resize(std::size_t(m.width)*m.height);
  std::vector<float> row(std::size_t(width)*4),ink(std::size_t(m.width)*4);
  std::uint32_t py{};
  for(std::uint32_t y=0;y<height;++y) {
    detail::cancelled(stop);
    if(!reader->read_scanlines(0,0,int(y),int(y+1),0,0,4,OIIO::TypeDesc::FLOAT,row.data()))
      throw std::runtime_error("Output verification decode failed: "+reader->geterror());
    for(const float value:row) if(!std::isfinite(value) || value<0 || value>1)
      throw std::runtime_error("Output verification found invalid ink samples");
    if(py>=m.height || y!=std::uint64_t(py)*height/m.height) continue;
    for(std::uint32_t px=0;px<m.width;++px)
      std::copy_n(row.begin()+std::ptrdiff_t(std::size_t(std::uint64_t(px)*width/m.width)*4),4,ink.begin()+std::ptrdiff_t(px)*4);
    const auto sampled=preview.pixels.begin()+std::ptrdiff_t(std::size_t(py++)*m.width);
    std::fill_n(sampled,m.width,color::Pixel{0,0,0,1});
    transform->cmyk_to_rgb(ink,{&*sampled,m.width});
  }
  if(py!=m.height || !reader->close()) throw std::runtime_error("Output verification did not complete");
  detail::cancelled(stop);
  return preview;
}
}
DecodedImage verify_output_file(const std::filesystem::path& file,std::uint32_t width,
    std::uint32_t height,FileOutputOptions options,std::stop_token stop) {
  detail::cancelled(stop); detail::validate_stream_size(width,height);
  // This function is linked into and invoked by the dedicated helper only.
  detail::initialize_codec_runtime(512);
  const auto size=std::filesystem::file_size(file);
  if(!size || size>1024ULL*1024*1024) throw std::runtime_error("Invalid encoded output file size");
  if(options.cmyk) return verify_cmyk_tiff(file,width,height,options,stop);
  const bool exr=options.format==FileOutputFormat::exr;
  const bool jpeg=options.format==FileOutputFormat::jpeg;
  const bool srgb_output=exr || options.profile==core::ColorProfile::srgb;
  const bool png=options.format==FileOutputFormat::png;
  const bool tiff=options.format==FileOutputFormat::tiff;
  if(png && options.bit_depth!=8 && options.bit_depth!=16) throw std::runtime_error("Invalid PNG verification bit depth");
  if(png) validate_png_tag(file,size,srgb_output,options.bit_depth);
  auto reader=OIIO::ImageInput::create(detail::output_extension(options.format));
  if(!reader) throw std::runtime_error("Output verification codec is unavailable");
  reader->threads(1);
  OIIO::ImageSpec config,spec;
  config.attribute("oiio:Threads",1);
  if(!exr) config.attribute("oiio:UnassociatedAlpha",1);
  if(!reader->open(detail::output_filename(file),spec,config))
    throw std::runtime_error("Output verification open failed: "+reader->geterror());
  const int channels=jpeg?3:4;
  const auto precision=exr?(options.full_float?OIIO::TypeDesc::FLOAT:OIIO::TypeDesc::HALF):
      tiff || (png && options.bit_depth==16)?OIIO::TypeDesc::UINT16:OIIO::TypeDesc::UINT8;
  if(spec.width!=int(width) || spec.height!=int(height) || spec.nchannels!=channels || spec.deep || spec.depth!=1 ||
      spec.tile_width || spec.x || spec.y || spec.full_x || spec.full_y || spec.full_width!=int(width) || spec.full_height!=int(height) ||
      spec.alpha_channel!=(jpeg?-1:3) || spec.format!=precision || spec.get_int_attribute("Orientation",1)!=1)
    throw std::runtime_error("Encoded output dimensions, channels, precision or windows do not match request");
  for(const auto& format:spec.channelformats) if(format!=precision)
    throw std::runtime_error("Encoded output has unexpected per-channel precision");
  if(jpeg && srgb_output && spec.get_int_attribute("Exif:ColorSpace",-1)!=1)
    throw std::runtime_error("Encoded JPEG did not retain EXIF sRGB");
  if(tiff && (spec.get_int_attribute("oiio:UnassociatedAlpha",0)!=1 || spec.get_string_attribute("compression")!="zip"))
    throw std::runtime_error("Encoded TIFF did not retain unassociated alpha and lossless deflate compression");
  std::shared_ptr<const color::icc::Transform> custom;
  if(!srgb_output || tiff) { // TIFF embeds every profile, sRGB included.
    const auto* icc=spec.find_attribute("ICCProfile");
    const std::span<const std::uint8_t> embedded{icc?static_cast<const std::uint8_t*>(icc->data()):nullptr,icc?icc->type().size():0};
    if(options.profile.custom()) {
      // A custom destination is accepted by content identity only, then read
      // back through the same qualified ICC input route as placed images.
      const auto loaded=embedded.empty()?nullptr:color::icc::load({embedded.begin(),embedded.end()});
      if(!loaded || loaded->info.sha256!=options.profile.icc->sha256 || !loaded->info.rgb_source)
        throw std::runtime_error("Encoded output did not embed its requested custom ICC profile");
      custom=color::icc::shared_transform_cache().get({.source{loaded}, .destination{}, .proof{}});
    } else if(embedded.empty() || detail::identify_icc_profile(embedded)!=options.profile.built_in)
      throw std::runtime_error("Encoded output did not embed its requested ICC profile");
  }
  if(exr) {
    const auto* chroma=spec.find_attribute("chromaticities");
    const std::array<float,8> expected{.64F,.33F,.30F,.60F,.15F,.06F,.3127F,.3290F};
    const auto stored=spec.get_string_attribute("compression");
    std::string compression(stored.data(),stored.size());
    if(const auto separator=compression.find(':');separator!=std::string::npos) compression.resize(separator);
    if(!chroma || chroma->type().basetype!=OIIO::TypeDesc::FLOAT || chroma->type().size()!=sizeof(expected) ||
        compression!=exr_compression_name(options.exr_compression))
      throw std::runtime_error("Encoded EXR did not retain requested compression/linear-sRGB metadata");
    std::array<float,8> actual{}; std::memcpy(actual.data(),chroma->data(),sizeof(actual));
    for(std::size_t i=0;i<actual.size();++i) if(!std::isfinite(actual[i]) || std::abs(actual[i]-expected[i])>1e-6F)
      throw std::runtime_error("Encoded EXR primaries do not match linear sRGB");
  }
  const double ratio=std::min({1.,512./width,320./height});
  DecodedImage preview;
  auto& m=preview.metadata;
  m.source_width=width; m.source_height=height;
  m.width=std::max(1U,std::uint32_t(width*ratio)); m.height=std::max(1U,std::uint32_t(height*ratio));
  m.channels=channels; m.format=reader->format_name();
  m.interpretation=exr?Interpretation::assigned_linear_srgb:custom?Interpretation::tagged_icc:
      options.profile==core::ColorProfile::adobe_rgb?Interpretation::tagged_adobe_rgb:
      options.profile==core::ColorProfile::display_p3?Interpretation::tagged_display_p3:Interpretation::tagged_srgb;
  preview.pixels.resize(std::size_t(m.width)*m.height);
  std::vector<float> row(std::size_t(width)*channels);
  std::vector<color::Pixel> sampled(m.width);
  color::Processor conversion(color::Direction::srgb_to_working);
  const bool associated=!jpeg && spec.get_int_attribute("oiio:UnassociatedAlpha",0)!=1;
  std::uint32_t py{};
  for(std::uint32_t y=0;y<height;++y) {
    detail::cancelled(stop);
    if(!reader->read_scanlines(0,0,int(y),int(y+1),0,0,channels,OIIO::TypeDesc::FLOAT,row.data()))
      throw std::runtime_error("Output verification decode failed: "+reader->geterror());
    for(std::uint32_t x=0;x<width;++x) {
      for(int c=0;c<channels;++c) if(!std::isfinite(row[std::size_t(x)*channels+c]))
        throw std::runtime_error("Encoded output contains nonfinite pixels");
      if(!jpeg && (row[std::size_t(x)*channels+3]<0 || row[std::size_t(x)*channels+3]>1))
        throw std::runtime_error("Encoded output contains invalid alpha");
    }
    if(py>=m.height || y!=std::uint64_t(py)*height/m.height) continue;
    for(std::uint32_t px=0;px<m.width;++px) {
      const auto i=std::size_t(std::uint64_t(px)*width/m.width)*channels;
      sampled[px]={row[i],row[i+1],row[i+2],jpeg?1.F:row[i+3]};
      if(!exr && associated) for(int c=0;c<3;++c)
        sampled[px][c]=sampled[px][3]>0?sampled[px][c]/sampled[px][3]:0;
    }
    if(custom) custom->apply(sampled);
    else if(!srgb_output) {
      const auto space=core::profile_color_space(options.profile.built_in,false);
      for(auto& pixel:sampled) {
        const auto c=core::color_in_space({pixel[0],pixel[1],pixel[2],1,space},core::ColorSpace::linear_srgb);
        pixel={float(c.red),float(c.green),float(c.blue),pixel[3]};
      }
    } else if(!exr) conversion.apply(sampled);
    for(auto& pixel:sampled) {
      if(!exr || !associated) for(int c=0;c<3;++c) pixel[c]*=pixel[3];
      if(pixel[3]==0 && !(exr && associated)) pixel={};  // EXR keeps zero-alpha light.
    }
    std::copy(sampled.begin(),sampled.end(),preview.pixels.begin()+std::size_t(py++)*m.width);
  }
  if(py!=m.height || !reader->close()) throw std::runtime_error("Output verification did not complete");
  detail::cancelled(stop);
  return preview;
}
} // namespace vecto::image_io
