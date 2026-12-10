#include "vecto/image_io/image_io.hpp"
#include "output_scanlines.hpp"
#include <OpenImageIO/filesystem.h>
#include <OpenImageIO/imageio.h>
#include <array>
#include <cmath>
#include <cstring>
#include <set>

namespace vecto::image_io {
std::vector<std::uint8_t> encode_exr(std::uint32_t width, std::uint32_t height,
    std::span<const color::Pixel> working, ExrOutputOptions options, Limits limits, std::stop_token stop) {
  detail::cancelled(stop);
  detail::initialize_codec_runtime();
  if (detail::pixel_count(width, height, limits) != working.size())
    throw std::runtime_error("Export dimensions do not match pixels");
  OIIO::Filesystem::IOVecOutput output;
  auto writer = OIIO::ImageOutput::create("exr");
  if (!writer) throw std::runtime_error("OpenEXR output codec is unavailable");
  detail::OutputScanlines rows(*writer,width,height,"exr",{},95,6,options.compression,
      options.dwa_compression_level,options.full_float,stop);
  rows.open("output.exr",&output); rows.write(0,working); rows.close();
  const auto& bytes = output.buffer();
  if (bytes.size() > limits.source_bytes) throw std::runtime_error("Encoded EXR exceeds source byte limit");
  return {bytes.begin(), bytes.end()};
}
std::vector<std::uint8_t> encode_exr_layers(std::uint32_t width,std::uint32_t height,
    std::span<const ExrLayer> layers,color::LinearRgbSpace space,std::string_view description,
    Limits limits,std::stop_token stop,ExrLayerLayout layout) {
  detail::cancelled(stop); detail::initialize_codec_runtime();
  const auto count=detail::pixel_count(width,height,limits);
  if(layers.empty() || layers.size()>64 || !layers.front().name.empty() ||
      count*layers.size()*sizeof(color::Pixel)>limits.working_bytes)
    throw std::runtime_error("Invalid or oversized EXR layers");
  OIIO::ImageSpec spec(int(width),int(height),4,OIIO::TypeDesc::FLOAT);
  spec.alpha_channel=3;
  std::array<float,8> primaries{};
  const char* name{};
  switch(space) {
    case color::LinearRgbSpace::rec709:
      primaries={.64f,.33f,.30f,.60f,.15f,.06f,.3127f,.3290f}; name="lin_rec709_scene"; break;
    case color::LinearRgbSpace::acescg:
      primaries={.713f,.293f,.165f,.830f,.128f,.044f,.32168f,.33767f}; name="acescg"; break;
    case color::LinearRgbSpace::rec2020:
      primaries={.708f,.292f,.170f,.797f,.131f,.046f,.3127f,.3290f}; name="lin_rec2020_scene"; break;
  }
  if(!name) throw std::runtime_error("Invalid EXR linear color space");
  spec.attribute("chromaticities",OIIO::TypeDesc(OIIO::TypeDesc::FLOAT,8),primaries.data());
  spec.attribute("oiio:ColorSpace",name); spec.attribute("compression","zip");
  spec.attribute("Software","Vecto"); spec.attribute("Orientation",1);
  spec.attribute("oiio:UnassociatedAlpha",0);
  if(!description.empty()) spec.attribute("ImageDescription",std::string(description));
  constexpr std::string_view identifier="abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";
  std::set<std::string> names;
  // Each layer's stored components: (channel name, pixel component, is coverage).
  struct Stored final { std::string channel; unsigned component{}; bool coverage{}; };
  std::vector<std::vector<Stored>> stored;
  for(const auto& layer:layers) {
    const auto channels=layer.channels.empty() ? std::vector<std::string>{"R","G","B","A"} : layer.channels;
    if(layer.pixels.size()!=count || !names.insert(layer.name).second || channels.size()>4 ||
        layer.name.find_first_not_of(identifier)!=std::string::npos)
      throw std::runtime_error("Invalid EXR layer name or dimensions");
    auto& entry=stored.emplace_back();
    for(unsigned c=0;c<channels.size();++c) {
      if(channels[c].empty() || channels[c].find_first_not_of(identifier)!=std::string::npos)
        throw std::runtime_error("Invalid EXR channel name");
      entry.push_back({layer.name.empty() ? channels[c] : layer.name+"."+channels[c],c,channels[c]=="A"});
    }
  }
  std::vector<OIIO::ImageSpec> parts;
  const auto part_spec=[&](std::span<const std::vector<Stored>> group,const std::string& part_name) {
    auto part=spec; part.channelnames.clear(); part.alpha_channel=-1;
    for(const auto& layer:group) for(const auto& channel:layer) {
      if(channel.coverage && part.alpha_channel<0) part.alpha_channel=int(part.channelnames.size());
      part.channelnames.push_back(channel.channel);
    }
    part.nchannels=int(part.channelnames.size());
    part.attribute("oiio:subimagename",part_name);
    return part;
  };
  if(layout==ExrLayerLayout::channels) parts.push_back(part_spec(stored,"beauty"));
  else for(std::size_t layer=0;layer<layers.size();++layer)
    parts.push_back(part_spec(std::span(stored).subspan(layer,1),layers[layer].name.empty() ? "beauty" : layers[layer].name));
  OIIO::Filesystem::IOVecOutput output;
  auto writer=OIIO::ImageOutput::create("exr");
  if(!writer) throw std::runtime_error("OpenEXR output codec is unavailable");
  writer->threads(1);
  if(!writer->set_ioproxy(&output) || !writer->open("output.exr",int(parts.size()),parts.data()))
    throw std::runtime_error("Cannot open layered EXR: "+writer->geterror());
  std::vector<float> row;
  for(std::size_t part=0;part<parts.size();++part) {
    if(part && !writer->open("output.exr",parts[part],OIIO::ImageOutput::AppendSubimage))
      throw std::runtime_error("Cannot open EXR part: "+writer->geterror());
    const auto first=layout==ExrLayerLayout::channels ? 0 : part, last=layout==ExrLayerLayout::channels ? layers.size() : part+1;
    for(unsigned y=0;y<height;++y) {
      detail::cancelled(stop);
      row.clear();
      for(unsigned x=0;x<width;++x) for(auto layer=first;layer<last;++layer) {
        const auto& pixel=layers[layer].pixels[std::size_t(y)*width+x];
        for(const auto& channel:stored[layer]) {
          const float value=pixel[channel.component];
          if(!std::isfinite(value) || (channel.coverage && (value<0 || value>1)))
            throw std::runtime_error("Nonfinite EXR sample or invalid coverage");
          row.push_back(value);
        }
      }
      if(!writer->write_scanline(int(y),0,OIIO::TypeDesc::FLOAT,row.data()))
        throw std::runtime_error("Cannot write layered EXR: "+writer->geterror());
    }
  }
  if(!writer->close() || writer->has_error()) throw std::runtime_error("Cannot close layered EXR: "+writer->geterror());
  detail::cancelled(stop);
  const auto& bytes=output.buffer();
  if(bytes.size()>limits.source_bytes) throw std::runtime_error("Encoded EXR exceeds source byte limit");
  return {bytes.begin(),bytes.end()};
}
std::vector<std::byte> encode_half_exr_dwaa(std::span<const std::byte> half_rgba, std::uint32_t width,
    std::uint32_t height, double dwa_level) {
  if (!width || !height || half_rgba.size() != std::size_t(width) * height * 8) return {};
  detail::initialize_codec_runtime();
  OIIO::ImageSpec spec(int(width), int(height), 4, OIIO::TypeDesc::HALF);
  spec.alpha_channel = 3;
  spec.attribute("compression", "dwaa:" + std::to_string(int(std::lround(dwa_level))));
  spec.attribute("oiio:UnassociatedAlpha", 0);
  OIIO::Filesystem::IOVecOutput output;
  auto writer = OIIO::ImageOutput::create("exr");
  if (!writer) return {};
  writer->threads(1);
  if (!writer->set_ioproxy(&output) || !writer->open("bake.exr", spec) ||
      !writer->write_image(OIIO::TypeDesc::HALF, half_rgba.data()) || !writer->close() || writer->has_error()) return {};
  const auto& bytes = output.buffer();
  std::vector<std::byte> result(bytes.size());
  std::memcpy(result.data(), bytes.data(), bytes.size());
  return result;
}
bool decode_half_exr(std::span<const std::byte> encoded, std::uint32_t width, std::uint32_t height,
    std::span<std::byte> half_rgba) {
  if (encoded.empty() || half_rgba.size() != std::size_t(width) * height * 8) return false;
  detail::initialize_codec_runtime();
  OIIO::Filesystem::IOMemReader memory(const_cast<std::byte*>(encoded.data()), encoded.size());
  auto reader = OIIO::ImageInput::create("exr");
  if (!reader || !reader->supports("ioproxy")) return false;
  reader->threads(1);
  OIIO::ImageSpec config, opened;
  OIIO::Filesystem::IOProxy* proxy = &memory;
  config.attribute("oiio:ioproxy", OIIO::TypeDesc::PTR, &proxy);
  config.attribute("oiio:UnassociatedAlpha", 0);
  if (!reader->set_ioproxy(&memory) || !reader->open("bake.exr", opened, config)) return false;
  const bool read = opened.width == int(width) && opened.height == int(height) && opened.nchannels == 4 &&
      reader->read_image(0, 0, 0, 4, OIIO::TypeDesc::HALF, half_rgba.data());
  reader->close();
  return read;
}
}  // namespace vecto::image_io
