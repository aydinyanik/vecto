#include "data_source_watcher.hpp"

#include "data_image_loader.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QFileInfo>
#include <QtWidgets/QApplication>

#include <algorithm>
#include <filesystem>
#include <unordered_set>

namespace vecto::ui::windows {
namespace {

// 7: a change reloads once the file is stable this long, or after the limit anyway.
constexpr qint64 kStableMilliseconds = 250;
constexpr qint64 kReadAnywayMilliseconds = 5000;
constexpr int kTickMilliseconds = 125;
constexpr int kPollMilliseconds = 10000;  // Fallback file check; change notifications stay immediate (owner 2026-12-14).
constexpr int kRetryMilliseconds = 100;
constexpr int kUrlTickMilliseconds = 1000;  // Due checks only; periods are 10 s or more.
constexpr int kUrlFetchThreads = 2;

QString watched_path(const std::string& path) { return QString::fromStdString(path); }

QString folder_of(const std::string& path) { return QFileInfo(watched_path(path)).absolutePath(); }

}  // namespace

DataSourceWatcher::DataSourceWatcher(core::EditorServices& editor, std::function<void()> changed, QObject* parent)
    : QObject(parent), editor_(editor), changed_(std::move(changed)) {
  pool_.setMaxThreadCount(1);
  url_pool_.setMaxThreadCount(kUrlFetchThreads);
  url_tick_.setInterval(kUrlTickMilliseconds);
  connect(&url_tick_, &QTimer::timeout, this, [this] { poll_urls(); });
  clock_.start();
  tick_.setInterval(kTickMilliseconds);
  poll_.setInterval(kPollMilliseconds);
  retry_.setSingleShot(true);
  retry_.setInterval(kRetryMilliseconds);
  connect(&tick_, &QTimer::timeout, this, [this] { tick(); });
  connect(&poll_, &QTimer::timeout, this, [this] { poll(); });
  connect(&retry_, &QTimer::timeout, this, [this] { apply_ready(); });
  image_check_.setSingleShot(true);
  image_check_.setInterval(kStableMilliseconds);
  connect(&image_check_, &QTimer::timeout, this, [this] { editor_.data_sources.store().images().recheck(false); });
  image_retry_.setSingleShot(true);
  image_retry_.setInterval(kRetryMilliseconds);
  connect(&image_retry_, &QTimer::timeout, this, [this] { images_ready(); });
  image_relay_->target = this;
  editor_.data_sources.set_image_decoder(make_data_image_decoder(), [relay = image_relay_] {
    const std::scoped_lock lock(relay->mutex);
    if (!relay->target || std::exchange(relay->posted, true)) return;
    // Several files that finish together show in one evaluation.
    QMetaObject::invokeMethod(relay->target, [relay] {
      DataSourceWatcher* watcher{};
      {
        const std::scoped_lock posted(relay->mutex);
        relay->posted = false;
        watcher = static_cast<DataSourceWatcher*>(relay->target);
      }
      if (watcher) watcher->images_ready();
    }, Qt::QueuedConnection);
  });
  connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
    if (state == Qt::ApplicationActive) image_check_.start();
  });
  connect(&watcher_, &QFileSystemWatcher::fileChanged, this, [this](const QString& path) { file_event(path, false); });
  connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, [this](const QString& path) { file_event(path, true); });
}

DataSourceWatcher::~DataSourceWatcher() {
  {
    const std::scoped_lock lock(image_relay_->mutex);
    image_relay_->target = nullptr;
  }
  // Never reach into editor_ here: the window frees it before Qt deletes its child panels.
  // The empty relay silences the image store, which stops its own workers.
  ++generation_;
  canceled_->store(true);
  pool_.clear();
  url_pool_.clear();
  pool_.waitForDone();
  url_pool_.waitForDone();
}

void DataSourceWatcher::images_ready() {
  // As with table reloads (7): not inside an active edit or pointer gesture.
  if (editor_.session.transaction_active() || QApplication::mouseButtons() != Qt::NoButton) {
    image_retry_.start();
    return;
  }
  editor_.data_sources.refresh_images();
  watch_paths();
  if (!poll_.isActive()) poll_.start();
  if (changed_) changed_();
}

void DataSourceWatcher::reset() {
  ++generation_;
  sources_.clear();
  ready_.clear();
  urls_.clear();
  // Fetches still running belong to the previous document: cancel them.
  canceled_->store(true);
  canceled_ = std::make_shared<std::atomic_bool>(false);
  stamping_ = false;
  tick_.stop();
  poll_.stop();
  url_tick_.stop();
  retry_.stop();
  if (!watcher_.files().isEmpty()) watcher_.removePaths(watcher_.files());
  if (!watcher_.directories().isEmpty()) watcher_.removePaths(watcher_.directories());
}

void DataSourceWatcher::refresh() {
  const auto& document = editor_.session.document();
  const auto session = editor_.session.document_session_generation();
  const bool opened = document_ != document.id() || session_ != session;
  if (opened) {
    reset();
    document_ = document.id();
    session_ = session;
    revision_ = ~std::uint64_t{};
  }
  if (revision_ == document.mutation_revision()) return;
  revision_ = document.mutation_revision();
  sync();
  if (!opened) return;
  // 3.2, 7: an opened document shows its saved data first; Always On sources then reload.
  for (const auto& [id, item] : sources_)
    if (item.mode == core::DataReloadMode::always_on) read(id, false);
  std::vector<core::Uuid> urls;
  for (const auto& [id, item] : urls_)
    if (item.mode == core::DataReloadMode::always_on) urls.push_back(id);
  for (const auto& id : urls) fetch(id, false);
}

void DataSourceWatcher::sync() {
  const auto& document = editor_.session.document();
  std::unordered_set<core::Uuid> readers;
  for (const auto& entry : core::data_source_reader_index(document))
    if (!entry.owners.empty()) readers.insert(entry.source);
  std::unordered_map<core::Uuid, Watched> next;
  std::unordered_map<core::Uuid, UrlWatched> next_urls;
  std::vector<core::Uuid> switched_on, urls_switched_on;
  for (const auto& source : document.data.sources()) {
    if (!source.url.empty()) {
      const auto found = urls_.find(source.id);
      UrlWatched item = found != urls_.end() ? found->second : UrlWatched{};
      if (found == urls_.end() || found->second.url != source.url) {
        // New or relinked: the data is current as added or relinked; the next poll is a full period away.
        item = UrlWatched{};
        item.due = clock_.elapsed() + static_cast<qint64>(core::data_poll_delay(source, 0) * 1000);
      } else if (found->second.mode == core::DataReloadMode::manual && source.reload == core::DataReloadMode::always_on) {
        urls_switched_on.push_back(source.id);
      }
      item.url = source.url;
      item.mode = source.reload;
      item.readers = readers.contains(source.id);
      next_urls.emplace(source.id, std::move(item));
      continue;
    }
    if (source.locator.empty()) continue;
    const auto found = sources_.find(source.id);
    Watched item = found != sources_.end() ? found->second : Watched{};
    if (found != sources_.end() && found->second.path != source.locator) {
      // Relinked: the edit reloaded the new file; start following it from here.
      item = Watched{};
    } else if (found != sources_.end() && found->second.mode == core::DataReloadMode::manual &&
               source.reload == core::DataReloadMode::always_on) {
      switched_on.push_back(source.id);
    }
    item.path = source.locator;
    item.mode = source.reload;
    item.readers = readers.contains(source.id);
    next.emplace(source.id, std::move(item));
  }
  sources_ = std::move(next);
  urls_ = std::move(next_urls);
  watch_paths();
  const bool polling = std::ranges::any_of(sources_, [](const auto& entry) {
    return entry.second.mode == core::DataReloadMode::always_on && entry.second.readers;
  });
  const bool images = !editor_.data_sources.store().images().empty();
  if ((polling || images) && !poll_.isActive()) poll_.start();
  if (!polling && !images) poll_.stop();
  // Turning Always On picks up the file (or the address) as it is now.
  for (const auto& id : switched_on) read(id, false);
  // 7: URL polling runs only while a reader uses the source.
  const bool url_polling = std::ranges::any_of(urls_, [](const auto& entry) {
    return entry.second.mode == core::DataReloadMode::always_on && entry.second.readers;
  });
  if (url_polling && !url_tick_.isActive()) url_tick_.start();
  if (!url_polling) url_tick_.stop();
  for (const auto& id : urls_switched_on) fetch(id, false);
}

void DataSourceWatcher::watch_paths() {
  QStringList files, folders;
  for (const auto& [id, item] : sources_) {
    (void)id;
    const auto path = watched_path(item.path);
    if (QFileInfo::exists(path) && !files.contains(path)) files.push_back(path);
    if (item.mode != core::DataReloadMode::always_on) continue;
    const auto folder = folder_of(item.path);
    if (QFileInfo::exists(folder) && !folders.contains(folder)) folders.push_back(folder);
  }
  for (const auto& [key, image] : *editor_.data_sources.store().images().images()) {
    (void)key;
    // Only folders a worker just read from: an unreachable drive is never touched here.
    if (image->status != core::DataImageStatus::ready || image->file.find("://") != std::string::npos) continue;
    const auto folder = folder_of(image->file);
    if (!folders.contains(folder)) folders.push_back(folder);
  }
  QStringList remove;
  for (const auto& path : watcher_.files())
    if (!files.contains(path)) remove.push_back(path);
  for (const auto& path : watcher_.directories())
    if (!folders.contains(path)) remove.push_back(path);
  if (!remove.isEmpty()) watcher_.removePaths(remove);
  QStringList add;
  for (const auto& path : files)
    if (!watcher_.files().contains(path)) add.push_back(path);
  for (const auto& path : folders)
    if (!watcher_.directories().contains(path)) add.push_back(path);
  if (!add.isEmpty()) watcher_.addPaths(add);
}

void DataSourceWatcher::file_event(const QString& path, bool folder) {
  bool manual{};
  if (folder && !editor_.data_sources.store().images().empty()) image_check_.start();
  for (const auto& [id, item] : sources_) {
    const bool match = folder ? folder_of(item.path) == path : watched_path(item.path) == path;
    if (!match) continue;
    if (item.mode == core::DataReloadMode::always_on) mark(id);
    else manual = true;
  }
  if (manual && touched) touched();
  // A file replaced by rename leaves the watch list; watch the new file once it exists.
  QTimer::singleShot(kRetryMilliseconds, this, [this] { watch_paths(); });
}

void DataSourceWatcher::mark(const core::Uuid& source) {
  auto found = sources_.find(source);
  if (found == sources_.end() || found->second.reading) return;
  auto& item = found->second;
  const auto now = clock_.elapsed();
  if (item.first_change < 0) item.first_change = now;
  item.stable_since = now;
  if (!tick_.isActive()) tick_.start();
}

DataSourceWatcher::Stamp DataSourceWatcher::stamp_of(const std::string& path) {
  Stamp stamp;
  std::error_code error;
  const auto file = core::reference_file_path(path);
  if (!std::filesystem::is_regular_file(file, error)) return stamp;
  const auto size = std::filesystem::file_size(file, error);
  if (error) return stamp;
  const auto time = std::filesystem::last_write_time(file, error);
  if (error) return stamp;
  stamp.exists = true;
  stamp.size = static_cast<std::int64_t>(size);
  stamp.time = static_cast<std::int64_t>(time.time_since_epoch().count());
  return stamp;
}

void DataSourceWatcher::tick() {
  std::vector<std::pair<core::Uuid, std::string>> paths;
  for (const auto& [id, item] : sources_)
    if (item.first_change >= 0 && !item.reading) paths.emplace_back(id, item.path);
  if (paths.empty()) {
    tick_.stop();
    return;
  }
  if (stamping_) return;
  stamping_ = true;
  pool_.start([this, paths = std::move(paths), generation = generation_] {
    std::vector<std::pair<core::Uuid, Stamp>> stamps;
    for (const auto& [id, path] : paths) stamps.emplace_back(id, stamp_of(path));
    QMetaObject::invokeMethod(this, [this, stamps = std::move(stamps), generation]() mutable {
      if (generation == generation_) stamped(std::move(stamps), false);
    }, Qt::QueuedConnection);
  });
}

void DataSourceWatcher::poll() {
  editor_.data_sources.store().images().recheck(false);
  if (stamping_) return;
  std::vector<std::pair<core::Uuid, std::string>> paths;
  for (const auto& [id, item] : sources_)
    if (item.mode == core::DataReloadMode::always_on && item.readers && !item.reading && item.first_change < 0)
      paths.emplace_back(id, item.path);
  if (paths.empty()) return;
  stamping_ = true;
  pool_.start([this, paths = std::move(paths), generation = generation_] {
    std::vector<std::pair<core::Uuid, Stamp>> stamps;
    for (const auto& [id, path] : paths) stamps.emplace_back(id, stamp_of(path));
    QMetaObject::invokeMethod(this, [this, stamps = std::move(stamps), generation]() mutable {
      if (generation == generation_) stamped(std::move(stamps), true);
    }, Qt::QueuedConnection);
  });
}

void DataSourceWatcher::stamped(std::vector<std::pair<core::Uuid, Stamp>> stamps, bool polled) {
  stamping_ = false;
  const auto now = clock_.elapsed();
  for (const auto& [id, stamp] : stamps) {
    const auto found = sources_.find(id);
    if (found == sources_.end() || found->second.reading) continue;
    auto& item = found->second;
    if (polled) {
      if (item.first_change >= 0) continue;
      // The first look is the baseline: the data already reflects the file as opened or added.
      if (!item.loaded) {
        item.loaded = stamp;
      } else if (stamp != *item.loaded) {
        item.seen = stamp;
        mark(id);
      }
      continue;
    }
    if (item.first_change < 0) continue;
    if (stamp != item.seen) {
      item.seen = stamp;
      item.stable_since = now;
    }
    const bool settled = now - item.stable_since >= kStableMilliseconds;
    const bool overdue = now - item.first_change >= kReadAnywayMilliseconds;
    // A replacing writer may delete the file for a moment: wait for it unless overdue.
    if ((!settled || !stamp.exists) && !overdue) continue;
    item.first_change = -1;
    if (item.loaded && *item.loaded == stamp && stamp.exists) continue;  // touched, unchanged
    read(id, false);
  }
}

void DataSourceWatcher::read(const core::Uuid& source, bool requested) {
  const auto* record = editor_.session.document().data.find(source);
  if (!record || record->locator.empty()) return;
  auto found = sources_.find(source);
  if (found != sources_.end()) {
    if (found->second.reading && !requested) return;
    found->second.reading = true;
    found->second.first_change = -1;
  }
  pool_.start([this, record = *record, generation = generation_, requested] {
    Loaded loaded;
    loaded.source = record.id;
    loaded.path = record.locator;
    loaded.requested = requested;
    loaded.stamp = stamp_of(record.locator);
    loaded.load = core::read_data_source_file(record);
    QMetaObject::invokeMethod(this, [this, loaded = std::move(loaded), generation]() mutable {
      if (generation != generation_) return;
      ready_.push_back(std::move(loaded));
      apply_ready();
    }, Qt::QueuedConnection);
  });
}

void DataSourceWatcher::reload(const std::vector<core::Uuid>& sources) {
  for (const auto& id : sources) {
    const auto* record = editor_.session.document().data.find(id);
    if (!record) continue;
    if (!record->url.empty()) fetch(id, true);
    else read(id, true);
  }
  editor_.data_sources.store().images().recheck(true);
}

void DataSourceWatcher::add_file(const std::string& path,
                                 std::function<void(const core::ActionResult&, const core::Uuid&)> done) {
  core::DataSourceIntent record;
  record.locator = path;
  record.relative_path = true;
  record.format = core::data_format_from_path(path);
  if (const auto* existing = editor_.session.document().data.find_location(core::data_source_location_key(record))) {
    done({true, {}}, existing->id);
    return;
  }
  pool_.start([this, record, generation = generation_, done = std::move(done)] {
    auto load = core::read_new_data_source_file(record);
    QMetaObject::invokeMethod(this, [this, record, load = std::move(load), done, generation]() mutable {
      if (generation != generation_) {
        done({false, "Another document opened while the file was read"}, {});
        return;
      }
      core::Uuid created;
      const auto result = editor_.data_sources.add_loaded(record, std::move(load), &created);
      done(result, created);
    }, Qt::QueuedConnection);
  });
}

qint64 DataSourceWatcher::next_poll(const core::Uuid& source, int failures, std::optional<double> retry_after) const {
  const auto* record = editor_.session.document().data.find(source);
  const auto delay = record ? core::data_poll_delay(*record, failures, retry_after) : core::kDataSourcePollDefault;
  return clock_.elapsed() + static_cast<qint64>(delay * 1000);
}

void DataSourceWatcher::poll_urls() {
  const auto now = clock_.elapsed();
  std::vector<core::Uuid> due;
  for (const auto& [id, item] : urls_)
    if (item.mode == core::DataReloadMode::always_on && item.readers && !item.fetching && now >= item.due)
      due.push_back(id);
  for (const auto& id : due) fetch(id, false);
}

void DataSourceWatcher::fetch(const core::Uuid& source, bool requested) {
  const auto* record = editor_.session.document().data.find(source);
  if (!record || record->url.empty()) return;
  auto& item = urls_[source];
  if (item.url != record->url) {
    item = UrlWatched{};
    item.url = record->url;
    item.mode = record->reload;
  }
  if (item.fetching) return;
  item.fetching = true;
  item.started = clock_.elapsed();
  url_pool_.start([this, record = *record, validators = item.validators, generation = generation_, canceled = canceled_,
                   requested] {
    auto result = fetch_data_url(record, validators, false, *canceled);
    QMetaObject::invokeMethod(this, [this, id = record.id, url = record.url, result = std::move(result), generation,
                                     requested]() mutable {
      if (generation == generation_) fetched(id, url, std::move(result), requested);
    }, Qt::QueuedConnection);
  });
}

void DataSourceWatcher::fetched(const core::Uuid& source, const std::string& url, DataUrlFetch result, bool requested) {
  const auto found = urls_.find(source);
  if (found != urls_.end() && found->second.url == url) {
    auto& item = found->second;
    item.fetching = false;
    item.validators = result.validators;
    // 4.2: failures back off; a 429 Retry-After is honored.
    item.failures = result.failed() ? item.failures + 1 : 0;
    item.due = next_poll(source, item.failures, result.retry_after);
    // A successful poll repeats every period from the start of the last fetch, so a slow
    // download does not stretch the period; failures keep backing off from now.
    if (item.failures == 0 && !result.retry_after)
      item.due = std::min(item.due, item.started + (item.due - clock_.elapsed()));
  }
  Loaded loaded;
  loaded.source = source;
  loaded.path = url;
  loaded.load = std::move(result.load);
  loaded.requested = requested;
  ready_.push_back(std::move(loaded));
  apply_ready();
}

void DataSourceWatcher::apply_ready() {
  if (ready_.empty()) return;
  // 7: swap outside an active edit or pointer gesture.
  if (editor_.session.transaction_active() || QApplication::mouseButtons() != Qt::NoButton) {
    retry_.start();
    return;
  }
  auto loads = std::move(ready_);
  ready_.clear();
  const auto& document = editor_.session.document();
  bool applied{}, changed_any{};
  QStringList reports;
  for (auto& loaded : loads) {
    const auto found = sources_.find(loaded.source);
    if (found != sources_.end()) {
      found->second.reading = false;
      found->second.loaded = loaded.stamp;
      found->second.seen = loaded.stamp;
    }
    const auto* record = document.data.find(loaded.source);
    // Removed or relinked meanwhile: the read is stale.
    if (!record || (record->url.empty() ? record->locator : record->url) != loaded.path) continue;
    // An option edit meanwhile: parse the same bytes with the new options.
    if (loaded.load.bytes && loaded.load.options != core::data_parse_options(*record))
      loaded.load = core::parse_data_source_load(*record, loaded.load.bytes);
    const bool failed = !loaded.load.unchanged && (!loaded.load.bytes || !loaded.load.parsed.table);
    const auto failure = loaded.load.error.empty() ? loaded.load.parsed.error : loaded.load.error;
    bool changed{};
    (void)editor_.data_sources.apply_load(std::move(loaded.load), &changed);
    applied = true;
    changed_any |= changed;
    if (!loaded.requested) continue;
    const auto name = QString::fromStdString(record->name);
    if (failed) {
      auto reason = QString::fromStdString(failure);
      if (!reason.endsWith(QLatin1Char('.'))) reason += QLatin1Char('.');
      reports.push_back(name + QStringLiteral(": ") + reason + QStringLiteral(" Kept the last data."));
    }
    else if (editor_.data_sources.store().waiting(loaded.source))
      reports.push_back(name + QStringLiteral(" is on Hold. New data waiting."));
    else reports.push_back(name + (changed ? QStringLiteral(" reloaded.") : QStringLiteral(" is unchanged.")));
  }
  if (!reports.isEmpty() && message) message(reports.join(QLatin1Char(' ')));
  if (applied && changed_) changed_();
}

}  // namespace vecto::ui::windows
