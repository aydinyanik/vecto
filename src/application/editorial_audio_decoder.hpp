#pragma once
#include <filesystem>
#include <memory>
#include <stop_token>
namespace vecto::core { struct SoundAudioData; }
namespace vecto::application {
// Metadata plus a factory for bounded readers; no full-source PCM is retained.
std::shared_ptr<const core::SoundAudioData> open_editorial_audio_stream(
    const std::filesystem::path&, bool picture_origin, bool* has_audio, std::stop_token);
}
