#include "vecto/application/video_media.hpp"
#include "vecto/application/recording.hpp"
#include <filesystem>
#include <stdexcept>

namespace vecto::application {
core::ImageIntent prepare_video_media(const core::ImageIntent& intent, std::stop_token stop, bool defer_audio) {
  if (intent.locator.find("://") != std::string::npos || intent.locator.starts_with("file:"))
    throw std::runtime_error("Remote media is not retrieved; relink a local source");
  if (core::is_editorial_audio(intent)) return open_editorial_audio(intent, stop);
  if (intent.video && intent.video->editorial && intent.video->editorial->sequence)
    return open_image_sequence(intent, stop);
  auto prepared = open_recorded_video(std::filesystem::path(std::u8string(intent.locator.begin(), intent.locator.end())), stop);
  if (intent.video) {
    prepared.video->start_seconds = intent.video->start_seconds;
    prepared.video->source_in = intent.video->source_in; prepared.video->source_out = intent.video->source_out;
    prepared.video->retime = intent.video->retime;
    prepared.video->embedded_audio = intent.video->embedded_audio;
    if (intent.video->editorial) prepared.video->editorial = intent.video->editorial;
    if (prepared.video->editorial) prepared.video->editorial->missing_reference = false;
    if (!core::valid_image(prepared)) throw std::runtime_error("Replacement media does not cover the edited source range");
  }
  prepare_video_audio(prepared, stop, defer_audio);
  return prepared;
}
} // namespace vecto::application
