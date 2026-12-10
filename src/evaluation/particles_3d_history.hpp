#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include <memory>
#include <optional>
#include <vector>

namespace vecto::core {
// Per-tick schedule state that lets a later frame continue a retained history.
struct Particle3DTickState final {
  long double next_cursor{};  // Canonical start of the following tick.
  std::uint32_t runs_end{};   // Runs of this and earlier ticks.
  std::uint32_t maximum{};    // Largest sampled Maximum so far.
  std::size_t payload{};      // Admitted force, coordinate and motion bytes so far.
};
// A simulation input history evaluated from one document. It stays valid while
// every node, track and timeline it reads compares equal; later frames then
// share its ticks and append only their own.
struct Particle3DHistory final {
  std::shared_ptr<const Document> source;
  std::uint64_t serial{};  // Unique per history; extensions keep it (Particle3DFrame::history).
  Uuid owner;
  std::vector<Uuid> inputs;  // Nodes the history reads, in collection order.
  double simulation_start{};
  SpatialPoint origin;
  std::vector<Uuid> groups, emitters;
  ChunkedHistory<Particle3DForceTick> ticks;
  ChunkedHistory<Particle3DRun> runs;
  ChunkedHistory<Particle3DTickState> states;
};
// Nodes whose values the history of `owner` reads: the system subtree, ancestry,
// Alembic proxy references and every Force with its ancestry.
[[nodiscard]] std::vector<Uuid> particle_3d_history_inputs(const Document&, const Uuid& owner);
// The document to evaluate history from: `authored` unless a read node carries an
// evaluation-derived value this frame (graph, pose or physics writes, or a solved
// rig/constraint mapping on `current`), which keeps the current-frame values.
[[nodiscard]] const Document& particle_3d_history_document(const Document& current, const Uuid& owner,
    const Particle3DHistorySource& source);
// A retained history for the same inputs, or nullopt.
[[nodiscard]] std::optional<Particle3DHistory> find_particle_3d_history(const Document&, const Uuid& owner,
    const std::vector<Uuid>& inputs, double simulation_start);
// Retains `history` when it extends or replaces the retained one for its owner.
void retain_particle_3d_history(Particle3DHistory history);
// Drops every retained history and Sprite capture; the next frames evaluate from their start.
void forget_particle_3d_histories();
struct Particle3DShapeContext;
// The artwork of the Sprite object `sprite` as particle_3d_sprite_source captures it from
// `current`, or the retained capture when every node it reads (its subtree, references and
// ancestry), its artboard, timeline and their tracks compare equal: at any frame for still
// artwork, at `context.frame` for animated or time-driven artwork. Unchanged artwork so keeps
// one Particle3DSprite across evaluations, and the drawn particle images that compare it.
[[nodiscard]] std::shared_ptr<const Particle3DSprite> particle_3d_retained_sprite(const Document& current,
    const Uuid& sprite, const Particle3DShapeContext& context);
} // namespace vecto::core
