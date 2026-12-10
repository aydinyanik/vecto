#pragma once
#include "vecto/core/image_intent.hpp"
#include <stop_token>

namespace vecto::application {
// Worker-only preparation. Preserves structural timing and authored placement.
core::ImageIntent prepare_video_media(const core::ImageIntent&, std::stop_token = {}, bool defer_audio = false);
core::ImageIntent open_image_sequence(const core::ImageIntent&, std::stop_token = {});
core::ImageIntent open_editorial_audio(const core::ImageIntent&, std::stop_token = {});
void prepare_video_audio(core::ImageIntent&, std::stop_token = {}, bool defer = false);
} // namespace vecto::application
