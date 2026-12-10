#pragma once
// Retarget Maps (docs/plans/animation-layers-and-clips.md section 10.2): how one defined
// character's motion plays on another. One map per direction (source -> target), stored with
// the clips in the document. Rig setup, never animated (plan 10.6, item 3).
#include "vecto/core/document_value_types.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
struct AnimationClip;
struct AnimationSource;
struct CharacterDefinition;
struct RigSynonyms;

inline constexpr std::size_t kMaximumRetargetMaps = 1024;
// Source frames one retargeted source may cover; longer sources refuse.
inline constexpr double kMaximumRetargetFrames = 20000.0;

// How a paired chain takes the source's motion.
enum class RetargetTransfer : std::uint8_t {
  rotation,  // each target part takes the source's change from the retarget pose
  // The target chain's IK solves toward the source chain's end, followed in the chain root's
  // space and scaled by the pair's ratio; the source's bend side carries over.
  ik,
  off,  // the chain keeps the target's own animation
};
[[nodiscard]] std::string_view retarget_transfer_name(RetargetTransfer) noexcept;
[[nodiscard]] std::optional<RetargetTransfer> parse_retarget_transfer(std::string_view) noexcept;

// How a paired chain's parts carry the source parts' moves (position channels).
enum class RetargetTranslation : std::uint8_t {
  none,      // the target parts keep their own positions
  scaled,    // the source's move scaled by the pair's ratio
  absolute,  // the source's move at its own size
};
[[nodiscard]] std::string_view retarget_translation_name(RetargetTranslation) noexcept;
[[nodiscard]] std::optional<RetargetTranslation> parse_retarget_translation(std::string_view) noexcept;

// How the root part travels. A map holds the default; a clip may override it.
enum class RootMotion : std::uint8_t {
  absolute,  // where the source's root went
  in_place,  // no horizontal travel; the body still bobs and turns
  relative,  // the source's travel since the clip start, scaled, from where the target stands
};
[[nodiscard]] std::string_view root_motion_name(RootMotion) noexcept;
[[nodiscard]] std::optional<RootMotion> parse_root_motion(std::string_view) noexcept;

enum class RetargetFacing : std::uint8_t {
  same,      // the target faces the way the source does
  opposite,  // root travel and turns are mirrored
};
[[nodiscard]] std::string_view retarget_facing_name(RetargetFacing) noexcept;
[[nodiscard]] std::optional<RetargetFacing> parse_retarget_facing(std::string_view) noexcept;

// One source chain paired with one target chain (chain IDs of the two definitions).
struct RetargetChainPair final {
  Uuid source_chain;
  Uuid target_chain;
  RetargetTransfer transfer{RetargetTransfer::rotation};
  RetargetTranslation translation{RetargetTranslation::scaled};
  // Overrides the measured ratio (target chain length / source chain length).
  std::optional<double> ratio;
  friend bool operator==(const RetargetChainPair&, const RetargetChainPair&) = default;
};

struct RetargetMap final {
  Uuid id;
  Uuid source;  // the source character's root object (its Character Definition's owner)
  Uuid target;  // the target character's root object
  std::vector<RetargetChainPair> pairs;
  // Items marked Skip: source chain IDs, and source or target part IDs left unpaired.
  std::vector<Uuid> skipped;
  // Drawings and controls, which a later slice carries, skipped as one group.
  bool skip_later{};
  RootMotion root_motion{RootMotion::relative};
  RetargetFacing facing{RetargetFacing::same};
  // Overrides the measured size ratio (target size / source size).
  std::optional<double> size_ratio;
  friend bool operator==(const RetargetMap&, const RetargetMap&) = default;
};

// Why a map is invalid in `document`; empty when it is valid. Unpaired items do not make a
// map invalid; they refuse playback (RetargetMapReport::refusal).
[[nodiscard]] std::string retarget_map_problem(const Document&, const RetargetMap&);
[[nodiscard]] const RetargetMap* find_retarget_map(const Document&, const Uuid& id) noexcept;
[[nodiscard]] const RetargetMap* find_retarget_map(const Document&, const Uuid& source, const Uuid& target) noexcept;

// The measured size ratio: target size over source size, from the definitions' size measures
// (rest height for both when the measures differ). 0 when either cannot be measured.
[[nodiscard]] double retarget_measured_size_ratio(const Document&, const CharacterDefinition& source,
                                                  const CharacterDefinition& target);
// The ratio playback uses: the override, otherwise the measured ratio.
[[nodiscard]] double retarget_size_ratio(const Document&, const RetargetMap&);

// One source part driving one target part.
struct RetargetPartLink final {
  Uuid source;
  Uuid target;
  friend bool operator==(const RetargetPartLink&, const RetargetPartLink&) = default;
};

struct RetargetPairReport final {
  RetargetChainPair pair;
  // Each target part and the source part at the same place in the chain: in order when both
  // chains have as many parts, otherwise the source part at the target part's middle (by length).
  std::vector<RetargetPartLink> parts;
  // True when the part counts differ: each target part's turn is read at the same fraction of
  // the chain's length, interpolated, instead of from one source part.
  bool by_fraction{};
  double measured_ratio{};  // target chain length / source chain length, on the artboard
  double ratio{};           // the override, otherwise the measured ratio
  // Target IK Chain tags whose Strength the clip holds at 0 while it plays: the clip carries the
  // solved result (IK transfer solves them while computing, with the target's own settings).
  std::vector<Uuid> held_ik_tags;
  // IK transfer: the target IK Chains the source chain's end drives.
  std::vector<Uuid> driven_ik_tags;
  std::string problem;  // why this pair cannot play (it refuses the map); empty when it can
};

enum class RetargetItemKind : std::uint8_t {
  chain,  // a source chain with no target chain
  part,   // a source part the clip moves outside every paired chain
  later,  // drawings and controls, carried by a later slice
};
[[nodiscard]] std::string_view retarget_item_kind_name(RetargetItemKind) noexcept;

struct RetargetUnpaired final {
  RetargetItemKind kind{RetargetItemKind::part};
  Uuid item;          // chain or part ID; empty for a `later` channel
  std::string name;   // what the row shows
  bool skipped{};
};

struct RetargetMapReport final {
  std::vector<RetargetPairReport> pairs;
  std::vector<RetargetUnpaired> unpaired;
  // Target chains no pair names; they keep the target's own animation and never block.
  std::vector<Uuid> target_only_chains;
  Uuid source_root;  // the parts whose motion moves each character
  Uuid target_root;
  double measured_size_ratio{};
  double size_ratio{};
  std::string problem;   // the map is invalid (retarget_map_problem)
  std::string refusal;   // why Apply and playback refuse; empty when the clip can play
};

// What `map` pairs, leaves unpaired and refuses. With `source`, also the parts and channels that
// source animates outside the paired chains.
[[nodiscard]] RetargetMapReport retarget_map_report(const Document&, const RetargetMap&,
                                                    const AnimationSource* source = nullptr);

// Suggested chain pairs, never applied by themselves: normalised chain names first (synonyms,
// side, index), then side and part count in chain order. Target chains already paired in
// `existing` are left out.
[[nodiscard]] std::vector<RetargetChainPair> suggest_retarget_pairs(const Document&, const RetargetMap& existing,
                                                                    const RigSynonyms&);

// Mirror: every pair whose chains have a mirrored partner on both characters (symmetry pairs of
// their first parts, then side tokens in the chain names) gains the partner pair with the same
// settings. Pairs already present are kept.
[[nodiscard]] RetargetMap mirror_retarget_pairs(const Document&, const RetargetMap&, const RigSynonyms&);
// Make Reverse Map: the other direction with the pairs swapped and the ratio override inverted;
// a new ID, no skips.
[[nodiscard]] RetargetMap reverse_retarget_map(const RetargetMap&);

// The source a clip plays: its own source, or for a clip through a Retarget Map, that source
// retargeted onto the target's parts (computed from the source's solved pose, cached per
// source and map revision, never stored). Null when the clip cannot play; `refusal` says why.
// Without `compute`, a retargeted clip gives only an already computed result.
[[nodiscard]] std::shared_ptr<const AnimationSource> animation_clip_played_source(
    const Document&, const AnimationClip&, std::string* refusal = nullptr, bool compute = true);
// The clip's root motion: its own override, the map's default for a retargeted clip, otherwise
// Absolute.
[[nodiscard]] RootMotion animation_clip_root_motion(const Document&, const AnimationClip&);
// The part whose position channels follow Root Motion: the target's Root part through a map, a
// defined lane character's Root part, otherwise the lane root; empty when none does.
[[nodiscard]] Uuid animation_clip_root_part(const Document&, const AnimationClip&);
// The bindings a retargeted clip plays through: every object of the target character, each
// bound to itself.
[[nodiscard]] std::vector<Uuid> retarget_clip_targets(const Document&, const RetargetMap&);

}  // namespace vecto::core
