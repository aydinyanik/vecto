#pragma once
#include "vecto/core/audio_fx.hpp"
#include <iosfwd>
#include <optional>
#include <functional>
namespace vecto::core {
struct Json;
using WriteAudioFields = std::function<void(const AudioEffect&)>;
using ReadAudioFields = std::function<bool(const Json&, AudioEffect&)>;
void write_audio_fx(std::ostream&, const std::optional<AudioFxChain>&, const WriteAudioFields&);
[[nodiscard]] bool read_audio_fx(const Json&, std::optional<AudioFxChain>&, std::string& error, const ReadAudioFields&);
void write_audio_probes(std::ostream&, std::span<const AudioCurveProbe>, const std::function<std::string(std::string_view)>& escape);
[[nodiscard]] bool read_audio_probes(const Json&, std::vector<AudioCurveProbe>&, std::string& error);
}
