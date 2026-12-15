#pragma once
// Reload behavior of Data Sources (docs/features/data-sources.md 7), owned by the
// References panel:
// - Always On sources follow their file: the file and its folder are watched (writers that
//   replace by rename are followed), and while readers exist the modification time is polled
//   every 2 s on a worker (network drives can miss notifications). A change reloads once the
//   file is stable for 250 ms, or after 5 s anyway. Always On sources also reload when a
//   document opens; Manual ones keep the data saved with the document.
// - Manual sources reload only on request (Reload); a change on disk only notifies `touched`
//   so the References panel rechecks the file and shows "File changed — Reload".
// - URL sources (4.2, 4.3) are fetched on their own worker with conditional requests. Always On
//   sources with readers poll every poll time (at least 10 s for Google Sheets); failures keep the
//   last data, show Offline and back off ×2 up to 5 minutes, honoring Retry-After.
// - Images named by cells (6.4) load on the session cache's workers. Their folders are watched;
//   the files are also compared with the disk when Vecto becomes active, every 10 s while a
//   source has such images, and on Reload, which also retries addresses that failed.
// Files are read and parsed on a worker. The table swaps on the UI thread outside an active
// edit or pointer gesture; a reload is not an undo step and does not mark the document modified.
#include "data_source_url.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/data_table_store.hpp"
#include "vecto/core/editor_services.hpp"

#include <QtCore/QElapsedTimer>
#include <QtCore/QFileSystemWatcher>
#include <QtCore/QObject>
#include <QtCore/QThreadPool>
#include <QtCore/QTimer>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace vecto::ui::windows {

class DataSourceWatcher final : public QObject {
 public:
  DataSourceWatcher(core::EditorServices& editor, std::function<void()> changed, QObject* parent = nullptr);
  ~DataSourceWatcher() override;
  // Follows the document: new, removed and relinked sources, Reload mode changes and opened
  // documents. Cheap while the document is unchanged.
  void refresh();
  // Reads the sources' files now (the Reload button), then swaps their tables.
  void reload(const std::vector<core::Uuid>& sources);
  // Reads a CSV/TSV file on the worker, detecting its delimiter, encoding and decimal, then adds
  // it as a source in one undo step. A source with the same path is reused.
  void add_file(const std::string& path, std::function<void(const core::ActionResult&, const core::Uuid&)> done);
  // A Manual source's file changed on disk (the References panel rescans it).
  std::function<void()> touched;
  // A finished reload's outcome for the status line.
  std::function<void(QString)> message;

 private:
  // Published images reach this object's thread through here; emptied when it goes away.
  struct ImageRelay {
    std::mutex mutex;
    QObject* target{};
    bool posted{};
  };
  struct Stamp {
    bool exists{};
    std::int64_t size{-1};
    std::int64_t time{};
    friend bool operator==(const Stamp&, const Stamp&) = default;
  };
  struct Watched {
    std::string path;
    core::DataReloadMode mode{core::DataReloadMode::manual};
    bool readers{};
    std::optional<Stamp> loaded;  // The file as last read (or first seen) in this session.
    Stamp seen;
    qint64 first_change{-1};
    qint64 stable_since{};
    bool reading{};
  };
  struct Loaded {
    core::Uuid source;
    std::string path;
    core::DataSourceLoad load;
    Stamp stamp;
    bool requested{};
  };
  struct UrlWatched {
    std::string url;
    core::DataReloadMode mode{core::DataReloadMode::manual};
    bool readers{};
    DataUrlValidators validators;
    int failures{};  // Failed fetches in a row (the backoff).
    qint64 due{};    // Clock time of the next poll.
    qint64 started{};  // Clock time the current or last fetch started.
    bool fetching{};
  };
  void reset();
  void images_ready();
  void fetch(const core::Uuid& source, bool requested);
  void fetched(const core::Uuid& source, const std::string& url, DataUrlFetch result, bool requested);
  void poll_urls();
  [[nodiscard]] qint64 next_poll(const core::Uuid& source, int failures, std::optional<double> retry_after) const;
  void sync();
  void watch_paths();
  void file_event(const QString& path, bool folder);
  void mark(const core::Uuid& source);
  void tick();
  void poll();
  void read(const core::Uuid& source, bool requested);
  void stamped(std::vector<std::pair<core::Uuid, Stamp>> stamps, bool polled);
  void apply_ready();
  [[nodiscard]] static Stamp stamp_of(const std::string& path);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  QFileSystemWatcher watcher_;
  QThreadPool pool_;
  QTimer tick_;  // 125 ms while a change waits to settle
  QTimer poll_;  // 2 s while an Always On source has readers
  QTimer retry_; // apply after the active edit or gesture ends
  QElapsedTimer clock_;
  core::Uuid document_;
  std::uint64_t session_{~std::uint64_t{}}, revision_{~std::uint64_t{}}, generation_{};
  std::unordered_map<core::Uuid, Watched> sources_;
  std::vector<Loaded> ready_;
  std::unordered_map<core::Uuid, UrlWatched> urls_;
  QThreadPool url_pool_;
  QTimer url_tick_;  // 1 s while an Always On URL source has readers
  std::shared_ptr<std::atomic_bool> canceled_{std::make_shared<std::atomic_bool>(false)};
  bool stamping_{};
  std::shared_ptr<ImageRelay> image_relay_{std::make_shared<ImageRelay>()};
  QTimer image_check_;  // Compares image files with the disk once their folder is quiet.
  QTimer image_retry_;  // Shows loaded images once the pointer gesture ends.
};

}  // namespace vecto::ui::windows
