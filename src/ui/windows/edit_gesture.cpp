#include "edit_gesture.hpp"
#include "vecto/core/effect_commands.hpp"

namespace vecto::ui::windows {

EditGesture::EditGesture(core::EditorServices& editor, Failed failed, Finished finished,
            std::function<void()> closing)
  : editor_(editor), failed_(std::move(failed)), finished_(std::move(finished)),
      closing_(std::move(closing)) {}

EditGesture::operator bool() const noexcept {
  return active_ && editor_.session.transaction_active() &&
      history_revision_ == editor_.session.history_revision() &&
      session_generation_ == editor_.session.document_session_generation();
}

bool EditGesture::stale() const noexcept { return active_ && !static_cast<bool>(*this); }

bool EditGesture::begin(const std::string& label) {
  if (*this) return true;
  release();
  const auto result = targets_ ? editor_.session.begin_target_transaction(label, targets_()) : artboard_ ? editor_.session.begin_artboard_transaction(label)
                                : editor_.session.begin_transaction(label);
  if (!result.ok) { failed_(QString::fromStdString(result.message)); return false; }
  active_ = true;
  history_revision_ = editor_.session.history_revision();
  session_generation_ = editor_.session.document_session_generation();
  return true;
}

const std::vector<core::EffectSelection>& EditGesture::effects() const noexcept { return frozen_; }

bool EditGesture::check(const core::ActionResult& result) {
  if (result.ok) return true;
  cancel();
  failed_(QString::fromStdString(result.message));
  return false;
}

bool EditGesture::submit_effects(const core::EffectProperties& properties) {
  return check(editor_.effects.set_effect_properties(frozen_, properties));
}

bool EditGesture::submit_effects(const core::EffectProperties& properties, std::string label) {
  return check(editor_.effects.set_effect_properties(frozen_, properties, std::move(label)));
}

void EditGesture::commit() { close(true, finished_); }

void EditGesture::cancel() { close(false, finished_); }

void EditGesture::commit(const Finished& done) { close(true, done); }

void EditGesture::cancel(const Finished& done) { close(false, done); }

void EditGesture::release() noexcept { active_ = false; frozen_.clear(); }

void EditGesture::close(bool keep, const Finished& done) {
  if (!active_) return;
  const bool owned = static_cast<bool>(*this);
  active_ = false;
  frozen_.clear();
  if (closing_) closing_();
  // A transaction already closed elsewhere finishes quietly instead of reporting.
  const auto result = !owned || !editor_.session.transaction_active() ? core::ActionResult{true, {}}
      : keep ? editor_.session.commit_transaction() : editor_.session.cancel_transaction();
  if (done) done(result);
}

}  // namespace vecto::ui::windows
