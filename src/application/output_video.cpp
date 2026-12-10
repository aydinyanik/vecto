#include "vecto/application/output_video.hpp"
#include "vecto/core/audio_stream.hpp"
#include "vecto/application/video_encoders.hpp"
#include "vecto/application/video_runtime.hpp"
#include "output_video_process.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <locale>
#include <map>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace vecto::application {
namespace {
using Clock=std::chrono::steady_clock;
struct VideoProfile {
  std::string executable,probe,codec,pixels,muxer;
  bool rgb{},full_range{},strict_color{};
  std::string device{}; // Hardware device type for surface-only encoders; empty for software input.
};
std::string pixel_format(const core::Av1Settings& value) {
  std::string result=value.chroma==core::Av1Chroma::yuv420?"yuv420p":value.chroma==core::Av1Chroma::yuv422?"yuv422p":"yuv444p";
  if(value.bit_depth!=8) result+=std::to_string(value.bit_depth)+"le";
  return result;
}
std::string rate(double fps) {
  std::ostringstream result; result.imbue(std::locale::classic()); result<<std::fixed<<std::setprecision(9)<<fps; return result.str();
}
#include "output_video_audio.inc"
image_io::DecodedImage verify(const std::filesystem::path& file,unsigned width,unsigned height,
    double fps,unsigned frames,const VideoProfile& profile,std::stop_token stop) {
  const auto probe=file.parent_path()/"av1-probe.txt";
  OutputVideoProcess inspect(profile.probe,{"-v","error","-select_streams","v:0","-count_frames",
      "-show_entries","stream=codec_name,width,height,pix_fmt,avg_frame_rate,nb_read_frames,color_range,color_space,color_transfer,color_primaries",
      "-of","default=noprint_wrappers=1",video_path(file)},probe,stop);
  inspect.finish();
  std::map<std::string,std::string> fields;
  std::istringstream lines(video_process_text(probe));
  for(std::string line;std::getline(lines,line);) {
    if(!line.empty() && line.back()=='\r') line.pop_back();
    if(const auto equal=line.find('=');equal!=std::string::npos) fields[line.substr(0,equal)]=line.substr(equal+1);
  }
  const auto rational=fields["avg_frame_rate"]; const auto slash=rational.find('/');
  const double actual_fps=slash==std::string::npos?0:std::stod(rational.substr(0,slash))/std::stod(rational.substr(slash+1));
  // Hardware input layouts and RGB H.264 decode into equivalent planar layouts.
  const auto decoded_pixels=profile.pixels=="nv12"?"yuv420p":profile.pixels=="p010le"?"yuv420p10le":
      profile.codec=="h264" && profile.rgb?"gbrp":profile.pixels;
  if(fields["codec_name"]!=profile.codec || fields["width"]!=std::to_string(width) || fields["height"]!=std::to_string(height) ||
      fields["pix_fmt"]!=decoded_pixels || fields["nb_read_frames"]!=std::to_string(frames) ||
      !std::isfinite(actual_fps) || std::abs(actual_fps-fps)>std::max(0.001,fps*0.0001) ||
      (profile.strict_color && (fields["color_range"]!="tv" || fields["color_space"]!="bt709" ||
      fields["color_transfer"]!="iec61966-2-1" || fields["color_primaries"]!="bt709")))
    throw std::runtime_error("Video verification failed: dimensions, frame count, timing, pixel format or color tags differ.\n"+
        video_process_text(probe));
  const double scale=std::min({1.,512./width,320./height});
  const auto w=std::max(1u,static_cast<unsigned>(std::floor(width*scale)));
  const auto h=std::max(1u,static_cast<unsigned>(std::floor(height*scale)));
  const auto preview=file.parent_path()/"av1-preview.rgba";
  OutputVideoProcess decode(profile.executable,{"-hide_banner","-loglevel","error","-nostdin","-xerror","-i",video_path(file),
      "-frames:v","1","-vf","scale="+std::to_string(w)+":"+std::to_string(h)+":in_color_matrix=bt709:in_range="+
          (profile.full_range?"pc":"tv")+":out_range=pc",
      "-pix_fmt","rgba64le","-f","rawvideo","-y",video_path(preview)},file.parent_path()/"av1-preview.log",stop);
  decode.finish();
  if(std::filesystem::file_size(preview)!=std::uint64_t(w)*h*8) throw std::runtime_error("Decoded video preview has the wrong size");
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(w)*h*8);
  std::ifstream stream(preview,std::ios::binary);
  if(!stream.read(reinterpret_cast<char*>(bytes.data()),static_cast<std::streamsize>(bytes.size())))
    throw std::runtime_error("Could not read the verified video preview");
  image_io::DecodedImage result;
  result.metadata.width=w; result.metadata.height=h; result.metadata.source_width=width; result.metadata.source_height=height;
  result.metadata.channels=3; result.metadata.format=profile.codec; result.metadata.interpretation=image_io::Interpretation::tagged_srgb;
  result.metadata.reported_space=profile.rgb?"sRGB / RGB / full range":"sRGB / BT.709 primaries and YUV matrix";
  result.pixels.resize(static_cast<std::size_t>(w)*h);
  for(std::size_t i=0;i<result.pixels.size();++i) {
    for(unsigned c=0;c<3;++c) result.pixels[i][c]=(bytes[i*8+c*2]+256u*bytes[i*8+c*2+1])/65535.f;
    result.pixels[i][3]=1;
  }
  color::Processor(color::Direction::srgb_to_working).apply(result.pixels);
  return result;
}
}
void validate_av1_output(std::uint32_t width,std::uint32_t height,double fps,const core::Av1Settings& settings) {
  if(!core::valid_av1_settings(settings) || !width || !height || width>16384 || height>16384 ||
      !std::isfinite(fps) || fps<0.001 || fps>1000)
    throw std::runtime_error("Invalid AV1 settings, dimensions or frame rate (0.001–1000 FPS)");
  if(settings.chroma==core::Av1Chroma::yuv420 && ((width%2) || (height%2)))
    throw std::runtime_error("AV1 4:2:0 requires even output width and height; change dimensions or choose 4:4:4");
  if(settings.chroma==core::Av1Chroma::yuv422 && width%2)
    throw std::runtime_error("AV1 4:2:2 requires even output width; change width or choose 4:4:4");
  if((1u<<settings.tile_columns)>(width+63)/64 || (1u<<settings.tile_rows)>(height+63)/64)
    throw std::runtime_error("AV1 tile layout does not fit the output dimensions; reduce tile rows or columns");
}
EncodedOutput encode_av1_file(const std::filesystem::path& file,std::uint32_t width,std::uint32_t height,
    double fps,unsigned frames,const core::Av1Settings& settings,
    const OutputVideoFrames& produce,std::stop_token stop,std::function<void()> verifying,const OutputVideoAudio& audio) {
  core::RasterExportPreset preset; preset.format=core::OutputFormat::av1; preset.av1=settings;
  return encode_video_file(file,width,height,fps,frames,preset,produce,stop,std::move(verifying),audio);
}
EncodedOutput encode_video_file(const std::filesystem::path& file,std::uint32_t width,std::uint32_t height,
    double fps,unsigned frames,const core::RasterExportPreset& preset,
    const OutputVideoFrames& produce,std::stop_token stop,std::function<void()> verifying,const OutputVideoAudio& audio) {
  const auto& settings=preset.av1;
  const bool generic=preset.format==core::OutputFormat::ffmpeg;
  if(!core::video_output_format(preset.format) || !core::valid_output_preset(preset) ||
      !width || !height || width>16384 || height>16384 || !std::isfinite(fps) || fps<.001 || fps>1000)
    throw std::runtime_error("Invalid video settings, dimensions or frame rate");
  if(!generic) validate_av1_output(width,height,fps,settings);
  if(!frames || !produce) throw std::runtime_error("Video requires at least one frame and a frame producer");
  const auto executable=video_executable("ffmpeg");
  auto probe=executable; auto name=probe.filename().string(); name.replace(0,6,"ffprobe"); probe.replace_filename(name);
  VideoProfile profile{video_path(executable),video_path(probe),"av1",pixel_format(settings),
      settings.container==core::Av1Container::mp4?"mp4":"webm",false,false,!generic};
  if(generic) {
    const auto catalog=discover_video_encoders(executable,stop);
    const auto found=std::ranges::find(catalog.encoders,preset.ffmpeg.encoder,&VideoEncoder::name);
    if(found==catalog.encoders.end() || found->codec!=preset.ffmpeg.codec)
      throw std::runtime_error("The selected FFmpeg installation has no "+preset.ffmpeg.encoder+" video encoder");
    const auto containers=video_encoder_containers(catalog,found->codec);
    if(std::ranges::find(containers,preset.ffmpeg.container)==containers.end())
      throw std::runtime_error("This FFmpeg encoder/container combination is unavailable");
    profile.codec=found->codec; profile.muxer=preset.ffmpeg.container;
    auto input=video_encoder_input(executable,found->name,found->codec,stop);
    profile.pixels=std::move(input.pixels); profile.device=std::move(input.device);
    profile.rgb=profile.pixels.find("rgb")!=std::string::npos || profile.pixels.find("bgr")!=std::string::npos ||
        profile.pixels.starts_with("gbr") || profile.pixels=="argb";
    profile.full_range=profile.rgb || profile.pixels.starts_with("yuvj") || profile.pixels.starts_with("gray");
    const bool yuv420=profile.pixels.find("420")!=std::string::npos || profile.pixels=="nv12" || profile.pixels=="p010le";
    if((yuv420 && ((width%2) || (height%2))) || (profile.pixels.find("422")!=std::string::npos && width%2))
      throw std::runtime_error("The selected video encoder requires even dimensions for its chroma subsampling");
  }
  const auto start=Clock::now();
  const bool has_audio=audio.mix && audio.mix->has_clips();
  if(has_audio && profile.muxer!="mp4" && profile.muxer!="mov")
    throw std::runtime_error("Editorial audio export requires MP4 (Opus) or MOV (24-bit PCM)");
  const auto audio_path=file.parent_path()/"editorial-audio.wav";
  const auto audio_frames=has_audio ? write_audio(audio_path,audio,double(frames)/fps,stop) : 0;
  const auto threads=settings.threads?settings.threads:std::clamp(std::thread::hardware_concurrency(),1u,256u);
  std::vector<std::string> args{"-hide_banner","-loglevel","error","-nostdin","-xerror"};
  if(!profile.device.empty()) args.insert(args.end(),{"-init_hw_device",profile.device+"=vecto","-filter_hw_device","vecto"});
  args.insert(args.end(),{"-f","rawvideo","-pixel_format",std::endian::native==std::endian::little?"rgba64le":"rgba64be",
      "-video_size",std::to_string(width)+"x"+std::to_string(height),
      "-color_range","pc","-color_primaries","bt709","-color_trc","iec61966-2-1",
      "-framerate",rate(fps),"-i","pipe:0"});
  // MOV deliveries carry uncompressed 24-bit PCM, the QuickTime editing convention.
  if(has_audio && profile.muxer=="mov") args.insert(args.end(),{"-i",video_path(audio_path),"-map","0:v:0","-map","1:a:0",
      "-c:a","pcm_s24le","-ar","48000","-ac","2"});
  else if(has_audio) args.insert(args.end(),{"-i",video_path(audio_path),"-map","0:v:0","-map","1:a:0",
      "-c:a","libopus","-b:a","192k","-ar","48000","-ac","2"});
  else args.push_back("-an");
  if(generic) {
    args.insert(args.end(),{"-c:v",preset.ffmpeg.encoder});
    // x265 maps this to frame threads, which must stay below 16; its own pool already spans every core.
    if(preset.ffmpeg.encoder!="libx265")
      args.insert(args.end(),{"-threads:v",std::to_string(std::max(1u,std::thread::hardware_concurrency()))});
    auto filter=std::string("scale=in_range=pc:out_range=")+(profile.full_range?"pc":"tv")+(profile.rgb?"":":out_color_matrix=bt709");
    if(profile.device.empty()) args.insert(args.end(),{"-pix_fmt",profile.pixels});
    else filter+=",format="+profile.pixels+",hwupload";
    args.insert(args.end(),{"-vf",filter,
        "-color_range",profile.full_range?"pc":"tv","-colorspace",profile.rgb?"rgb":"bt709",
        "-color_primaries","bt709","-color_trc","iec61966-2-1"});
    // Per-row PNG filter choice; FFmpeg 7.1 defaults to none, about 35% larger files.
    if(profile.codec=="png") args.insert(args.end(),{"-pred","mixed"});
    if(profile.codec!="ffv1" && profile.codec!="rawvideo" && profile.codec!="huffyuv" && profile.codec!="utvideo")
      args.insert(args.end(),{"-b:v",std::to_string(preset.ffmpeg.bitrate_kbps)+"k"});
  } else {
  args.insert(args.end(),{"-c:v","libaom-av1","-threads:v",std::to_string(threads),
      "-cpu-used",std::to_string(settings.speed),"-pix_fmt",pixel_format(settings),
      "-vf","scale=in_range=pc:out_range=tv:out_color_matrix=bt709",
      "-color_range","tv","-colorspace","bt709","-color_primaries","bt709","-color_trc","iec61966-2-1",
      "-g",std::to_string(settings.keyframe_interval),"-lag-in-frames",std::to_string(settings.lookahead),
      "-tune",settings.tune==core::Av1Tune::psnr?"psnr":"ssim",
      "-aq-mode",std::to_string(settings.rate_control==core::Av1RateControl::lossless?0:settings.adaptive_quantization),
      "-tile-columns",std::to_string(settings.tile_columns),"-tile-rows",std::to_string(settings.tile_rows),
      "-row-mt",settings.row_multithreading?"1":"0","-error-resilience",settings.error_resilient?"default":"0"});
  const auto bit_rate=std::to_string(settings.bitrate_kbps)+"k";
  if(settings.rate_control==core::Av1RateControl::constant_quality || settings.rate_control==core::Av1RateControl::lossless)
    args.insert(args.end(),{"-b:v","0","-crf",std::to_string(settings.rate_control==core::Av1RateControl::lossless?0:settings.quality)});
  else {
    args.insert(args.end(),{"-b:v",bit_rate});
    if(settings.rate_control==core::Av1RateControl::constant_bitrate)
      args.insert(args.end(),{"-minrate",bit_rate,"-maxrate",bit_rate,"-bufsize",std::to_string(settings.bitrate_kbps*2)+"k"});
  }
  }
  if(profile.muxer=="mp4" || profile.muxer=="mov") args.insert(args.end(),{"-movflags","+faststart"});
  if(profile.codec=="av1" && profile.muxer=="mp4") args.insert(args.end(),{"-tag:v","av01"});
  // QuickTime and Apple devices only play HEVC tagged hvc1, not FFmpeg's default hev1.
  if(profile.codec=="hevc" && (profile.muxer=="mp4" || profile.muxer=="mov")) args.insert(args.end(),{"-tag:v","hvc1"});
  args.insert(args.end(),{"-f",profile.muxer,"-y",video_path(file)});
  OutputVideoProcess encoder(profile.executable,args,file.parent_path()/"av1-encode.log",stop);
  for(unsigned frame=0;frame<frames;++frame) {
    if(stop.stop_requested()) throw std::runtime_error("Video render cancelled");
    unsigned next_row{};
    produce(frame,[&](unsigned first,std::span<const OutputVideoPixel> pixels) {
      if(first!=next_row || pixels.empty() || pixels.size()%width || pixels.size()/width>height-next_row)
        throw std::runtime_error("Video frame rows are incomplete or out of order");
      next_row+=static_cast<unsigned>(pixels.size()/width);
      while(!pixels.empty()) {
        if(stop.stop_requested()) throw std::runtime_error("Video render cancelled");
        const auto count=std::min<std::size_t>(pixels.size(),65536);
        const auto strip=pixels.first(count); pixels=pixels.subspan(count);
        if(!std::all_of(strip.begin(),strip.end(),[](const auto& p){return p[3]==65535;}))
          throw std::runtime_error("Video frames must be composited against an opaque matte before encoding");
        encoder.write({reinterpret_cast<const std::uint8_t*>(strip.data()),strip.size_bytes()});
      }
    });
    if(next_row!=height) throw std::runtime_error("Video frame is missing rows");
  }
  encoder.finish();
  const auto encoded=Clock::now();
  if(verifying) verifying();
  EncodedOutput result; result.verified=verify(file,width,height,fps,frames,profile,stop);
  if(has_audio) verify_audio(file,audio_frames,profile.muxer=="mov"?"pcm_s24le":"opus",profile.probe,stop);
  result.file_bytes=std::filesystem::file_size(file);
  result.encode_ms=std::chrono::duration<double,std::milli>(encoded-start).count();
  result.verify_ms=std::chrono::duration<double,std::milli>(Clock::now()-encoded).count();
  return result;
}
} // namespace vecto::application
