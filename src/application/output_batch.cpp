#include "vecto/application/output_batch.hpp"
#include "vecto/application/output_sprite_sheet.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <sstream>
#include <iomanip>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace vecto::application {
namespace {
std::string json(std::string_view text) {
  std::string result="\"";
  constexpr char hex[]="0123456789abcdef";
  for(unsigned char c:text) {
    if(c=='"' || c=='\\') { result+='\\'; result+=static_cast<char>(c); }
    else if(c<32) { result+="\\u00"; result+=hex[c>>4]; result+=hex[c&15]; }
    else result+=static_cast<char>(c);
  }
  return result+'"';
}
std::string utf8(const std::filesystem::path& path) {
  const auto text=path.u8string();
  return {reinterpret_cast<const char*>(text.data()),text.size()};
}
using FileIdentity=std::pair<std::uint64_t,std::uint64_t>;
std::optional<FileIdentity> output_file_identity(const std::filesystem::path& path) {
#ifdef _WIN32
  const auto handle=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,
      FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
  if(handle==INVALID_HANDLE_VALUE) return {};
  BY_HANDLE_FILE_INFORMATION info{};
  const bool ok=GetFileInformationByHandle(handle,&info)!=0;
  CloseHandle(handle);
  if(!ok) return {};
  return FileIdentity{info.dwVolumeSerialNumber,
      (std::uint64_t(info.nFileIndexHigh)<<32)|info.nFileIndexLow};
#else
  struct stat info{};
  if(stat(path.c_str(),&info)!=0) return {};
  return FileIdentity{static_cast<std::uint64_t>(info.st_dev),static_cast<std::uint64_t>(info.st_ino)};
#endif
}
}
std::string_view output_collision_name(OutputCollision collision) noexcept {
  switch(collision) {
    case OutputCollision::stop: return "Stop";
    case OutputCollision::rename: return "Rename";
    case OutputCollision::skip_existing: return "Skip Existing";
    case OutputCollision::overwrite: return "Overwrite";
  }
  return "Unsupported";
}
unsigned OutputBatch::skipped() const noexcept {
  return static_cast<unsigned>(std::count_if(files.begin(),files.end(),[](const auto& file){return file.skipped;}));
}
unsigned OutputBatch::completed() const noexcept {
  return static_cast<unsigned>(std::count_if(files.begin(),files.end(),[](const auto& file){return file.published;}));
}
void validate_output_destinations(std::span<const std::filesystem::path> destinations) {
  const auto less=[](const std::filesystem::path& left,const std::filesystem::path& right) {
#ifdef _WIN32
    const auto order=CompareStringOrdinal(left.c_str(),-1,right.c_str(),-1,TRUE);
    if(!order) throw std::runtime_error("Cannot compare output destination paths");
    return order==CSTR_LESS_THAN;
#else
    return left<right;
#endif
  };
  std::set<std::filesystem::path,decltype(less)> unique(less);
  std::set<FileIdentity> identities;
  for(const auto& destination:destinations) {
    const auto normalized=std::filesystem::weakly_canonical(std::filesystem::absolute(destination));
    const auto identity=output_file_identity(normalized);
    if(!unique.insert(normalized).second || (identity && !identities.insert(*identity).second))
      throw std::runtime_error("Render settings resolve to the same file — include {artboard} and {setting}, choose distinct names, or use separate folders");
  }
}
void OutputBatch::preflight(std::stop_token stop) {
  if(files.empty() || (!sequence && files.size()>32u))
    throw std::runtime_error("Output requires 1–32 artboards or at least one sequence frame");
  std::vector<std::filesystem::path> destinations;
  destinations.reserve(files.size()+sidecars.size());
  for(const auto& file:files) destinations.push_back(file.destination);
  for(const auto& sidecar:sidecars) destinations.push_back(sidecar.result.destination);
  validate_output_destinations(destinations);
  if(collision>OutputCollision::overwrite) throw std::runtime_error("Unsupported output collision policy");
  for(auto& file:files) if(!file.published && !file.skipped) {
    try {
      const auto policy=file.collision.value_or(collision);
      if(policy>OutputCollision::overwrite) throw std::runtime_error("Unsupported output collision policy");
      file.overwrite=policy==OutputCollision::overwrite;
      if(stop.stop_requested()) throw std::runtime_error("Output cancelled before rendering");
      file.failure.clear(); file.cancelled=false;
      if(file.resolved_destination.empty()) {
        auto resolved=file.destination;
        if(std::filesystem::exists(resolved)) {
          if(!std::filesystem::is_regular_file(resolved))
            throw std::runtime_error("Output destination is not a regular file: "+utf8(resolved));
          if(policy==OutputCollision::skip_existing) {
            file.resolved_destination=resolved; file.skipped=true; continue;
          }
          if(policy==OutputCollision::rename) {
            auto filename=resolved.stem(); filename+="-"+id.text(); filename+=resolved.extension();
            resolved=resolved.parent_path()/filename;
          }
          if(!file.overwrite && std::filesystem::exists(resolved))
            throw std::runtime_error("Destination exists — move or rename it before retrying: "+utf8(resolved));
        }
        file.resolved_destination=std::move(resolved);
      }
      // Once resolved, a racing external file is never silently skipped/adopted.
      if(!file.overwrite && std::filesystem::exists(file.resolved_destination))
        throw std::runtime_error("Resolved destination now exists — move or rename it before retrying: "+utf8(file.resolved_destination));
    } catch(const std::exception& error) {
      file.failure=error.what(); file.cancelled=stop.stop_requested(); throw;
    }
  }
}
void OutputBatch::report(std::string_view state, std::string_view diagnostic) {
  if(files.empty()) throw std::runtime_error("Cannot report an empty output batch");
  const auto path=files.front().destination.parent_path()/
      ("vecto-job-"+id.text()+"-"+std::to_string(++report_sequence)+".json");
  std::ostringstream out;
  out<<"{\n  \"version\": 1,\n  \"job\": "<<json(id.text())
     <<",\n  \"resumable\": false,\n  \"collision\": "<<json(output_collision_name(collision))
     <<",\n  \"state\": "<<json(state)
     <<",\n  \"diagnostic\": "<<json(diagnostic);
  out<<",\n  \"sequence\": "<<(sequence?"true":"false");
  out<<",\n  \"files\": [\n";
  for(std::size_t i=0;i<files.size();++i) {
    const auto& file=files[i]; const auto& snapshot=file.snapshot;
    const auto& source=file.sequence_source?*file.sequence_source:snapshot;
    const auto* board=source.document.find_artboard(snapshot.artboard);
    out<<"    {\"artboard\": "<<json(snapshot.artboard.text())
       <<", \"render_setting\": "<<json(snapshot.render_setting.text())
       <<", \"render_setting_name\": "<<json(snapshot.render_setting_name)
       <<", \"collision\": "<<json(output_collision_name(file.collision.value_or(collision)))
       <<", \"name\": "<<json(board?board->name:std::string{})
       <<", \"revision\": "<<snapshot.source_revision<<", \"frame\": "<<snapshot.frame
       <<", \"fps\": "<<std::setprecision(17)<<source.document.timeline(snapshot.artboard).fps
       <<", \"interpretation\": "<<json(snapshot.preset.format==OutputFormat::exr?"linear sRGB":
           snapshot.preset.format==OutputFormat::svg?"sRGB vector and embedded images":
           snapshot.preset.format==OutputFormat::pdf?(core::pdf_print_policy(snapshot.preset.pdf)?"PDF vector print color":"PDF vector ICC RGB"):"view-baked sRGB")
       <<", \"requested_start\": "<<(file.sequence_source || (file.sprite_sheet || core::video_output_format(snapshot.preset.format))?file.sequence_range.start:snapshot.frame)
       <<", \"requested_end\": "<<(file.sequence_source || (file.sprite_sheet || core::video_output_format(snapshot.preset.format))?file.sequence_range.end:snapshot.frame)
       <<", \"step\": "<<(file.sequence_source || (file.sprite_sheet || core::video_output_format(snapshot.preset.format))?file.sequence_range.step:1)
       <<", \"width\": "<<snapshot.size.width<<", \"height\": "<<snapshot.size.height
       <<", \"format\": "<<json(core::output_format_name(snapshot.preset.format))
       <<", \"jpeg_quality\": "<<snapshot.preset.jpeg_quality
       <<", \"png_compression_level\": "<<snapshot.preset.png_compression_level
       <<", \"bit_depth\": "<<snapshot.preset.bit_depth
       <<", \"exr_full_float\": "<<(snapshot.preset.exr_full_float?"true":"false")
       <<", \"exr_compression\": "<<json(core::exr_compression_name(snapshot.preset.exr_compression))
       <<", \"exr_dwa_compression_level\": "<<snapshot.preset.exr_dwa_compression_level
       <<", \"svg_raster_scale\": "<<snapshot.preset.svg_raster_scale;
    if(snapshot.preset.format==OutputFormat::ffmpeg) {
      const auto& v=snapshot.preset.ffmpeg;
      out<<", \"video_fps\": "<<source.document.timeline(snapshot.artboard).fps/file.sequence_range.step
         <<", \"video_frames\": "<<output_frame_count(file.sequence_range)
         <<", \"ffmpeg\": {\"encoder\": "<<json(v.encoder)<<", \"codec\": "<<json(v.codec)
         <<", \"container\": "<<json(v.container)<<", \"bitrate_kbps\": "<<v.bitrate_kbps<<'}';
    }
    if(snapshot.preset.format==OutputFormat::av1) {
      const auto& v=snapshot.preset.av1;
      out<<", \"video_fps\": "<<source.document.timeline(snapshot.artboard).fps/file.sequence_range.step
         <<", \"video_frames\": "<<output_frame_count(file.sequence_range)
         <<", \"av1\": {\"container\": "<<json(core::output_extension(snapshot.preset))
         <<", \"rate_control\": "<<static_cast<unsigned>(v.rate_control)<<", \"quality\": "<<v.quality
         <<", \"bitrate_kbps\": "<<v.bitrate_kbps<<", \"speed\": "<<v.speed<<", \"bit_depth\": "<<v.bit_depth
         <<", \"chroma\": "<<static_cast<unsigned>(v.chroma)<<", \"keyframe_interval\": "<<v.keyframe_interval
         <<", \"lookahead\": "<<v.lookahead<<", \"tune\": "<<static_cast<unsigned>(v.tune)
         <<", \"adaptive_quantization\": "<<v.adaptive_quantization<<", \"tile_columns\": "<<v.tile_columns
         <<", \"tile_rows\": "<<v.tile_rows<<", \"threads\": "<<v.threads
         <<", \"row_multithreading\": "<<(v.row_multithreading?"true":"false")
         <<", \"error_resilient\": "<<(v.error_resilient?"true":"false")<<'}';
    }
    out<<", \"requested_path\": "<<json(utf8(file.destination))
       <<", \"path\": "<<json(utf8(file.output_path()))
       <<", \"diagnostic\": "<<json(file.failure)
       <<", \"state\": "<<json(file.published?"completed":file.skipped?"skipped":file.failure.empty()?"pending":file.cancelled?"cancelled":"failed")<<'}'
       <<(i+1<files.size()?",":"")<<'\n';
  }
  out<<"  ],\n  \"sidecars\": [";
  for(std::size_t i=0;i<sidecars.size();++i) {
    const auto& result=sidecars[i].result;
    out<<(i?",":"")<<"{\"path\":"<<json(utf8(result.destination))
       <<",\"state\":"<<json(result.state)<<",\"diagnostic\":"<<json(result.diagnostic)<<'}';
  }
  out<<"]\n}\n";
  const auto text=out.str();
  publish_output(path,{reinterpret_cast<const std::uint8_t*>(text.data()),text.size()});
  last_report=path;
}
OutputJobSummary OutputBatch::summary(std::string_view state,std::string_view diagnostic,
    std::optional<core::Uuid> active_file,std::string_view phase) const {
  OutputJobSummary result{id,std::string(state),std::string(diagnostic),last_report,{},{}};
  for(const auto& sidecar:sidecars) result.sidecars.push_back(sidecar.result);
  result.files.reserve(files.size());
  bool active_marked{};
  for(const auto& file:files) {
    const auto& snapshot=file.snapshot;
    const auto* board=(file.sequence_source?file.sequence_source->document:snapshot.document).find_artboard(snapshot.artboard);
    const bool active=!active_marked && active_file==snapshot.artboard &&
        !file.published && !file.skipped && file.failure.empty();
    active_marked=active_marked || active;
    const std::string status=file.published?"Completed":file.skipped?"Skipped (unverified)":
        !file.failure.empty()?(file.cancelled?"Cancelled":"Failed"):
        active?std::string(phase):"Pending";
    const auto name=(board?board->name:std::string{}) +
        (snapshot.render_setting_name.empty()?std::string{}:" / "+snapshot.render_setting_name);
    result.files.push_back({snapshot.artboard,name,status,file.failure,
        file.destination,file.output_path(),snapshot.size,snapshot.preset,snapshot.source_revision,snapshot.frame,snapshot.render_setting});
  }
  return result;
}
void OutputQueueBudget::add(const OutputSnapshot& snapshot) {
  if(++targets_>32) throw std::runtime_error("Output queue exceeds 32 captured artboards; remove waiting jobs or release the retry snapshot");
  for(const auto& [key,pixels]:snapshot.images) if(images_.insert(pixels.get()).second)
    image_bytes_+=core::image_pixel_bytes(*pixels);
  for(const auto& [key,resources]:snapshot.fonts) {
    for(const auto& font:resources.blobs)
      if(fonts_.insert(font.get()).second) font_bytes_+=font->bytes.size();
    for(const auto& alias:resources.family_aliases) font_bytes_+=alias.requested.size()+alias.resolved.size();
  }
  if(image_bytes_>512ULL*1024*1024 || font_bytes_>128ULL*1024*1024)
    throw std::runtime_error("Output queue exceeds the shared 512 MiB image / 128 MiB font allowance");
}
void OutputQueueBudget::add(const OutputBatch& batch) {
  std::unordered_set<const OutputSnapshot*> sources;
  for(const auto& file:batch.files) {
    if(!file.sequence_source) add(file.snapshot);
    else if(sources.insert(file.sequence_source.get()).second) add(*file.sequence_source);
  }
}
unsigned output_frame_count(OutputFrameRange range) {
  if(range.step<=0 || range.end<range.start)
    throw std::runtime_error("Sequence requires Start ≤ End and a positive integer Step");
  const auto count=(std::int64_t(range.end)-range.start)/range.step+1;
  if(count>std::numeric_limits<unsigned>::max()) throw std::runtime_error("Sequence range is too long; increase Step");
  return static_cast<unsigned>(count);
}
std::filesystem::path output_frame_filename(const std::filesystem::path& prefix,
                                          std::int32_t frame, OutputFormat format) {
  std::ostringstream suffix;
  suffix<<'_'<<(frame<0?"-":"")<<std::setfill('0')<<std::setw(4)
      <<(frame<0?-std::int64_t(frame):frame)<<'.'<<core::output_format_name(format);
  auto destination=prefix; destination+=suffix.str(); return destination;
}
OutputBatch make_output_sequence(OutputSnapshot source, OutputFrameRange range,
                                const std::filesystem::path& prefix) {
  const auto count=output_frame_count(range);
  if(!source.document.find_artboard(source.artboard) || prefix.filename().empty())
    throw std::runtime_error("Sequence requires a captured artboard and filename prefix");
  validate_output_preset(source.preset,core::artboard_background(*source.document.find_artboard(source.artboard)));
  OutputBatch job; job.tracked=true; job.sequence=true;
  // Video and sprite sheets deliver the whole range as one file.
  if(core::single_file_sequence(source.preset)) {
    auto destination=prefix; destination+=std::string(".")+std::string(core::output_extension(source.preset));
    source.frame=range.start;
    const bool sheet=core::sprite_sheet_output(source.preset);
    if(sheet) (void)sprite_sheet_layout(output_frame_count(range),source.size.width,source.size.height,source.preset);
    auto& file=job.files.emplace_back();
    file.snapshot=std::move(source);
    file.destination=std::move(destination);
    file.sequence_range=range;
    file.sprite_sheet=sheet;
    return job;
  }
  const auto shared=std::make_shared<const OutputSnapshot>(std::move(source));
  const auto& captured=*shared;
  job.files.reserve(count);
  for(unsigned i=0;i<count;++i) {
    const auto frame=std::int64_t(range.start)+std::int64_t(i)*range.step;
    auto destination=output_frame_filename(prefix,static_cast<std::int32_t>(frame),captured.preset.format);
    OutputSnapshot metadata;
    metadata.artboard=captured.artboard; metadata.source_revision=captured.source_revision;
    metadata.frame=frame; metadata.preset=captured.preset; metadata.size=captured.size;
    metadata.render_setting=captured.render_setting; metadata.render_setting_name=captured.render_setting_name;
    auto& file=job.files.emplace_back();
    file.snapshot=std::move(metadata);
    file.destination=std::move(destination);
    file.sequence_source=shared; file.sequence_range=range;
  }
  return job;
}
} // namespace vecto::application
