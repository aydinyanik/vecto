#include "asset_tag_controller.hpp"
#include "asset_tag_download.hpp"
#include "file_thumbnails.hpp"
#include "vecto/core/playback_cache.hpp"
#include "../tablet_input.hpp"
#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QEvent>
#include <QtCore/QFileInfo>
#include <QtCore/QSettings>
#include <QtCore/QTimer>
#include <QtWidgets/QApplication>
#include <QtWidgets/QDialog>
#include <algorithm>
#include <chrono>
#include <stdexcept>

namespace vecto::ui::windows {
namespace {
QString text(const std::filesystem::path& path) { return QString::fromStdU16String(path.u16string()); }
QString source_stamp(const application::LibraryAsset& asset) {
  const QFileInfo file(text(asset.file)), preview(text(asset.file.parent_path() / "preview.png"));
  return file.absoluteFilePath() + ':' + QString::number(file.size()) + ':' + QString::number(file.lastModified().toMSecsSinceEpoch()) +
      ':' + QString::number(preview.lastModified().toMSecsSinceEpoch());
}
}  // namespace

AssetTagController::AssetTagController(application::AssetLibrary library, QWidget* parent, Catalog catalog, Selection selection,
    std::function<bool()> busy, std::function<void(const application::LibraryAsset&)> changed, Edit edit, QString storage)
    : QObject(parent), library_(std::move(library)), owner_(parent), catalog_(std::move(catalog)), selection_(std::move(selection)),
      busy_(std::move(busy)), changed_(std::move(changed)), edit_(std::move(edit)), storage_(storage.isEmpty() ? default_tag_storage() : std::move(storage)) {
  preference_ = "assets/ai/" + QString::fromLatin1(QCryptographicHash::hash(text(library_.directory()).toUtf8(), QCryptographicHash::Sha256).toHex()) + '/';
  const QSettings settings;
  custom_ = settings.value(preference_ + "customModel").toString();
  enabled_ = settings.value(preference_ + "enabled", false).toBool();
  want_load_ = enabled_;
  timer_ = new QTimer(this);
  timer_->setInterval(200);
  connect(timer_, &QTimer::timeout, this, &AssetTagController::pump);
  timer_->start();
  qApp->installEventFilter(this);
  activity_.start();
}
AssetTagController::~AssetTagController() {
  qApp->removeEventFilter(this);
  cancel(); // Queued work owns its state; it never calls a destroyed widget.
}
void AssetTagController::save_preferences() {
  QSettings settings;
  settings.setValue(preference_ + "enabled", enabled_);
  settings.setValue(preference_ + "customModel", custom_);
}
void AssetTagController::set_document_busy(std::function<bool()> value) { document_busy_ = std::move(value); }
void AssetTagController::catalog_changed() { cycle_.invalidate(); }
bool AssetTagController::busy() const {
  return (busy_ && busy_()) || (document_busy_ && document_busy_()) || vecto::ui::TabletInput::buttons() != Qt::NoButton ||
      activity_.elapsed() < 1500 || core::PlaybackCache::instance().foreground_busy();
}
bool AssetTagController::eventFilter(QObject*, QEvent* event) {
  // Pen strokes count as activity: drawing tools accept them without mouse events.
  if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::TabletPress ||
      ((event->type() == QEvent::MouseMove || event->type() == QEvent::TabletMove) && vecto::ui::TabletInput::buttons() != Qt::NoButton) ||
      event->type() == QEvent::Wheel || event->type() == QEvent::KeyPress || event->type() == QEvent::TouchBegin) {
    activity_.restart();
    // Interrupt a running inference, retaining its place for the next idle window.
    if (task_ && future_.valid()) {
      std::lock_guard lock(task_->mutex);
      if (task_->phase == "Analysing asset") task_->stop.request_stop();
    }
  }
  if (event->type() == QEvent::ApplicationPaletteChange) { refresh_dialog(); refresh_review_theme(); }
  return false;
}
void AssetTagController::set_enabled(bool value) {
  enabled_ = value;
  if (!value) { cancel(); loaded_.reset(); message_ = "AI suggestions disabled"; }
  else { want_load_ = !loaded_; cycle_.invalidate(); }
  save_preferences(); refresh_dialog();
}
void AssetTagController::cancel() {
  cancel_batch();
  if (task_) { task_->cancelled.store(true); task_->stop.request_stop(); }
  want_load_ = false;
}
void AssetTagController::submit(std::function<Result(const std::shared_ptr<Task>&)> body) {
  if (future_.valid() || !retiring_.empty()) return;
  task_ = std::make_shared<Task>();
  auto promise = std::make_shared<std::promise<Result>>();
  future_ = promise->get_future();
  core::PlaybackCache::instance().enqueue([task = task_, promise, body = std::move(body)] {
    Result result;
    try {
      if (task->stop.stop_requested()) throw std::runtime_error("AI task cancelled");
      result = body(task);
    } catch (const std::exception& error) { result.error = QString::fromUtf8(error.what()); }
    promise->set_value(std::move(result));
  });
  refresh_dialog();
}
void AssetTagController::download(bool builtin) {
  if (future_.valid() || batch_ || !retiring_.empty()) return;
  const auto storage = storage_;
  const auto pending = pending_model_;
  message_ = builtin ? "Downloading optional SigLIP2 and runtime…" : "Downloading optional runtime…";
  submit([storage, builtin, pending](const auto& task) {
    install_tag_components(storage, builtin, task->cancelled, task->stop.get_token(), [task](auto phase, auto done, auto total) {
      std::lock_guard lock(task->mutex); task->phase = std::move(phase); task->done = done; task->total = total;
    });
    Result result; result.kind = "download"; result.directory = builtin ? storage + "/siglip2-base-q4" : pending;
    return result;
  });
}
void AssetTagController::use_model(const QString& directory) {
  if (future_.valid() || !retiring_.empty() || (batch_ && !batch_->jobs.empty())) return;
  pending_model_ = directory;
  if (!tag_runtime_installed(storage_)) {
    message_ = "Custom model selected. Download the optional runtime to validate and use it.";
    refresh_dialog(); return;
  }
  const auto storage = storage_;
  message_ = "Validating and loading model…";
  submit([storage, directory](const auto& task) {
    { std::lock_guard lock(task->mutex); task->phase = "Loading model"; }
    verify_tag_runtime(storage, task->stop.get_token());
    // Installed built-in packages pick up this release's vocabulary and selection settings.
    if (directory == storage + "/siglip2-base-q4" && QFileInfo::exists(directory + "/model.json")) write_builtin_tag_metadata(directory);
    auto loaded = std::make_shared<Loaded>();
    loaded->model = read_asset_tag_model(directory, tag_runtime_library(storage), task->stop.get_token());
    if (task->stop.stop_requested()) throw std::runtime_error("AI task cancelled");
    loaded->engine = std::make_shared<application::ImageTagger>(loaded->model.spec);
    std::vector<float> probe(static_cast<std::size_t>(loaded->model.spec.side) * loaded->model.spec.side * 3);
    (void)loaded->engine->predict(probe, task->stop.get_token());
    Result result; result.kind = "load"; result.loaded = std::move(loaded); result.directory = directory;
    return result;
  });
}
void AssetTagController::infer(application::LibraryAsset asset) {
  const auto loaded = loaded_;
  submit([asset = std::move(asset), loaded](const auto& task) { return analyse(asset, loaded, task); });
}
AssetTagController::Result AssetTagController::analyse(const application::LibraryAsset& asset,
    const std::shared_ptr<Loaded>& loaded, const std::shared_ptr<Task>& task) {
  const auto stamp = source_stamp(asset);
  { std::lock_guard lock(task->mutex); task->phase = "Analysing asset"; }
  const auto stop = task->stop.get_token();
  if (stop.stop_requested()) throw std::runtime_error("AI tagging cancelled");
  Result result; result.kind = "infer"; result.asset = asset.id; result.stamp = stamp;
  const auto before = tag_file_hash(text(asset.file), stop);
  const auto preview = FileThumbnails::load_preview(QFileInfo(text(asset.file)), 512, text(asset.resource_directory), asset.is_provider_icon(), stop);
  if (preview.state != FilePreview::State::ready || preview.image.isNull())
    throw std::runtime_error("No usable image preview for this asset");
  const auto image = tag_source_image(preview.image);
  QCryptographicHash hash(QCryptographicHash::Sha256);
  hash.addData(before);
  hash.addData(QByteArrayView(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes()));
  const auto digest = hash.result().toHex().toStdString();
  if (asset.tagging.source_digest == digest && asset.tagging.model_key == loaded->model.key.toStdString()) return result;
  application::AssetTagging tagging;
  tagging.source_digest = digest; tagging.model_key = loaded->model.key.toStdString(); tagging.model_name = loaded->model.name.toStdString();
  tagging.suggestions = loaded->engine->predict(prepare_tag_pixels(image, loaded->model), stop);
  if (source_stamp(asset) != stamp || tag_file_hash(text(asset.file), stop) != before)
    throw std::runtime_error("Asset changed during analysis; generate its tags again");
  result.tagging = std::move(tagging);
  return result;
}
void AssetTagController::publish(Result& result) {
  if (!result.error.isEmpty() || result.kind != "infer" || !loaded_) return;
  try {
    const auto current = library_.tagged_asset(result.asset);
    if (source_stamp(current) != result.stamp) {
      result.error = "Asset changed during analysis; generate its tags again";
    } else if (result.tagging && result.tagging->model_key == loaded_->model.key.toStdString()) {
      library_.record_tag_suggestions(result.asset, *result.tagging);
      changed_(library_.tagged_asset(result.asset));
    }
  } catch (const std::exception& error) { result.error = QString::fromUtf8(error.what()); }
}
void AssetTagController::finish(Result result) {
  const bool cancelled = task_ && task_->stop.stop_requested();
  const bool interrupted = task_ && !task_->cancelled.load() && cancelled;
  task_.reset();
  if (interrupted && cursor_) --cursor_;
  if (cancelled) {
    refresh_dialog(); return;
  }
  if (!result.error.isEmpty()) {
    message_ = result.error;
    if (!loaded_) { enabled_ = false; save_preferences(); }
  } else if (result.kind == "download") {
    message_ = "Optional download installed";
    if (!result.directory.isEmpty()) { use_model(result.directory); return; }
  } else if (result.kind == "load") {
    loaded_ = std::move(result.loaded); if (!batch_) enabled_ = true; want_load_ = false;
    if (batch_) batch_->loading = false;
    custom_ = result.directory == storage_ + "/siglip2-base-q4" ? QString{} : result.directory;
    pending_model_.clear(); cursor_ = 0; cycle_.invalidate(); save_preferences();
    message_ = loaded_->model.name + " ready · suggestions are reviewed before becoming tags";
  } else if (result.kind == "remove") {
    message_ = "Optional downloads removed";
  } else publish(result);
  if (!result.error.isEmpty()) message_ = result.error;
  if (batch_ && batch_->loading && !result.error.isEmpty()) {
    for (auto& error : batch_->errors) error = result.error;
    batch_->next = batch_->completed = batch_->assets.size();
    batch_->loading = false;
  }
  refresh_dialog();
}
void AssetTagController::pump() {
  std::erase_if(retiring_, [](auto& job) { return job.future.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready; });
  if (!retiring_.empty()) { refresh_dialog(); return; }
  if (future_.valid()) {
    if (future_.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready && !(busy_ && busy_())) finish(future_.get());
    else if (document_busy_ && document_busy_() && task_) {
      std::lock_guard lock(task_->mutex);
      if (task_->phase == "Analysing asset") task_->stop.request_stop();
    }
    if (future_.valid()) { refresh_dialog(); return; }
  }
  if (review_dialog_ || (busy_ && busy_())) return;
  if (batch_) { pump_batch(); return; }
  if (busy()) return;
  if (!enabled_) return;
  if (want_load_) {
    want_load_ = false;
    use_model(custom_.isEmpty() ? storage_ + "/siglip2-base-q4" : custom_);
    return;
  }
  if (!loaded_ || (cycle_.isValid() && cycle_.elapsed() < 60000)) return;
  const auto& catalog = catalog_();
  if (cursor_ >= catalog.size()) { cursor_ = 0; cycle_.start(); return; }
  auto asset = catalog[cursor_++];
  if (asset.available) infer(std::move(asset));
}
}  // namespace vecto::ui::windows
