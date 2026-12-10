#include "vecto/application/video_encoders.hpp"
#include "vecto/core/ffmpeg_settings.hpp"
#include "output_video_process.hpp"
#include <array>
#include <random>
#include <sstream>
#include <stdexcept>

namespace vecto::application {
namespace {
std::string inspect(const std::filesystem::path& executable,std::vector<std::string> args,std::stop_token stop) {
  struct Scratch {
    std::filesystem::path path;
    ~Scratch() { std::error_code error; std::filesystem::remove_all(path,error); }
  } scratch;
  for(unsigned attempt=0;attempt<20 && scratch.path.empty();++attempt) {
    auto path=std::filesystem::temp_directory_path()/
        ("vecto-encoders-"+std::to_string(std::random_device{}())+std::to_string(std::random_device{}()));
    if(std::filesystem::create_directory(path)) scratch.path=std::move(path);
  }
  if(scratch.path.empty()) throw std::runtime_error("Could not create FFmpeg inspection scratch directory");
  args.insert(args.begin(),{"-hide_banner","-v","error"});
  OutputVideoProcess process(video_path(executable),args,scratch.path/"inspect.log",stop,true);
  std::array<std::uint8_t,8192> bytes{}; std::string result;
  while(const auto size=process.read(bytes,stop)) {
    if(result.size()+size>1024*1024) throw std::runtime_error("FFmpeg capability response exceeds 1 MiB");
    result.append(reinterpret_cast<const char*>(bytes.data()),size);
  }
  process.finish(); return result;
}
bool contains(const std::vector<std::string>& values,std::string_view value) {
  return std::ranges::find(values,value)!=values.end();
}
}
VideoEncoderCatalog discover_video_encoders(const std::filesystem::path& executable,std::stop_token stop) {
  VideoEncoderCatalog result;
  std::istringstream encoders(inspect(executable,{"-encoders"},stop));
  for(std::string line;std::getline(encoders,line);) {
    std::istringstream fields(line); std::string flags,name;
    if(!(fields>>flags>>name) || flags.size()!=6 || flags[0]!='V' || !core::valid_ffmpeg_identifier(name)) continue;
    VideoEncoder entry; entry.name=name; entry.codec=name;
    std::getline(fields>>std::ws,entry.description);
    if(const auto begin=entry.description.rfind("(codec ");begin!=std::string::npos) {
      const auto end=entry.description.find(')',begin);
      if(end!=std::string::npos) entry.codec=entry.description.substr(begin+7,end-begin-7);
    }
    if(core::valid_ffmpeg_identifier(entry.codec)) result.encoders.push_back(std::move(entry));
  }
  std::istringstream muxers(inspect(executable,{"-muxers"},stop));
  for(std::string line;std::getline(muxers,line);) {
    std::istringstream fields(line); std::string flags,names;
    if(!(fields>>flags>>names) || flags!="E" || names=="=") continue;
    std::istringstream aliases(names);
    for(std::string name;std::getline(aliases,name,',');) result.muxers.push_back(std::move(name));
  }
  if(result.encoders.empty() || result.muxers.empty()) throw std::runtime_error("FFmpeg reported no video encoders or muxers");
  std::ranges::sort(result.encoders,{},&VideoEncoder::name); return result;
}
std::vector<std::string> video_encoder_containers(const VideoEncoderCatalog& catalog,std::string_view codec) {
  std::vector<std::string> choices;
  const auto add=[&](std::string name) { if(contains(catalog.muxers,name)) choices.push_back(std::move(name)); };
  if(codec=="av1" || codec=="h264" || codec=="hevc" || codec=="vvc" || codec=="mpeg4" || codec=="mpeg2video") add("mp4");
  if(codec=="av1" || codec=="vp8" || codec=="vp9") add("webm");
  if(codec=="prores" || codec=="dnxhd" || codec=="qtrle" || codec=="rpza" || codec=="mjpeg" || codec=="png" ||
      codec=="h264" || codec=="hevc" || codec=="mpeg4" || codec=="cfhd") add("mov");
  if(codec=="ffv1" || codec=="av1" || codec=="vp8" || codec=="vp9" || codec=="h264" || codec=="hevc" ||
      codec=="mpeg4" || codec=="mpeg2video" || codec=="prores" || codec=="mjpeg" || codec=="huffyuv" || codec=="utvideo") add("matroska");
  if(codec=="ffv1" || codec=="rawvideo" || codec=="huffyuv" || codec=="utvideo" || codec=="mjpeg") add("avi");
  // NUT carries FFmpeg's remaining video codec IDs without guessing container tags.
  add("nut"); return choices;
}
VideoEncoderInput video_encoder_input(const std::filesystem::path& executable,std::string_view encoder,
    std::string_view codec,std::stop_token stop) {
  if(!core::valid_ffmpeg_identifier(encoder)) throw std::runtime_error("Invalid FFmpeg encoder name");
  const auto response=inspect(executable,{"-h","encoder="+std::string(encoder)},stop);
  constexpr std::string_view heading="Supported pixel formats:";
  const auto begin=response.find(heading);
  if(begin==std::string::npos && codec=="rawvideo") return {"yuv444p16le",{}};
  if(begin==std::string::npos) throw std::runtime_error("The selected encoder does not advertise software pixel input");
  std::istringstream line(response.substr(begin+heading.size(),response.find('\n',begin)-begin-heading.size()));
  std::vector<std::string> formats;
  for(std::string value;line>>value;) formats.push_back(std::move(value));
  if(codec=="ffv1") for(const auto* value:{"gbrp16le","yuv444p16le","bgr0"}) if(contains(formats,value)) return {value,{}};
  for(const auto* value:{"yuv420p","yuv420p10le","yuv422p10le","yuv444p","yuv422p","yuv444p10le",
      "nv12","p010le","yuvj420p","yuvj422p","yuvj444p","rgba64le","rgb48le","gbrp16le","gbrp",
      "rgb24","bgr24","rgba","bgra","argb","bgr0","rgb0","gray","gray16le"})
    if(contains(formats,value)) return {value,{}};
  // Surface-only encoders: FFmpeg's hwupload filter places NV12 frames on the device.
  for(const auto* device:{"vulkan","vaapi"}) if(contains(formats,device)) return {"nv12",device};
  throw std::runtime_error("This encoder accepts no pixel layout or hardware surface Vecto can supply");
}
} // namespace vecto::application
