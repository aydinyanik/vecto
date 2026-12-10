#include "artboard_audio_properties.hpp"
#include "vecto/core/artboard_audio.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include <array>

namespace vecto::core {
bool Document::set_artboard_audio_output(const Uuid& id, ArtboardAudioOutput value) {
  if (!valid_artboard_audio(value)) return false;
  auto* board = mutable_find<ArtboardIntent>(id);
  if (!board) return false;
  if (board->audio_output == value) return true;
  board->audio_output = value;
  mark_changed({id}, false);
  return true;
}
std::optional<AnimationValue> artboard_audio_default(std::string_view property) noexcept {
  if (property == kArtboardAudioLimiter) return ArtboardAudioOutput{}.limiter;
  if (property == kArtboardAudioCeiling) return ArtboardAudioOutput{}.ceiling_db;
  return {};
}
namespace {
template<auto Member>
constexpr AuthoredProperty property(std::string_view id, AnimationValueType type, double low, double high) {
  AuthoredProperty p{id, type, low, high, true, type == AnimationValueType::boolean};
  p.read = [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* board = document.find_artboard(owner);
    return board ? std::optional<AnimationValue>{board->audio_output.*Member} : std::nullopt;
  };
  p.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    const auto* board = document.find_artboard(owner);
    if (!board) return false;
    auto output = board->audio_output;
    output.*Member = std::get<std::remove_cvref_t<decltype(output.*Member)>>(value);
    return document.set_artboard_audio_output(owner, output);
  };
  return p;
}
constexpr std::array properties{
    property<&ArtboardAudioOutput::limiter>(kArtboardAudioLimiter, AnimationValueType::boolean, 0, 1),
    property<&ArtboardAudioOutput::ceiling_db>(kArtboardAudioCeiling, AnimationValueType::number,
        kArtboardAudioCeilingMin, kArtboardAudioCeilingMax)};
}
std::span<const AuthoredProperty> artboard_audio_properties() noexcept { return properties; }
} // namespace vecto::core
