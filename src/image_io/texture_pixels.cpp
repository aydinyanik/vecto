#include "vecto/image_io/texture_pixels.hpp"
#include "image_io_internal.hpp"
#include <OpenImageIO/filesystem.h>
#include <OpenImageIO/imageio.h>
#include <algorithm>
#include <cstring>
namespace vecto::image_io {
namespace {
class TextureReader final {
 public:
  OIIO::Filesystem::IOMemReader memory;
  std::unique_ptr<OIIO::ImageInput> reader;
  OIIO::ImageSpec spec;
  TextureInfo size;
  TextureReader(std::span<const std::uint8_t> bytes,Limits limits,std::stop_token stop)
      :memory(bytes.data(),bytes.size()) {
    detail::cancelled(stop); detail::initialize_codec_runtime();
    if (bytes.empty() || bytes.size()>limits.source_bytes) throw std::runtime_error("Texture source exceeds limit");
    std::string extension;
    if (bytes.size()>=8 && std::memcmp(bytes.data(),"\211PNG\r\n\032\n",8)==0) extension="png";
    else if (bytes.size()>=3 && bytes[0]==255 && bytes[1]==216 && bytes[2]==255) extension="jpg";
    else throw std::runtime_error("Material texture requires PNG or JPEG");
    reader=OIIO::ImageInput::create(extension);
    if (!reader || !reader->supports("ioproxy")) throw std::runtime_error("Memory texture codec is unavailable");
    OIIO::ImageSpec config; config.attribute("oiio:UnassociatedAlpha",1); config.attribute("oiio:Threads",1);
    reader->set_ioproxy(&memory); OIIO::Filesystem::IOProxy* proxy=&memory;
    config.attribute("oiio:ioproxy",OIIO::TypeDesc::PTR,&proxy);
    if (!reader->open("texture."+extension,spec,config)) throw std::runtime_error("Cannot read texture header: "+reader->geterror());
    reader->threads(1);
    if (spec.width<=0 || spec.height<=0 || spec.width>int(limits.dimension) || spec.height>int(limits.dimension) ||
        spec.depth!=1 || spec.nchannels<1 || spec.nchannels>4 || (spec.nchannels==4 && spec.alpha_channel!=3))
      throw std::runtime_error("Unsupported texture dimensions or channels");
    size={std::uint32_t(spec.width),std::uint32_t(spec.height)};
    const auto bytes_needed=std::uint64_t(size.width)*(std::uint64_t(size.height)+2)*sizeof(std::array<float,4>);
    if (bytes_needed>limits.working_bytes) throw std::runtime_error("Decoded texture exceeds working budget");
  }
};
}
TextureInfo inspect_texture(std::span<const std::uint8_t> bytes,Limits limits,std::stop_token stop) {
  return TextureReader(bytes,limits,stop).size;
}
void decode_texture_rows(std::span<const std::uint8_t> bytes,
    const std::function<void(std::uint32_t,std::span<const std::array<float,4>>)>& consume,Limits limits,std::stop_token stop) {
  TextureReader input(bytes,limits,stop);
  std::vector<std::array<float,4>> output(input.size.width);
  std::vector<float> row(std::size_t(input.size.width)*std::size_t(input.spec.nchannels));
  for (std::uint32_t y=0;y<input.size.height;++y) {
    detail::cancelled(stop);
    if (!input.reader->read_scanline(int(y)+input.spec.y,input.spec.z,OIIO::TypeDesc::FLOAT,row.data()))
      throw std::runtime_error("Cannot read texture pixels: "+input.reader->geterror());
    for (std::uint32_t x=0;x<input.size.width;++x) {
      const auto offset=std::size_t(x)*std::size_t(input.spec.nchannels);
      auto& pixel=output[x];
      if (input.spec.nchannels<=2) pixel={row[offset],row[offset],row[offset],input.spec.nchannels==2?row[offset+1]:1};
      else pixel={row[offset],row[offset+1],row[offset+2],input.spec.nchannels==4?row[offset+3]:1};
    }
    consume(y,output);
  }
  if (!input.reader->close()) throw std::runtime_error("Cannot finish texture decode");
}
TexturePixels decode_color_texture(std::span<const std::uint8_t> bytes,InputSpace input,InputAlpha alpha) {
  (void)inspect_texture(bytes);
  // PNG/JPEG automatic alpha is straight. Keep hidden RGB: opaque Materials ignore
  // coverage, and filtering a straight texture must not multiply it by alpha twice.
  const bool associated=alpha==InputAlpha::premultiplied;
  auto decoded=decode(bytes,input,{}, {},"source",PixelStorage::float32,0,associated?alpha:InputAlpha::ignore);
  if(decoded.pixels.empty())throw std::runtime_error("Material color source needs a supported input profile");
  if(associated) {
    for(auto& p:decoded.pixels)if(p[3]>0)for(unsigned c=0;c<3;++c)p[c]/=p[3];
  } else if(alpha!=InputAlpha::ignore) {
    decode_texture_rows(bytes,[&](std::uint32_t y,std::span<const std::array<float,4>> row) {
      for (std::size_t x = 0; x < row.size(); ++x) {
        decoded.pixels[detail::oriented_index(int(x), int(y), decoded.metadata)][3] = row[x][3];
      }
    });
  }
  return {{decoded.metadata.width,decoded.metadata.height},std::move(decoded.pixels)};
}
TexturePixels decode_texture(std::span<const std::uint8_t> bytes,Limits limits,std::stop_token stop) {
  TexturePixels result;result.size=inspect_texture(bytes,limits,stop);
  result.rgba.resize(std::size_t(result.size.width)*result.size.height);
  decode_texture_rows(bytes,[&](std::uint32_t y,std::span<const std::array<float,4>> row) {
    std::copy(row.begin(),row.end(),result.rgba.begin()+std::size_t(y)*result.size.width);
  },limits,stop);
  return result;
}
}
