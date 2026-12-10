#include "vecto/application/output_batch.hpp"
#if VECTO_HAS_OTIO
#include "vecto/otio/export.hpp"
#endif
#include <stdexcept>

namespace vecto::application {
bool otio_sidecars_available() noexcept {
#if VECTO_HAS_OTIO
  return true;
#else
  return false;
#endif
}
void validate_otio_sidecar(const RasterExportPreset& preset,bool range_selected,OutputFrameRange range) {
  if(!otio_sidecars_available()) throw std::runtime_error("OTIO sidecars require the pinned native OTIO SDK");
  if(!range_selected || (preset.format!=OutputFormat::png && preset.format!=OutputFormat::exr && preset.format!=OutputFormat::av1))
    throw std::runtime_error("OpenRV OTIO sidecars require a PNG, OpenEXR or AV1 Timeline/Custom Range");
  if(preset.format==OutputFormat::av1) {
    const auto& av1=preset.av1;
    const bool qualified=(av1.bit_depth==8 || av1.bit_depth==10 || av1.bit_depth==12) &&
        (av1.chroma==core::Av1Chroma::yuv420 || av1.chroma==core::Av1Chroma::yuv422 || av1.chroma==core::Av1Chroma::yuv444);
    if(av1.container!=core::Av1Container::mp4 || !qualified)
      throw std::runtime_error("OpenRV OTIO AV1 sidecars require MP4 8-bit, 10-bit or 12-bit 4:2:0, 4:2:2 or 4:4:4");
  }
  (void)output_frame_count(range);
  if(range.start<0 && preset.format!=OutputFormat::av1)
    throw std::runtime_error("OpenRV OTIO image sequences require nonnegative frame numbers");
  if(range.start<0 && range.start%range.step!=0)
    throw std::runtime_error("OpenRV OTIO negative movie Start must be divisible by Step");
  if(preset.format!=OutputFormat::av1 && range.step!=1)
    throw std::runtime_error("OpenRV OTIO image-sequence sidecars currently require Step 1");
}
void add_output_sidecar(OutputBatch& job,std::size_t first_file,const std::filesystem::path& prefix) {
  if(first_file>=job.files.size()) throw std::runtime_error("OTIO sidecar requires a captured shot");
  const auto& first=job.files[first_file];
  const bool movie=first.snapshot.preset.format==OutputFormat::av1;
  validate_otio_sidecar(first.snapshot.preset,bool(first.sequence_source)||movie,first.sequence_range);
  const auto count=movie?1u:output_frame_count(first.sequence_range);
  if(job.files.size()-first_file!=count) throw std::runtime_error("OTIO sidecar must contain exactly one shot");
  auto path=prefix; path+=".otio";
  for(const auto& sidecar:job.sidecars) if(sidecar.result.destination.lexically_normal()==path.lexically_normal())
    throw std::runtime_error("Render settings resolve to the same OTIO sidecar; choose distinct names or folders");
  job.sidecars.push_back({first_file,count,prefix,{path,"Pending",{}},false});
}
void OutputBatch::publish_sidecars(std::stop_token stop) {
  for(auto& sidecar:sidecars) {
    if(sidecar.published) continue;
    auto& result=sidecar.result;
    try {
      if(stop.stop_requested()) throw std::runtime_error("Render cancelled; no OTIO sidecar published");
      if(sidecar.first_file>=files.size() || sidecar.file_count>files.size()-sidecar.first_file)
        throw std::runtime_error("OTIO captured shot is incomplete");
      const auto& first=files[sidecar.first_file];
      const bool movie=first.snapshot.preset.format==OutputFormat::av1;
      validate_otio_sidecar(first.snapshot.preset,bool(first.sequence_source)||movie,first.sequence_range);
      const auto frame_count=output_frame_count(first.sequence_range);
      if(sidecar.file_count!=(movie?1u:frame_count))
        throw std::runtime_error("OTIO captured range is incomplete");
      for(std::size_t i=0;i<sidecar.file_count;++i) {
        const auto& file=files[sidecar.first_file+i];
        if(file.skipped) throw std::runtime_error("Existing media was skipped (unverified); no OTIO sidecar published");
        if(!file.published || !file.failure.empty())
          throw std::runtime_error("Shot did not finish verified media publication; no OTIO sidecar published");
        const auto frame=first.sequence_range.start+static_cast<std::int32_t>(i);
        if(!movie && (file.sequence_source!=first.sequence_source || file.snapshot.frame!=frame ||
            file.output_path()!=output_frame_filename(sidecar.prefix,frame,first.snapshot.preset.format)))
          throw std::runtime_error("Collision-renamed or irregular image sequence cannot be represented by this OpenRV profile");
        if(!std::filesystem::is_regular_file(file.output_path()))
          throw std::runtime_error("Published media is missing; no OTIO sidecar published");
      }
#if VECTO_HAS_OTIO
      const auto& captured=movie?first.snapshot:*first.sequence_source;
      const auto& board=*captured.document.find_artboard(captured.artboard);
      const auto utf8=[](const std::filesystem::path& path) {
        const auto text=path.generic_u8string(); return std::string(reinterpret_cast<const char*>(text.data()),text.size());
      };
      const auto absolute=std::filesystem::absolute(sidecar.prefix).lexically_normal();
      const otio::RenderedShot shot{board.name+" / "+captured.render_setting_name,first.sequence_range.start,
          first.sequence_range.step,frame_count,captured.document.timeline(captured.artboard).fps,
          captured.artboard.text(),captured.render_setting.text(),captured.source_revision};
      const auto text=movie?otio::serialize_movie(shot,utf8(std::filesystem::absolute(first.output_path()).lexically_normal()),
              captured.preset.av1.bit_depth,captured.preset.av1.chroma):
          otio::serialize_sequence(shot,utf8(absolute.parent_path())+"/",utf8(absolute.filename())+"_",
              "."+std::string(core::output_format_name(captured.preset.format)));
      publish_output(result.destination,{reinterpret_cast<const std::uint8_t*>(text.data()),text.size()},stop,first.overwrite);
      sidecar.published=true;
      result.state="Completed"; result.diagnostic.clear();
#endif
    } catch(const std::exception& error) {
      result.state=stop.stop_requested()?"Cancelled":"Failed"; result.diagnostic=error.what();
    }
  }
}
} // namespace vecto::application
