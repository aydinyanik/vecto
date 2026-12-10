// GAME-041: the Export Game Character window's part of the Game Preview tab
// (game_character_preview_page.hpp). Fit Corrections runs the full export (fit on, nothing written)
// as the window's one export job, with its progress bar and Cancel. A fitted or exported result is
// kept for the unchanged document, the character and the rows left out, so Export publishes it
// without fitting again, and its preview (corrections included) replaces the tab's own one.
#include "game_character_export_window.hpp"

#include "game_character_preview_page.hpp"
#include "lottie_rasterizer.hpp"
#include "vecto/application/game_character_preview.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QTimer>
#include <QtWidgets/QLabel>

namespace vecto::ui::windows {

std::shared_ptr<const application::GameCharacterExport> GameCharacterExportWindow::kept_export(
    const ExportedPlan& key) const {
  if (!kept_ || !kept_->result) return nullptr;
  const auto& kept = kept_->key;
  if (kept.revision != key.revision || kept.root != key.root || kept.excluded != key.excluded) return nullptr;
  return kept_->result;
}

// Worker thread: measures the export's preview and hands both to the window (queued, so it arrives
// before the job's own finish). A kept result was handed over when it was made.
void GameCharacterExportWindow::hand_over_export(QPointer<GameCharacterExportWindow> window,
                                                 const application::GameCharacterExport& result,
                                                 std::shared_ptr<application::GameCharacterPreviewScenes> scenes,
                                                 ExportedPlan key, bool kept, std::stop_token stop) {
  if (kept || !result.files) return;
  std::shared_ptr<application::GameCharacterPreview> preview;
  try {
    if (result.reference) preview = application::GameCharacterPreview::build(result, std::move(scenes), stop);
  } catch (const std::exception&) {
    preview.reset();  // the preview tab keeps its own export; the files are unaffected
  }
  auto shared = std::make_shared<const application::GameCharacterExport>(result);
  QMetaObject::invokeMethod(qApp, [window, key = std::move(key), shared = std::move(shared),
                                   preview = std::move(preview)]() mutable {
    if (window) window->keep_export(std::move(key), std::move(shared), std::move(preview));
  }, Qt::QueuedConnection);
}

void GameCharacterExportWindow::keep_export(ExportedPlan key, std::shared_ptr<const application::GameCharacterExport> result,
                                            std::shared_ptr<application::GameCharacterPreview> preview) {
  if (!result) return;
  key.plan = result->plan;
  exported_ = key;  // GAME-040: the fit's drift and corrections stay the report
  kept_ = KeptExport{key, std::move(result)};
  if (preview) preview_->set_fitted(key.revision, key.root, key.excluded, std::move(preview));
}

void GameCharacterExportWindow::start_fit() {
  if (state_ == State::running) return;
  check();
  if (!plan_.exportable()) return;
  application::GameCharacterSnapshot snapshot;
  try {
    snapshot = application::capture_game_character(editor_, character());
  } catch (const std::exception& failure) {
    status_->setText(QString::fromUtf8(failure.what()));
    return;
  }
  snapshot.excluded = excluded_;
  snapshot.rasterizer = lottie_rasterizer();
  // GAME-013/040: the fit reports where it is; the timer shows it (show_fit_progress), here in the preview.
  fit_state_ = std::make_shared<FitState>();
  snapshot.fit_progress = [state = fit_state_](const application::GameCharacterFitProgress& progress) {
    const std::scoped_lock lock(state->mutex);
    state->progress = progress;
  };
  auto scenes = application::collect_game_character_preview_scenes(snapshot);
  ExportedPlan key{editor_.session.document().mutation_revision(), character(), excluded_, {}};
  fitting_ = true;
  set_state(State::running);
  preview_->set_running(true, status_->text());
  if (worker_.joinable()) worker_.join();
  worker_ = std::jthread([self = QPointer<GameCharacterExportWindow>(this), snapshot = std::move(snapshot),
                          scenes = std::move(scenes), key = std::move(key)](std::stop_token stop) mutable {
    QString failure;
    try {
      const auto result = application::export_game_character(std::move(snapshot), stop);
      if (stop.stop_requested()) failure = QStringLiteral("Export cancelled.");
      else if (!result.files) failure = QStringLiteral("Refused rows block the export; change them or leave them out.");
      else hand_over_export(self, result, std::move(scenes), std::move(key), false, stop);
    } catch (const std::exception& error) {
      failure = stop.stop_requested() ? QStringLiteral("Export cancelled.") : QString::fromUtf8(error.what());
    }
    QMetaObject::invokeMethod(qApp, [self, failure] {
      if (self) self->finish_fit(failure);
    }, Qt::QueuedConnection);
  });
}

void GameCharacterExportWindow::finish_fit(QString failure) {
  fitting_ = false;
  state_ = State::checked;
  check();  // the kept fit's plan (drift, corrections) becomes the report
  preview_->set_running(false);
  if (!failure.isEmpty()) status_->setText(failure);
}

}  // namespace vecto::ui::windows
