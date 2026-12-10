#pragma once
// API-030 (docs/slices/API-030-audio-fx.md): resolves untrusted ID text to the audio clips, FX Chains (Audio FX tags),
// effects, Curve Probes and effect Field layers of a document without interning it.
#include "vecto/core/audio_fx.hpp"
#include "vecto/core/document.hpp"

#include <optional>
#include <string_view>
#include <unordered_map>

namespace vecto::core {
enum class AudioComponent { clip, chain, effect, probe, layer };
struct AudioRef final {
  AudioComponent component{AudioComponent::clip};
  Uuid owner, chain, effect, item;  // item: the probe or Field layer
  Uuid definition;                  // chains, effects and layers: the shared definition
};

class AudioIndex final {
 public:
  explicit AudioIndex(const Document& document);
  // Clips with audio, then their chains, effects (and layers) and probes. An effect of a linked definition resolves
  // through the first clip (in document order) that can edit it.
  [[nodiscard]] std::optional<AudioRef> find(std::string_view id) const;
  [[nodiscard]] bool node(std::string_view id) const { return nodes_.contains(id); }

 private:
  std::unordered_map<std::string_view, AudioRef> refs_;
  std::unordered_map<std::string_view, Uuid> nodes_;
};

// An unlocked audio clip, as ImageCommands' Audio FX commands require.
[[nodiscard]] bool audio_clip_editable(const Document& document, const Uuid& clip);
}  // namespace vecto::core
