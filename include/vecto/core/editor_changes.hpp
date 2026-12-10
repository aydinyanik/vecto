#pragma once

#include "vecto/core/appearance.hpp"
#include "vecto/core/audio_fx.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/point_selection_tag.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace vecto::core {

class Editor;
struct PropertyBinding;

// What changed in an editor between two takes of one EditorChangeTracker.
// Value changes are identified by descriptor (the compiled PropertyBinding):
// value_changed compares the authored value before and after, so a consumer
// asks only about the values it shows.
class EditorChangeSet final {
 public:
  // Everything changed: the first take, a new, opened or closed document.
  bool reset{};
  // Nodes were added, removed, reparented, reordered or changed kind.
  bool topology{};
  // The authored document changed (any mutation revision).
  bool document{};
  // The selected objects or the primary.
  bool selection{};
  // The selected effect or point selection tag.
  bool subselection{};
  bool active_artboard{};
  // The current frame, which changes sampled values.
  bool time{};

  [[nodiscard]] bool empty() const noexcept {
    return !reset && !topology && !document && !selection && !subselection && !active_artboard && !time;
  }
  // Whether the change log names this owner; true when the owners are unknown
  // (reset, undo, redo, or a gap the bounded change log no longer covers).
  [[nodiscard]] bool owner_changed(const Uuid& owner) const;
  // Changed owners, newest first; nullopt when unknown.
  [[nodiscard]] const std::optional<std::vector<Uuid>>& owners() const noexcept { return owners_; }
  // The document changed in a way the owners do not cover: a mutation that
  // named no nodes (artboards, swatches, shared roles), or unknown owners.
  [[nodiscard]] bool unattributed() const noexcept { return document && (!owners_ || unattributed_); }
  // The authored documents before and after the changes; empty unless
  // `document` is set. Copy-on-write snapshots that share storage.
  [[nodiscard]] const Document& before() const noexcept { return before_; }
  [[nodiscard]] const Document& after() const noexcept { return after_; }
  // Whether the authored value of `binding` on `owner` differs, including
  // appearing or disappearing. Always true on reset.
  [[nodiscard]] bool value_changed(const PropertyBinding& binding, const Uuid& owner) const;

 private:
  friend class EditorChangeTracker;
  std::optional<std::vector<Uuid>> owners_;
  bool unattributed_{};
  Document before_{false};
  Document after_{false};
};

// A consumer's cursor over editor changes. Each consumer keeps its own, so a
// panel that skips an update still sees every change since it last synced.
// Holds copy-on-write snapshots of the document, which share storage.
class EditorChangeTracker final {
 public:
  // Changes since the previous take; the first take is a reset.
  [[nodiscard]] EditorChangeSet take(const EditorServices& editor);
  // The changes take would report, without moving the cursor.
  [[nodiscard]] EditorChangeSet peek(const EditorServices& editor) const;
  // The next take reports a reset.
  void invalidate() noexcept { taken_ = false; }

 private:
  bool taken_{};
  Document document_{false};
  std::uint64_t session_{};
  std::uint64_t restore_{};
  std::vector<Uuid> selection_;
  std::optional<Uuid> primary_;
  std::optional<EffectSelection> selected_effect_;
  std::optional<GraphNodeSelection> graph_nodes_;
  std::vector<AudioFxSelection> audio_fx_;
  std::optional<PointSelectionTagRef> point_tag_;
  std::vector<Uuid> constraint_tags_;
  Uuid artboard_;
  std::int32_t frame_{};
};

}  // namespace vecto::core
