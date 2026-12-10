#include "storyboard_voice_media.hpp"

#include "vecto/core/image_intent.hpp"
#ifdef VECTO_VIDEO_MEDIA
#include "vecto/application/video_media.hpp"
#endif

#include <stdexcept>
#include <string>

namespace vecto::ui::windows {

std::shared_ptr<const core::ImageIntent> open_voice_clip(const std::filesystem::path& wav, std::stop_token stop) {
#ifdef VECTO_VIDEO_MEDIA
  core::ImageIntent intent;
  const auto text = wav.generic_u8string();
  intent.locator.assign(text.begin(), text.end());
  return std::make_shared<const core::ImageIntent>(application::open_editorial_audio(intent, stop));
#else
  (void)wav;
  (void)stop;
  throw std::runtime_error("Voice-over needs audio support, which this build does not have");
#endif
}

}  // namespace vecto::ui::windows
