#pragma once
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QString>

#include <functional>
#include <cstdint>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace vecto::ui::windows {

// One grouped inspector edit: begin opens a single editor transaction, streamed
// submissions preview inside it, and commit/cancel close it exactly once.
// Every editor failure is reported through `failed`; a failed submission cancels
// the whole gesture before reporting. `closing` lets the owner reset its own
// gesture state before the transaction closes; `finished` receives the
// commit/cancel result so the owner can refresh and notify.
class EditGesture final {
 public:
  using Failed = std::function<void(QString)>;
  using Finished = std::function<void(const core::ActionResult&)>;

  EditGesture(core::EditorServices& editor, Failed failed, Finished finished,
              std::function<void()> closing = {});

  explicit operator bool() const noexcept;
  // History ended this gesture; owners can retire composite-widget drafts.
  bool stale() const noexcept;

  // Opens the gesture; an open gesture continues only while its transaction does.
  bool begin(const std::string& label);
  // Gestures of the active artboard's own settings (Artboard Manager pages) open an
  // artboard transaction, which needs no selection.
  void set_artboard_scope(bool artboard) noexcept { artboard_ = artboard; }
  void set_targets(std::function<std::vector<core::Uuid>()> targets) { targets_ = std::move(targets); }

  // Effect form: freezes the selection of `resolve()`'s targets (each with a
  // `.selection`) for the whole gesture; no targets means no gesture.
  template <class Resolve>
  bool begin_effects(const std::string& label, Resolve&& resolve) {
    if (*this) return true;
    const auto& targets = resolve();
    if (std::begin(targets) == std::end(targets) || !begin(label)) return false;
    frozen_.clear();
    for (const auto& target : targets) frozen_.push_back(target.selection);
    return true;
  }
  [[nodiscard]] const std::vector<core::EffectSelection>& effects() const noexcept;

  // Accepts a successful edit; a failed one cancels the gesture, then reports.
  bool check(const core::ActionResult& result);
  bool submit_effects(const core::EffectProperties& properties);
  bool submit_effects(const core::EffectProperties& properties, std::string label);

  void commit();
  void cancel();
  // Closing forms whose result goes to `done` instead of the shared `finished`.
  void commit(const Finished& done);
  void cancel(const Finished& done);
  // Forgets a gesture whose transaction another owner (history, navigation)
  // already closed, without running `closing`/`finished`.
  void release() noexcept;

 private:
  void close(bool keep, const Finished& done);

  core::EditorServices& editor_;
  Failed failed_;
  Finished finished_;
  std::function<void()> closing_;
  std::vector<core::EffectSelection> frozen_;
  bool active_{};
  bool artboard_{};
  std::function<std::vector<core::Uuid>()> targets_;
  std::uint64_t history_revision_{}, session_generation_{};
};

}  // namespace vecto::ui::windows
