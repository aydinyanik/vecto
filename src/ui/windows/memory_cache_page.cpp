#include "memory_cache_page.hpp"
#include "vecto/core/fx_bake.hpp"
#include "attribute_help.hpp"
#include "file_browser_dialog.hpp"
#include "../numeric_field.hpp"
#include <QtCore/QTimer>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <atomic>

namespace vecto::ui::windows {
namespace {
constexpr double gib = double(1ULL << 30), mib = double(1ULL << 20);
QString amount(std::uint64_t bytes) { return QStringLiteral("%1 GiB").arg(double(bytes) / gib, 0, 'f', 2); }
}
struct MemoryCachePage::Apply { std::atomic<bool> done{}; QString error; };
MemoryCachePage::MemoryCachePage(QWidget* parent, std::function<std::uint64_t()> current_document) : QWidget(parent) {
  initialize_playback_cache_preferences();
  setObjectName(QStringLiteral("MemoryCachePage"));
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 8, 8); layout->setSpacing(12);
  auto* heading = new QLabel(QStringLiteral("Memory & Cache"), this); heading->setObjectName("SettingsHeading"); layout->addWidget(heading);
  auto* help = new QLabel(QStringLiteral("One playback cache budget shared by every document. Cached images exclude selection and tool overlays. Export quality is independent."), this);
  help->setWordWrap(true); layout->addWidget(help);
  mode_ = new QComboBox(this); mode_->setObjectName("PlaybackCacheMode"); mode_->setAccessibleName("Playback cache mode");
  mode_->addItems({QStringLiteral("Off"), QStringLiteral("Vectors + Effects"), QStringLiteral("Full Frames")}); layout->addWidget(mode_);
  const auto memory_row = [&](QString label, QString unit, double max, QCheckBox*& automatic, ui::ScrubbableDoubleSpinBox*& value) {
    auto* row = new QHBoxLayout; automatic = new QCheckBox(label + QStringLiteral(" — Auto"), this);
    value = new ui::ScrubbableDoubleSpinBox(this); value->setAccessibleName(label + QStringLiteral(" limit"));
    value->setObjectName(label.startsWith("RAM") ? "PlaybackCacheRamLimit" : "PlaybackCacheGpuLimit");
    value->setRange(unit == " GiB" ? 0.015625 : 16.0, max); value->setDecimals(unit == " GiB" ? 3 : 0);
    value->setSuffix(unit); value->setSingleStep(unit == " GiB" ? 0.25 : 64.0); value->setDefaultValue(unit == " GiB" ? 1.0 : 256.0);
    row->addWidget(automatic); row->addWidget(value, 1); layout->addLayout(row);
  };
  memory_row("RAM", " GiB", 1024, ram_auto_, ram_);
  memory_row("GPU (estimate)", " MiB", 1048576, gpu_auto_, gpu_);
  usage_ = new QLabel(this); usage_->setWordWrap(true); usage_->setAccessibleName("Playback cache memory usage"); layout->addWidget(usage_);
  disk_ = new QCheckBox(QStringLiteral("Enable disk cache"), this); disk_->setObjectName("PlaybackCacheDiskEnabled"); layout->addWidget(disk_);
  auto* disk_help = new QLabel(QStringLiteral("Locations are used in order before evicting older files. Lossless effect/full-frame images are session-local; vectors stay in RAM."), this);
  disk_help->setWordWrap(true); layout->addWidget(disk_help);
  locations_ = new QListWidget(this); locations_->setObjectName("PlaybackCacheLocations"); locations_->setAccessibleName("Ordered disk cache locations");
  locations_->setMinimumHeight(90); layout->addWidget(locations_);
  auto* row = new QHBoxLayout;
  const auto button = [&](QString text, std::function<void()> action) {
    auto* result = new QPushButton(text, this); result->setAutoDefault(false); row->addWidget(result);
    connect(result, &QPushButton::clicked, this, std::move(action)); return result;
  };
  button("Add…", [this] {
    const auto path = run_file_browser(this, {.mode = FileBrowserMode::folder, .title = QStringLiteral("Add playback cache location")});
    if (path.isEmpty()) return; roots_.push_back({path.toStdString(), 16ULL << 30}); rebuild_locations(int(roots_.size()) - 1); if (changed) changed();
  });
  button("Browse…", [this] {
    const int i = locations_->currentRow(); if (i < 0) return;
    const auto path = run_file_browser(this, {.mode = FileBrowserMode::folder, .title = QStringLiteral("Choose playback cache location"),
        .current_path = QString::fromStdString(roots_[i].path)});
    if (path.isEmpty()) return; roots_[i].path = path.toStdString(); rebuild_locations(i); if (changed) changed();
  });
  button("↑", [this] { const int i = locations_->currentRow(); if (i > 0) { std::swap(roots_[i], roots_[i-1]); rebuild_locations(i-1); if (changed) changed(); } })->setAccessibleName("Move cache location up");
  button("↓", [this] { const int i = locations_->currentRow(); if (i >= 0 && i+1 < int(roots_.size())) { std::swap(roots_[i], roots_[i+1]); rebuild_locations(i+1); if (changed) changed(); } })->setAccessibleName("Move cache location down");
  button("Remove", [this] { const int i = locations_->currentRow(); if (i >= 0) { roots_.erase(roots_.begin()+i); rebuild_locations(std::max(0, i-1)); if (changed) changed(); } });
  layout->addLayout(row);
  quota_ = new ui::ScrubbableDoubleSpinBox(this); quota_->setObjectName("PlaybackCacheDiskQuota"); quota_->setAccessibleName("Selected cache location quota");
  quota_->setPrefix("Quota"); quota_->setRange(0.015625, 65536); quota_->setDecimals(3); quota_->setSuffix(" GiB"); quota_->setSingleStep(1); quota_->setDefaultValue(16);
  layout->addWidget(quota_); location_usage_ = new QLabel(this); location_usage_->setWordWrap(true); layout->addWidget(location_usage_);
  bake_usage_ = new QLabel(this); bake_usage_->setWordWrap(true); bake_usage_->setObjectName("MemoryCacheFxBakeUsage");
  bake_usage_->setAccessibleName("FX Baker disk usage"); bind_attribute_help(bake_usage_, QStringLiteral("MemoryCacheFxBakeUsage"));
  layout->addWidget(bake_usage_);
  row = new QHBoxLayout;
  button("Clear all RAM / GPU", [] { core::PlaybackCache::instance().clear(); });
  button("Clear selected disk", [this] {
    const int i = locations_->currentRow(); if (i < 0) return; const auto path = roots_[i].path;
    core::PlaybackCache::instance().enqueue([path] { core::PlaybackCache::instance().clear_disk(path); }, true);
  });
  button("Clear all disk", [] { core::PlaybackCache::instance().enqueue([] { core::PlaybackCache::instance().clear_disk(); }, true); });
  layout->addLayout(row);
  row = new QHBoxLayout;
  if (current_document) button("Clear current document", [current_document] {
    if (const auto id = current_document()) core::PlaybackCache::instance().clear(id);
  });
  button("Restore defaults", [this] { load(default_playback_cache_preferences()); if (changed) changed(); });
  layout->addLayout(row);
  message_ = new QLabel(QStringLiteral("Clearing is immediate. Removing a location or restoring defaults does not delete files."), this);
  message_->setWordWrap(true); layout->addWidget(message_); layout->addStretch();
  connect(mode_, &QComboBox::currentIndexChanged, this, [this] { if (!loading_ && changed) changed(); });
  for (auto* box : {ram_auto_, gpu_auto_, disk_}) connect(box, &QCheckBox::toggled, this, [this] {
    ram_->setEnabled(!ram_auto_->isChecked()); gpu_->setEnabled(!gpu_auto_->isChecked()); if (!loading_ && changed) changed();
  });
  for (auto* value : {ram_, gpu_}) connect(value, &QDoubleSpinBox::valueChanged, this, [this] { if (!loading_ && changed) changed(); });
  connect(quota_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    const int i = locations_->currentRow(); if (!loading_ && i >= 0) { roots_[i].quota = std::uint64_t(value * gib); if (changed) changed(); }
  });
  connect(locations_, &QListWidget::currentRowChanged, this, [this] { selected_location(); });
  applied_ = core::PlaybackCache::instance().preferences(); load(applied_);
  timer_ = new QTimer(this); timer_->setInterval(250); connect(timer_, &QTimer::timeout, this, [this] { refresh(); }); timer_->start(); refresh();
}
core::PlaybackCachePreferences MemoryCachePage::draft() const {
  // High Quality, Resolution and Cache During Playback are timeline cache controls; this page keeps their values.
  const auto current = core::PlaybackCache::instance().preferences();
  return {static_cast<core::PlaybackCacheMode>(mode_->currentIndex()), ram_auto_->isChecked() ? 0 : std::uint64_t(ram_->value()*gib),
      gpu_auto_->isChecked() ? 0 : std::uint64_t(gpu_->value()*mib), disk_->isChecked(),
      current.high_quality, current.resolution, current.fill_during_playback, roots_};
}
bool MemoryCachePage::dirty() const { return draft() != core::PlaybackCache::instance().preferences(); }
void MemoryCachePage::load(core::PlaybackCachePreferences preferences) {
  loading_ = true; mode_->setCurrentIndex(int(preferences.mode));
  ram_auto_->setChecked(!preferences.ram_limit); gpu_auto_->setChecked(!preferences.gpu_limit);
  const auto metrics = core::PlaybackCache::instance().metrics();
  ram_->setValue((preferences.ram_limit ? preferences.ram_limit : metrics.ram_limit)/gib);
  gpu_->setValue((preferences.gpu_limit ? preferences.gpu_limit : metrics.gpu_limit)/mib);
  ram_->setEnabled(!ram_auto_->isChecked()); gpu_->setEnabled(!gpu_auto_->isChecked());
  disk_->setChecked(preferences.disk_enabled); roots_ = std::move(preferences.locations); rebuild_locations(); loading_ = false;
}
void MemoryCachePage::rebuild_locations(int selected) {
  const QSignalBlocker blocker(locations_); locations_->clear();
  for (const auto& root : roots_) locations_->addItem(QString::fromStdString(root.path));
  locations_->setCurrentRow(roots_.empty() ? -1 : std::min(selected, int(roots_.size()) - 1)); selected_location();
}
void MemoryCachePage::selected_location() {
  const int i = locations_->currentRow(); quota_->setEnabled(i >= 0);
  if (i >= 0) { const QSignalBlocker blocker(quota_); quota_->setValue(roots_[i].quota/gib); }
}
void MemoryCachePage::apply(std::function<void(QString)> finished) {
  if (!dirty()) { finished({}); return; }
  if (applying_) return;
  applying_ = std::make_shared<Apply>(); finished_ = std::move(finished);
  const auto preferences = draft(); auto state = applying_; setEnabled(false);
  core::PlaybackCache::instance().enqueue([state, preferences] {
    auto& cache = core::PlaybackCache::instance(); const auto previous = cache.preferences();
    state->error = QString::fromStdString(cache.configure(preferences));
    if (state->error.isEmpty()) {
      state->error = save_playback_cache_preferences(cache.preferences());
      if (!state->error.isEmpty()) (void)cache.configure(previous);
    }
    state->done = true;
  }, true);
}
void MemoryCachePage::showEvent(QShowEvent* event) {
  QWidget::showEvent(event); refresh();
}
void MemoryCachePage::refresh() {
  if (applying_ && applying_->done) {
    const auto error = applying_->error; applying_.reset(); setEnabled(true);
    if (error.isEmpty()) { applied_ = core::PlaybackCache::instance().preferences(); load(applied_); }
    message_->setText(error.isEmpty() ? QStringLiteral("Memory & Cache preferences applied.") : error);
    auto finished = std::move(finished_); if (finished) finished(error);
  }
  auto& cache = core::PlaybackCache::instance(); const auto current = cache.preferences();
  if (!applying_ && current != applied_) {
    const bool unedited = draft() == applied_;
    if (unedited) load(current);
    else if (mode_->currentIndex() == int(applied_.mode)) { const QSignalBlocker blocker(mode_); mode_->setCurrentIndex(int(current.mode)); }
    applied_ = current; if (changed) changed();
  }
  // Hidden pages still mirror global preferences; usage metrics refresh on show.
  if (!isVisible()) return;
  const auto m = cache.metrics();
  if (ram_auto_->isChecked()) { const QSignalBlocker blocker(ram_); ram_->setValue(m.ram_limit/gib); }
  if (gpu_auto_->isChecked()) { const QSignalBlocker blocker(gpu_); gpu_->setValue(m.gpu_limit/mib); }
  gpu_auto_->setToolTip(m.gpu_memory_budget ? QStringLiteral("Auto uses the GPU driver budget except the larger of 1 GiB or 5% of it, kept free for other applications. It shrinks when they need memory.") :
      QStringLiteral("GPU memory budget unavailable; Auto uses a conservative 256 MiB fallback."));
  ram_auto_->setToolTip(QStringLiteral("Auto uses all RAM except the larger of 4 GiB or an eighth of it, and never more than is currently available minus a safety margin. It shrinks when other applications need memory."));
  usage_->setText(QStringLiteral("RAM: %1 / %2 · peak %3\nGPU estimate: %4 / %5 · peak %6\nWorkers: %7 / %8 · in-flight RAM: %9")
      .arg(amount(m.ram), amount(m.ram_limit), amount(m.peak_ram), amount(m.gpu), amount(m.gpu_limit), amount(m.peak_gpu))
      .arg(m.workers).arg(m.worker_limit).arg(amount(m.scratch)));
  bake_usage_->setText(QStringLiteral("FX Baker frames: %1 on disk, in saved documents' Bakes folders and, for unsaved documents, these locations. Clear Bake removes one Baker's frames.")
      .arg(amount(core::FxBakeStore::instance().disk_usage())));
  const int i = locations_->currentRow(); location_usage_->clear();
  if (i >= 0) for (const auto& entry : cache.locations()) if (entry.path == roots_[i].path)
    location_usage_->setText(entry.error.empty() ? QStringLiteral("Used %1 · available %2").arg(amount(entry.used), amount(entry.free)) : QString::fromStdString(entry.error));
}
}
