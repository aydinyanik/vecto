#pragma once
#include "vecto/core/editor_types.hpp"
#include "vecto/core/fx_bake.hpp"
#include <QtCore/QString>
#include <cstdint>
#include <memory>
#include <vector>

class QObject;

namespace vecto::core { struct EditorServices; struct EffectSelection; }

namespace vecto::ui::windows {
// Stored-frame state of one Baker over its frame range, against the live document.
struct FxBakeSummary final {
  std::size_t baked{}, stale{}, missing{};
  std::uint64_t disk_bytes{};
  bool running{};
  std::size_t done{}, total{};
  QString message;  // last stop reason or failure; empty while it went fine
};
enum class FxBakeFrameState : std::uint8_t { missing, baked, stale };

// FX Baker background baking (docs/features/fx-baker.md). Frames are evaluated with
// the Output pipeline at Final quality on one bake thread, in frame order so temporal
// FX decode each media frame once, captured on the bake thread's own GPU context and
// written to the bake store. The canvas never waits on it.
class FxBakeJobs final {
 public:
  enum class Mode : std::uint8_t { bake, rebake_stale };
  static FxBakeJobs& instance();
  FxBakeJobs(const FxBakeJobs&) = delete;
  FxBakeJobs& operator=(const FxBakeJobs&) = delete;
  // UI thread. Bakes the selected Baker on every owner of its Style. Bake: its range's
  // missing and stale frames; rebake_stale: every stored frame that is stale. Returns
  // an error message, or empty when work started or nothing needed baking. `queued` (optional) receives the
  // number of frames queued.
  QString start(core::EditorServices&, const core::EffectSelection&, Mode, std::size_t* queued = nullptr);
  void cancel(const core::EffectSelection&);
  // Removes the Baker's stored frames (not undoable), cancelling its bake first.
  void clear(core::EditorServices&, const core::EffectSelection&);
  // The selected Baker's frame folder (its owners' shared document folder when its Style
  // has several owners), or empty without a cache location.
  [[nodiscard]] QString folder(const core::EditorServices&, const core::EffectSelection&);
  [[nodiscard]] FxBakeSummary summary(const core::EditorServices&, const core::EffectSelection&);
  // Frame states of the Baker on its first owner, for the timeline strip.
  [[nodiscard]] std::vector<std::pair<std::int64_t, FxBakeFrameState>> frame_states(
      const core::EditorServices&, const core::EffectSelection&);
  // UI thread: Auto Re-bake bakes stale frames after two idle seconds. The watch ends
  // with `lifetime`, which must not outlive the editor; a later call starts it again.
  void watch(core::EditorServices&, QObject& lifetime);
  // Advances on progress and store changes, for refreshing displays.
  [[nodiscard]] std::uint64_t generation() const;

 private:
  FxBakeJobs();
  ~FxBakeJobs();
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto::ui::windows
