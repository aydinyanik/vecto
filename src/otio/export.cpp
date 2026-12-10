#include "vecto/otio/export.hpp"
#include <opentimelineio/clip.h>
#include <opentimelineio/externalReference.h>
#include <opentimelineio/imageSequenceReference.h>
#include <opentimelineio/timeline.h>
#include <opentimelineio/track.h>
#include <cmath>
#include <stdexcept>

namespace vecto::otio {
namespace sdk = opentimelineio::OPENTIMELINEIO_VERSION;
namespace {
sdk::TimeRange source_range(const RenderedShot& shot,int media_start) {
  if(!std::isfinite(shot.fps) || shot.fps<=0 || shot.frame_count==0 ||
      shot.frame_count>1000 || shot.frame_step<=0)
    throw std::runtime_error("Invalid OpenRV rendered-shot delivery");
  const auto rate=shot.fps/shot.frame_step;
  return {sdk::RationalTime(media_start,rate),sdk::RationalTime(shot.frame_count,rate)};
}
std::string serialize(const RenderedShot& shot,sdk::MediaReference* media,const std::string& profile) {
  const auto range=media->available_range();
  const sdk::AnyDictionary metadata{{"vecto",sdk::AnyDictionary{
      {"artboard",shot.artboard},{"render_setting",shot.render_setting},
      {"source_revision",std::to_string(shot.revision)},
      {"scene_start",std::int64_t(shot.first_frame)},
      {"scene_fps",shot.fps},{"frame_step",std::int64_t(shot.frame_step)},
      {"receiver_profile",profile}}}};
  sdk::SerializableObject::Retainer<sdk::Clip> clip(new sdk::Clip(shot.name,media,range,metadata));
  sdk::SerializableObject::Retainer<sdk::Track> track(new sdk::Track("Video"));
  // One rate throughout the delivered timeline avoids OpenRV's mixed-rate EDL
  // arithmetic. Rescale the origin, retaining its exact scene-time meaning even
  // when it falls between delivery frames; metadata retains original numbering.
  sdk::SerializableObject::Retainer<sdk::Timeline> timeline(
      new sdk::Timeline(shot.name,sdk::RationalTime(double(shot.first_frame)/shot.frame_step,
          shot.fps/shot.frame_step),metadata));
  sdk::ErrorStatus error;
  if(!track->append_child(clip,&error) || !timeline->tracks()->append_child(track,&error))
    throw std::runtime_error("OTIO timeline assembly failed: "+error.details);
  auto text=timeline->to_json_string(&error);
  if(sdk::is_error(error) || text.empty()) throw std::runtime_error("OTIO serialization failed: "+error.details);
  return text;
}
}
std::string serialize_sequence(const RenderedShot& shot,const std::string& directory,
    const std::string& prefix,const std::string& suffix) {
  if(directory.empty() || prefix.empty() || (suffix!=".png" && suffix!=".exr") || shot.frame_step!=1 || shot.first_frame<0)
    throw std::runtime_error("Invalid OpenRV image-sequence delivery");
  sdk::SerializableObject::Retainer<sdk::ImageSequenceReference> media(
      new sdk::ImageSequenceReference(directory,prefix,suffix,shot.first_frame,1,shot.fps,4,
          sdk::ImageSequenceReference::MissingFramePolicy::error,source_range(shot,0)));
  return serialize(shot,media,"OpenRV image sequence / Step 1");
}
std::string serialize_movie(const RenderedShot& shot,const std::string& path,unsigned bit_depth,core::Av1Chroma chroma) {
  const bool qualified=(bit_depth==8 || bit_depth==10 || bit_depth==12) &&
      (chroma==core::Av1Chroma::yuv420 || chroma==core::Av1Chroma::yuv422 || chroma==core::Av1Chroma::yuv444);
  if(!path.ends_with(".mp4") || !qualified || shot.frame_step<=0 ||
      (shot.first_frame<0 && shot.first_frame%shot.frame_step!=0))
    throw std::runtime_error("Invalid OpenRV AV1 movie delivery");
  // OpenRV's movie decoder numbers its first frame 1; the OTIO reader does not
  // normalize a zero-origin trim. Keep this media origin separate from scene time.
  sdk::SerializableObject::Retainer<sdk::ExternalReference> media(new sdk::ExternalReference(path,source_range(shot,1)));
  return serialize(shot,media,"OpenRV AV1 MP4 "+std::to_string(bit_depth)+"-bit "+
      (chroma==core::Av1Chroma::yuv444?"4:4:4":chroma==core::Av1Chroma::yuv422?"4:2:2":"4:2:0")+" / Step "+std::to_string(shot.frame_step));
}
} // namespace vecto::otio
