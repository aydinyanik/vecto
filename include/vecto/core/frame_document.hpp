#pragma once

#include "vecto/core/document.hpp"

#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace vecto::core {
struct EvalContext;

// A sampled frame snapshot: authored intent with one frame's sampled values
// applied. Callers read it; they never edit, commit or serialize it. Copy-on-write
// stores keep it cheap: only stores holding sampled owners detach from the source.
class FrameDocument final {
 public:
  [[nodiscard]] const Document& document() const& noexcept { return document_; }
  [[nodiscard]] const Document& operator*() const& noexcept { return document_; }
  [[nodiscard]] const Document* operator->() const noexcept { return &document_; }
  operator const Document&() const& noexcept { return document_; }
  // A temporary's snapshot would dangle; name the frame first.
  const Document& document() const&& = delete;
  const Document& operator*() const&& = delete;
  operator const Document&() const&& = delete;
  // Releases the snapshot as a disposable evaluation input that the caller may
  // adjust (physics and clone setup). Never publish it as authored state.
  [[nodiscard]] Document scratch() && noexcept { return std::move(document_); }

 private:
  explicit FrameDocument(Document document) noexcept : document_(std::move(document)) {}
  Document document_;
  friend FrameDocument sampled_document_at_frame(
      const Document&, double, std::uint64_t, const std::vector<Uuid>&, bool, const EvalContext*);
  friend FrameDocument sampled_owners_at_frame(const Document&, double, std::span<const Uuid>);
};

// Produces a disposable sampled snapshot. Source tracks and base values are
// retained; sampled values are applied only to the returned frame.
// `outer` reaches the node graphs (a motion probe's shutter centre for Track Samples).
[[nodiscard]] FrameDocument sampled_document_at_frame(
    const Document& document, double frame, std::uint64_t evaluation_revision,
    const std::vector<Uuid>& changed_owners, bool evolve_noise = false, const EvalContext* outer = nullptr);

// Samples only `owners`' animation tracks and swatch links: the animation inputs a published frame
// shows for those owners (it restores graph-written values and evolved noise offsets to them). Runs
// no node graph or other evaluation stage, and costs what those owners' tracks cost. Edit commands
// read a few owners' current values with it instead of waiting for an evaluation.
[[nodiscard]] FrameDocument sampled_owners_at_frame(
    const Document& document, double frame, std::span<const Uuid> owners);

}  // namespace vecto::core
