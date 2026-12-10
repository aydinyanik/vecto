// The desktop's calibration clip opener (TRACK-004 T4b): a video file decoded through the linked video
// media (the same reader footage uses), without placing it in the document.
#include "calibration_clip_opener.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/video_intent.hpp"
#ifdef VECTO_VIDEO_MEDIA
#include "vecto/application/video_media.hpp"
#endif
#include <stdexcept>

namespace vecto::ui::windows {
void install_calibration_clip_opener() {
#ifdef VECTO_VIDEO_MEDIA
  calibration_clip_opener() = [](const std::filesystem::path& path, std::stop_token stop) {
    core::ImageIntent intent;
    const auto text = path.u8string();
    intent.locator.assign(text.begin(), text.end());
    auto prepared = application::prepare_video_media(intent, stop);
    if (!prepared.video || !prepared.video_source || !(prepared.video->frames_per_second > 0))
      throw std::runtime_error("The file is not a video Vecto can decode");
    core::LensCalibrationClip clip;
    clip.source = std::move(prepared.video_source);
    clip.fps = prepared.video->frames_per_second;
    clip.begin = prepared.video->source_in;
    clip.end = core::video_source_out(*prepared.video);
    clip.name = path.filename().string();
    return clip;
  };
#endif
}
} // namespace vecto::ui::windows
