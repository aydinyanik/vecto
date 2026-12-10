#pragma once
// API-026 (docs/slices/API-026-rigs-constraints.md): runs desktop commands that act on the selection with explicit
// IDs as their context. The caller's selection state is restored afterwards and written into the recorded step;
// several native steps merge into one; a failure after a recorded step rolls the document and history back.
#include "vecto/core/document_session.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace vecto::core {
class EditorCore;

class AutomationCommandScope final {
 public:
  explicit AutomationCommandScope(EditorCore& editor);
  AutomationCommandScope(const AutomationCommandScope&) = delete;
  AutomationCommandScope& operator=(const AutomationCommandScope&) = delete;

  // The selection (objects, then their selected constraint tags) the next command acts on.
  void context(const std::vector<Uuid>& objects, const std::vector<Uuid>& tags = {});
  // Audio FX commands (API-030): the clips selected with their FX Chain/effect rows as the subselection.
  void audio_context(const std::vector<Uuid>& clips, const std::vector<AudioFxSelection>& rows = {});
  // Point Selection tag commands: one Curve selected with its tag (or its anchors) as the subselection.
  void curve_context(const Uuid& curve, const std::optional<PointSelectionTagRef>& tag,
                     const std::vector<PathComponentRef>& anchors = {});
  struct Outcome final {
    bool recorded{};
    std::string label;
  };
  // Restores the caller's selection. On success merges the steps recorded since construction into one step named
  // `label` (empty keeps the native label); on failure undoes every step recorded since construction.
  // `keep_selection` (success only) keeps the selection the commands left, as creation does (SDK-2a).
  Outcome finish(bool ok, const std::string& label = {}, bool keep_selection = false);

 private:
  EditorCore& editor_;
  SnapshotState caller_;
  std::vector<HistoryEntry> undo_, redo_;
  std::uint64_t history_{}, selection_generation_{};
};
}  // namespace vecto::core
