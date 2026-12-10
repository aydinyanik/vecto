#pragma once
// Spring, Delay and Spring Chain constraint tags (docs/features/constraints.md 4.5,
// CON-006; painting-and-animation.md section 10, Stage 9): the secondary-motion system.
// Each tag's incoming pose is a pure function of time, sampled from the owners'
// dependency closure (their tracks, targets, ancestors, chain Bones and Strength
// Fields) with these tags passing through. Tags run in cascade levels: a tag whose
// closure reaches another one's owner (or that sits below it in the same stack)
// samples its incoming pose with that tag's result applied, so hair under a springy
// head follows the head's lag. Delay reads its own incoming pose at time - delay.
// Spring and Spring Chain integrate on a fixed step from their artboard's playback
// start (tags on boards with different FPS or playback ranges keep separate histories), at rest there (after a Pre-roll, or where a playback cycle ends for Loop), so playback,
// seeking, scrubbing, bake and export follow one trajectory. The results are offsets
// of the incoming pose that the frame pass applies by Strength.
//
// History: resumable states every few frames (a bounded checkpoint budget) and a
// sequential cursor. Edits outside the closure keep it. Key edits inside it resume
// from the last checkpoint before the first frame they can change, once a re-sample
// there matches; any other edit inside it resets it.
#include "constraint_spring_chain.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_pass.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

namespace vecto::core {
class Document;

class ConstraintSecondaryMotion final {
 public:
  // The offsets of every Spring, Delay and Spring Chain tag of `authored` at `frame`.
  [[nodiscard]] std::vector<ConstraintSecondaryOffset> offsets(const Document& authored, double frame);
  // Adds each tag's note to the frame pass's states: history samples run no node graph,
  // so a graph that moves a node of the tag's closure is not part of its motion.
  void annotate(std::vector<ConstraintTagState>& states) const;
  [[nodiscard]] std::size_t checkpoints() const noexcept {
    auto count = checkpoints_.size();
    for (const auto& history : clocks_) count += history->checkpoints();
    return count;
  }
  [[nodiscard]] std::uint64_t samples() const noexcept {
    auto count = samples_;
    for (const auto& history : clocks_) count += history->samples();
    return count;
  }

  // A tag's clock: its artboard's FPS and playback range.
  struct Clock final {
    double fps{30};
    std::int64_t start{}, end{};
    friend bool operator==(const Clock&, const Clock&) = default;
  };

  // One channel set: position x/y, rotation (unwrapped degrees), scale x/y.
  using Channels = std::array<double, 5>;
  struct SpringState final {
    Channels position{}, velocity{};
    Channels target{};  // the incoming pose at the state's frame (unwrapped rotation)
    bool rested{};      // false until a valid sample started the spring at rest
  };
  struct Sample final {
    Channels pose{};  // incoming world pose; rotation in (-180, 180]
    bool valid{};
    ConstraintTagSettings settings;
    ConstraintChannels channels;
    SpringChainPose chain;  // Spring Chain
  };
  // One tag's resumable state (Spring or Spring Chain; Delay has none).
  struct State final {
    SpringState spring;
    SpringChainState chain;
  };

  struct Tag final {
    Uuid owner, id;
    ObjectConstraintKind kind{};
    friend bool operator==(const Tag&, const Tag&) = default;
  };

 private:
  struct Checkpoint final {
    std::int64_t frame{};
    std::vector<State> states;  // one per tag in tags_ order (Delays unused)
    std::uint64_t base{};       // hash of the frame's incoming poses without history results
  };
  // Per tag: a Spring Chain's Bones and its owner's dependency closure; and their union.
  struct Structure final {
    std::vector<std::vector<Uuid>> bones;
    std::vector<std::unordered_set<Uuid>> closures;
    std::vector<Uuid> closure;
    std::vector<std::string> notes;  // per tag: what its history leaves out
  };
  [[nodiscard]] Structure structure(const Document&) const;
  // offsets() for the tags on clock_ (every history tag unless filtered_).
  [[nodiscard]] std::vector<ConstraintSecondaryOffset> offsets_on(const Document& authored, double frame);
  [[nodiscard]] std::vector<Tag> clock_tags(const Document&) const;
  void reset(const Document&);
  // Whether the history still holds for `document`; adopts its revision when it does.
  [[nodiscard]] bool keep(const Document&);
  [[nodiscard]] std::vector<Sample> sample(const Document&, double frame,
                                           std::span<const ConstraintSecondaryOffset> upstream);
  // The states at the playback start: at rest, after Pre-roll and the Loop cycles.
  [[nodiscard]] std::vector<State> start_states(const Document&, std::uint64_t& base);
  // Steps `states` to `frame` over `seconds` (0 keeps them), level by level, and returns
  // every tag's result there. `delays` also evaluates Delays no later level reads.
  std::vector<ConstraintSecondaryOffset> advance(const Document&, std::vector<State>&, double frame, double seconds,
                                                 bool delays, std::uint64_t* base);
  void remember(std::int64_t frame, const std::vector<State>&, std::uint64_t base);
  [[nodiscard]] bool has_state() const noexcept;

  Clock clock_;
  bool filtered_{};  // a per-clock history: only the tags whose artboard runs on clock_
  // Used instead of this one's own state while the tags' clocks differ.
  std::vector<std::unique_ptr<ConstraintSecondaryMotion>> clocks_;
  std::vector<Tag> tags_;
  std::vector<std::vector<Uuid>> bones_;  // per tag: a Spring Chain's Bones, root first
  std::vector<std::size_t> levels_;       // per tag: its cascade level
  std::size_t level_count_{};
  std::vector<Uuid> owners_, closure_;
  std::vector<std::string> notes_;  // per tag: what its history leaves out (Structure::notes)
  std::vector<AnimationTrack> tracks_;  // the closure's tracks at revision_
  bool loop_{};                         // a tag starts from one playback cycle
  Uuid document_id_;
  std::uint64_t revision_{};
  double fps_{};
  std::int64_t start_{}, end_{};
  std::vector<Checkpoint> checkpoints_;  // ascending frames
  std::int64_t interval_{8};
  // The sequential cursor: the states at `cursor_frame_`.
  std::optional<std::int64_t> cursor_frame_;
  std::vector<State> cursor_;
  std::uint64_t samples_{};
};

// Starts each channel of a spring at rest on `sample`.
void rest_spring(ConstraintSecondaryMotion::SpringState&, const ConstraintSecondaryMotion::Sample&) noexcept;
// Advances one spring over `seconds` toward a target moving linearly from the state's
// target to `to` (whose Spring settings and channels apply), on substeps of at most
// 1/240 s. Limits clip the deviation and its outward relative velocity.
void advance_spring(ConstraintSecondaryMotion::SpringState&, const ConstraintSecondaryMotion::Sample& to,
                    double seconds) noexcept;
// The earliest frame whose sampled values the change from `before` to `after` (tracks
// of the same owners) can alter: two keys before the first changed one, with hold
// extrapolation before the first key. Empty when the tracks are equal or the change
// reaches every frame (added, removed or re-set tracks, an early key).
[[nodiscard]] std::optional<double> earliest_changed_frame(const std::vector<AnimationTrack>& before,
                                                           const std::vector<AnimationTrack>& after);
}  // namespace vecto::core
