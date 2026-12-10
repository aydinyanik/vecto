#include "gltf_link_job.hpp"
#include "vecto/core/gltf_source.hpp"
#include "vecto/core/gltf_frame.hpp"
#include "vecto/core/references.hpp"
#include <stdexcept>
namespace vecto::ui::windows {
PreparedImage prepare_gltf_reference(core::ImageIntent intent,bool accept_changes,std::stop_token stop) {
  // Shared across linked-source jobs and retained history revisions. Refusal is
  // transactional; old accepted data remains usable until its owners release it.
  static const core::ResourceBudget source_budget{512ULL<<20};
  if(!core::gltf_rendering_available())throw std::runtime_error("glTF rendering is unavailable in this build; a qualified GPU adapter is required");
  const bool initial=!intent.gltf;
  auto source=core::load_gltf_source(core::reference_file_path(intent.locator),source_budget,stop);
  if(!accept_changes && !intent.digest.empty() && intent.digest!=source->fingerprint)
    throw std::runtime_error("Changed glTF source or dependency; use Update or Relink to accept it");
  if(stop.stop_requested())throw core::GltfImportCancelled{};
  if(initial) {
    intent.gltf.emplace();intent.gltf->scene=std::int64_t(source->default_scene);
    if(source->clips.empty())intent.gltf->clip=-1;
    else {intent.gltf->trim_start=source->clips.front().start;intent.gltf->trim_end=source->clips.front().end;}
    intent.width=1920;intent.height=1080;
  }
  intent.video.reset();intent.video_source.reset();intent.original.reset();intent.streamed=false;
  intent.digest=source->fingerprint;intent.gltf_source=std::move(source);
  if(intent.asset.empty())intent.asset=core::make_uuid_v7();
  intent.input_space=core::ImageInputSpace::linear_srgb;
  intent.interpretation="glTF: linear scene output; sRGB color maps, raw data maps";
  auto pixels=std::make_shared<core::ImagePixels>();
  pixels->interpretation=intent.interpretation;
  const auto& settings=*intent.gltf;const auto& data=*intent.gltf_source;
  if(std::size_t(settings.scene)>=data.scenes.size())pixels->status="Selected glTF scene is missing; choose another scene";
  else if(settings.clip>=0 && std::size_t(settings.clip)>=data.clips.size())pixels->status="Selected glTF animation is missing; choose another animation";
  else if(settings.imported_camera>=0 && (std::size_t(settings.imported_camera)>=data.nodes.size() || !data.nodes[std::size_t(settings.imported_camera)].camera))
    pixels->status="Selected glTF camera is missing; choose another camera";
  else if(!data.warnings.empty())pixels->status=data.warnings.front();
  return {std::move(intent),std::move(pixels)};
}
}
