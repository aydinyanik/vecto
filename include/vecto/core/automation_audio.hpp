#pragma once
// API-030 Audio FX (docs/slices/API-030-audio-fx.md): a side-effect free describe of the Audio FX tags (FX Chains),
// their ordered effect stacks with parameter base values and Field layers, and the Curve Probes of explicit audio
// clips; one ImageCommands command per edit (the Object Manager's FX Chain/effect rows and menus, the Audio FX,
// Curve Probe and Fields tabs) with explicit IDs as the command's selection context.
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/effector_field_intent.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kAudioTargets = 64, kAudioDescribedClips = 64;

// One authored member of an effect kind (or a Curve Probe), from the shared property registry and the scrub table.
struct AudioMemberSpec final {
  std::string member, label, units;
  AnimationValueType type{AnimationValueType::number};
  double minimum{}, maximum{};
  std::optional<double> default_value;
  bool step{};
  std::span<const std::string_view> choices;  // labels of an integer mode member, by value
};
struct AudioKindSpec final {
  std::string token, label;
  std::vector<AudioMemberSpec> members;
};
// The 14 effect kinds of the FX menu, in menu order, and the Curve Probe members.
[[nodiscard]] const std::vector<AudioKindSpec>& automation_audio_kinds();
[[nodiscard]] const std::vector<AudioMemberSpec>& automation_audio_probe_members();

struct AudioValueView final {
  std::string member;
  AnimationValue value;
  bool keyed{};
};
struct AudioEffectView final {
  std::string id, kind, label;
  bool enabled{};
  std::vector<AudioValueView> values;  // authored base of every member of the kind, "enabled" first
  std::vector<FieldAssignment> fields; // the effect's Field layers (definition-owned)
  std::vector<std::vector<std::string>> field_keyed;  // per layer: keyed members
};
struct AudioChainView final {
  std::string id, definition, name;  // the Audio FX tag, its shared definition
  bool enabled{}, enabled_keyed{};
  std::vector<std::string> linked;  // other clips sharing the definition
  std::vector<AudioEffectView> effects;  // signal order
};
struct AudioProbeView final {
  std::string id, name;
  std::optional<std::string> curve, beat_source;
  std::vector<AudioValueView> values;
};
struct AudioClipView final {
  std::string id, name;
  bool editorial_audio{}, locked{};  // an editorial audio clip (else a video with sound)
  std::vector<AudioChainView> chains;  // tag (signal) order
  std::vector<AudioProbeView> probes;
};
struct AudioDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<AudioClipView> clips;
  bool truncated{};
  AutomationState state;
};

enum class AudioEditKind {
  add_chain, remove_chains, rename_chain, make_unique, transfer_chain,
  add_effect, remove_effects, duplicate_effects, move_effects, transfer_effect, set, preset,
  add_probe, remove_probes, rename_probes, reorder_probes, duplicate_probes, probe_curve, probe_beat_source,
  add_field, remove_fields
};
struct AudioEditRequest final {
  AudioEditKind kind{AudioEditKind::add_chain};
  std::vector<std::string> targets;  // clips, chains, effects, probes or Field layers, by kind
  std::string effect_kind;           // add_effect: a kind token
  std::string member;                // set
  AnimationValue value;              // set: a number, integer, Boolean or a mode member's choice label
  std::string name;                  // rename_chain / rename_probes
  std::string destination;           // transfer_chain: a clip; transfer_effect: a chain
  std::string before;                // transfer_*: insert before this chain/effect (empty: the end)
  bool copy{}, linked{};             // transfer_chain (linked copy) / transfer_effect (copy)
  int direction{};                   // move_effects: -1 up, 1 down
  std::int64_t position{};           // reorder_probes
  std::string reference;             // probe_curve / probe_beat_source (empty: clear)
  std::string parameter, field;      // add_field
  std::string preset;                // preset: a Chorus preset name
};
struct AudioEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<std::string> created;  // new chains, effects, probes or Field layers
  std::optional<Uuid> destination_owner;  // transfer_effect: resolved destination clip
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};
}  // namespace vecto::core
