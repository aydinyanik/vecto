#pragma once

// The mixer (GAME-030, runtime/spec/format.md section 12): numbered tracks, each with a
// current action, a queue, loop, time scale, weight and an additive flag; per-pair
// crossfade times; and a driven mode in which the caller supplies the layers and the
// mixer only evaluates. Every Instance owns one (Instance::mixer()). While the mixer is
// active, Instance::pose() takes the sampled local values from it instead of the single
// action of Instance::set_action().
//
// The mixer is runtime state only: nothing of it is stored in the character file.
//
// Allocation: play(), queue(), set_mix() and set_driven() may allocate when a track, a
// queue, the crossfade table or the driven list grows. advance() and posing do not.

#include "vecto_runtime/character.hpp"
// GAME-031: event firing
#include "vecto_runtime/events.hpp"

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace vecto_runtime {

class Instance;

// A mix time of kTableMix takes the crossfade table's time for the pair (the default
// mix time when the pair has no entry).
inline constexpr double kTableMix = -1.0;

// Tracks 0 to kMaxTracks - 1 exist.
inline constexpr std::uint32_t kMaxTracks = 64;

// At most this many actions blend on one track at a time; starting another drops the
// oldest of them.
inline constexpr std::uint32_t kMaxFading = 8;

// One layer of driven mode: the caller sets the time itself.
struct DrivenLayer {
  std::uint32_t action = kNone;
  double time = 0;  // seconds from the action's start; wraps or clamps like a track
  double weight = 1;
  bool additive = false;
};

class Mixer final {
 public:
  Mixer() = default;
  explicit Mixer(const Character& character);

  // --- Crossfade table --------------------------------------------------------------
  // Mix time in seconds when no pair entry applies. Starts at 0 (no crossfade).
  void set_default_mix(double seconds) noexcept;
  double default_mix() const noexcept {
    return default_mix_;
  }
  // Mix time from one action to another (kNone: from or to the empty track). A
  // negative time removes the entry.
  void set_mix(std::uint32_t from, std::uint32_t to, double seconds);
  bool set_mix(std::string_view from, std::string_view to, double seconds);
  double mix_time(std::uint32_t from, std::uint32_t to) const noexcept;

  // --- Tracks -----------------------------------------------------------------------
  // Starts `action` on `track` now, from its beginning, crossfading from what the track
  // shows over `mix` seconds (kTableMix: the table's time). Clears the track's queue.
  // kNone fades the track out to the tracks below it. False for an unknown action or a
  // track outside [0, kMaxTracks).
  bool play(std::uint32_t track, std::uint32_t action, double mix = kTableMix);
  bool play(std::uint32_t track, std::string_view action, double mix = kTableMix);
  // Appends `action` to the track's queue: it starts when the action before it ends (a
  // one-shot reaching its end, a looping action finishing its current cycle), and on an
  // empty track at once.
  bool queue(std::uint32_t track, std::uint32_t action, double mix = kTableMix);
  bool queue(std::uint32_t track, std::string_view action, double mix = kTableMix);
  // Empties the queue and fades the track out over `mix` seconds (0: at once).
  void clear_track(std::uint32_t track, double mix = 0) noexcept;
  // Empties every track and leaves driven mode. The crossfade table stays.
  void clear() noexcept;

  // Track settings. Setting one creates the track. Weight is clamped to [0, 1].
  void set_track_weight(std::uint32_t track, double weight);
  void set_track_time_scale(std::uint32_t track, double scale);
  void set_track_additive(std::uint32_t track, bool additive);
  // Loop of the track's current action; play() and queued actions start with the
  // action's own Loop.
  void set_track_loop(std::uint32_t track, bool loop) noexcept;
  // Play position of the track's current action, in seconds.
  void set_track_time(std::uint32_t track, double seconds) noexcept;

  std::uint32_t track_count() const noexcept {
    return static_cast<std::uint32_t>(tracks_.size());
  }
  double track_weight(std::uint32_t track) const noexcept;
  double track_time_scale(std::uint32_t track) const noexcept;
  bool track_additive(std::uint32_t track) const noexcept;
  bool track_loop(std::uint32_t track) const noexcept;
  // Current action of the track, or kNone.
  std::uint32_t track_action(std::uint32_t track) const noexcept;
  double track_time(std::uint32_t track) const noexcept;
  // Play position in action frames (unbounded, before wrapping or clamping).
  double track_frame(std::uint32_t track) const noexcept;
  std::uint32_t track_queue_size(std::uint32_t track) const noexcept;

  // Advances every track by `seconds` times its time scale: positions, crossfades and
  // queues. Does not allocate.
  void advance(double seconds) noexcept;

  // --- Driven mode ------------------------------------------------------------------
  // Replaces the tracks by these layers, applied in order, until clear_driven() or
  // clear(). Layers with an unknown action are skipped.
  void set_driven(std::span<const DrivenLayer> layers);
  void clear_driven() noexcept;
  bool driven() const noexcept {
    return driven_;
  }

  // True when posing takes its values from the mixer: driven mode, or a track that
  // shows an action or is fading one out.
  bool active() const noexcept;

  // --- Events (GAME-031, spec section 13) ---------------------------------------------
  // advance() fires the event keys the tracks' positions pass into events(); the caller
  // drains it (events().clear()). An entry fires while its weight (track weight times its
  // crossfade share) is at least the threshold, which is clamped to [0, 1]; default 0.5.
  void set_event_threshold(double threshold) noexcept;
  double event_threshold() const noexcept {
    return event_threshold_;
  }
  EventBuffer& events() noexcept {
    return events_;
  }
  const EventBuffer& events() const noexcept {
    return events_;
  }

 private:
  friend class Instance;

  struct Entry {
    std::uint32_t action = kNone;
    bool loop = false;
    double position = 0;  // action frames, unbounded
    double mix = 0;       // seconds of the crossfade into this entry
    double elapsed = 0;   // seconds since the entry started
  };
  struct Queued {
    std::uint32_t action = kNone;
    double mix = kTableMix;
  };
  struct Track {
    // Oldest first; back() is the current entry. Capacity kMaxFading, reserved once.
    std::vector<Entry> chain;
    std::vector<Queued> queue;
    double weight = 1;
    double time_scale = 1;
    bool additive = false;
  };
  struct MixEntry {
    std::uint32_t from;
    std::uint32_t to;
    double seconds;
  };

  Track* track_at(std::uint32_t track);
  const Track* find_track(std::uint32_t track) const noexcept;
  Entry start_entry(std::uint32_t action, double mix) const noexcept;
  void push_entry(Track& track, const Entry& entry) noexcept;
  void advance_track(Track& track, double seconds) noexcept;
  void step_entry(Entry& entry, double seconds) const noexcept;

  // Posing (called by Instance::pose after the setup values are in place).
  void apply(Instance& instance) noexcept;
  void apply_layer(Instance& instance, std::span<const Entry> chain, double weight, bool additive) noexcept;
  std::uint32_t slot_of(const TrackRecord& track) const noexcept;
  double read_value(const Instance& instance, std::uint32_t slot) const noexcept;
  void write_value(Instance& instance, std::uint32_t slot, double value) const noexcept;
  bool step_slot(std::uint32_t slot) const noexcept;
  bool additive_slot(std::uint32_t slot) const noexcept;

  // GAME-031: fires the events of every entry of `track` that moved from `before[i]`
  // (positions before the step, oldest first), weighted by its crossfade share; and of an
  // entry that just started at 0 (from_start).
  void fire_chain_events(const Track& track, const double* before) noexcept;
  void fire_started_entry(const Track& track) noexcept;
  double event_threshold_ = 0.5;
  EventBuffer events_;

  const Character* character_ = nullptr;
  double default_mix_ = 0;
  std::vector<MixEntry> table_;
  std::vector<Track> tracks_;
  bool driven_ = false;
  std::vector<DrivenLayer> driven_layers_;
  std::vector<Entry> driven_entries_;

  // Scratch for posing, sized once per character: one value per (node, channel) and
  // (slot, channel).
  std::vector<double> base_;
  std::vector<double> value_;
  std::vector<double> sample_;
  std::vector<std::uint32_t> touched_mark_;
  std::vector<std::uint32_t> sample_mark_;
  std::vector<std::uint32_t> touched_;
  std::uint32_t stamp_ = 0;
};

}  // namespace vecto_runtime
