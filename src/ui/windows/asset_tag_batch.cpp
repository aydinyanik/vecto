#include "asset_tag_controller.hpp"
#include "asset_tag_download.hpp"
#include "product_dialog.hpp"
#include "ui_theme.hpp"
#include "vecto/core/playback_cache.hpp"
#include <QtCore/QFileInfo>
#include <QtCore/QTimer>
#include <QtWidgets/QDialog>
#include <algorithm>
#include <chrono>
#include <limits>

namespace vecto::ui::windows {

void AssetTagController::tag_selection() {
  if (review_dialog_) { review_dialog_->raise(); review_dialog_->activateWindow(); return; }
  if (batch_progress_) { batch_progress_->raise(); return; }
  auto assets = selection_();
  if (assets.empty() || (busy_ && busy_())) return;
  if (dialog_) dialog_->hide();
  const auto directory = custom_.isEmpty() ? storage_ + "/siglip2-base-q4" : custom_;
  if (!loaded_ && (!tag_runtime_installed(storage_) || !QFileInfo::exists(directory + "/model.json"))) {
    std::vector<QString> errors(assets.size());
    for (std::size_t i = 0; i < assets.size(); ++i) if (assets[i].tagging.suggestions.empty())
      errors[i] = "Install or choose a model in Assets → AI to generate suggestions.";
    show_review(std::move(assets), std::move(errors));
    return;
  }
  if (assets.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) return;
  batch_.emplace();
  batch_->assets = std::move(assets);
  batch_->errors.resize(batch_->assets.size());
  timer_->setInterval(25);
  auto* progress = new ProgressDialog(owner_, "Generate AI Tags", "Preparing AI suggestions…");
  batch_progress_ = progress;
  progress->setObjectName("AssetTagBatchProgress");
  progress->set_range(0, static_cast<int>(batch_->assets.size()));
  progress->set_value(0);
  progress->set_cancel_handler([this] { cancel_batch(); });
  progress->show();
  // An explicit selection takes priority over an unrelated background scan.
  if (task_ && future_.valid()) {
    std::lock_guard lock(task_->mutex);
    if (task_->phase == "Analysing asset") task_->stop.request_stop();
  }
  refresh_review_theme(); refresh_dialog();
}

void AssetTagController::cancel_batch() {
  if (batch_) {
    if (batch_->loading && task_) { task_->cancelled.store(true); task_->stop.request_stop(); }
    for (auto& job : batch_->jobs) {
      job.task->cancelled.store(true); job.task->stop.request_stop();
      retiring_.push_back(std::move(job));
    }
  }
  batch_.reset();
  timer_->setInterval(200);
  if (batch_progress_) {
    batch_progress_->hide(); batch_progress_->deleteLater(); batch_progress_ = nullptr;
  }
}

void AssetTagController::finish_batch_asset(std::size_t index, Result result) {
  publish(result);
  batch_->errors[index] = result.error;
  if (result.error.isEmpty()) {
    try { batch_->assets[index] = library_.tagged_asset(batch_->assets[index].id); }
    catch (const std::exception& exception) { batch_->errors[index] = QString::fromUtf8(exception.what()); }
  }
  ++batch_->completed;
}

void AssetTagController::pump_batch() {
  // The shared CPU queue owns execution. Keep one job per usable core in flight
  // and reuse one thread-safe CPU session rather than loading a model per worker.
  for (auto it = batch_->jobs.begin(); it != batch_->jobs.end();) {
    if (it->future.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) { ++it; continue; }
    auto job = std::move(*it);
    it = batch_->jobs.erase(it);
    if (job.task->stop.stop_requested()) batch_->retry.push_back(job.index);
    else finish_batch_asset(job.index, job.future.get());
  }
  if (batch_progress_) batch_progress_->set_value(static_cast<int>(batch_->completed));
  if (batch_->completed == batch_->assets.size()) {
    auto assets = std::move(batch_->assets);
    auto errors = std::move(batch_->errors);
    cancel_batch();
    show_review(std::move(assets), std::move(errors));
    return;
  }
  // An explicit batch yields only to real-time document work (playback, drags,
  // text entry). Ordinary clicks, keys and scrolling must not discard inferences.
  if (document_busy_ && document_busy_()) {
    for (auto& job : batch_->jobs) job.task->stop.request_stop();
    return;
  }
  if (!loaded_) {
    batch_->loading = true;
    use_model(custom_.isEmpty() ? storage_ + "/siglip2-base-q4" : custom_);
    return;
  }
  // Inference saturates each core's vector units, so SMT siblings add contention
  // rather than throughput: run about one session per physical core.
  const auto workers = core::PlaybackCache::instance().worker_limit();
  const auto limit = std::max<std::size_t>(std::min(8U, workers), workers / 2);
  while (batch_->jobs.size() < limit && (!batch_->retry.empty() || batch_->next < batch_->assets.size())) {
    std::size_t index{};
    if (!batch_->retry.empty()) { index = batch_->retry.back(); batch_->retry.pop_back(); }
    else index = batch_->next++;
    const auto& asset = batch_->assets[index];
    if (!asset.available) {
      Result result; result.error = "Asset is unavailable";
      finish_batch_asset(index, std::move(result)); continue;
    }
    auto task = std::make_shared<Task>();
    auto promise = std::make_shared<std::promise<Result>>();
    batch_->jobs.push_back({index, task, promise->get_future()});
    core::PlaybackCache::instance().enqueue([asset, loaded = loaded_, task, promise]() mutable {
      Result result;
      try { result = analyse(asset, loaded, task); }
      catch (const std::exception& error) { result.error = QString::fromUtf8(error.what()); }
      loaded.reset();
      promise->set_value(std::move(result));
    });
  }
  if (batch_progress_) batch_progress_->set_label_text(QString("Analysed %1 of %2 · up to %3 CPU workers")
      .arg(batch_->completed).arg(batch_->assets.size()).arg(limit));
}

void AssetTagController::refresh_review_theme() {
  // The batch progress dialog keeps its own shared dialog styling.
  if (auto* dialog = review_dialog_.data()) {
    dialog->setPalette(product_palette());
    const auto style = product_theme();
    if (dialog->styleSheet() != style) dialog->setStyleSheet(style);
  }
}

}  // namespace vecto::ui::windows
