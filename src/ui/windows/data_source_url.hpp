#pragma once
// Fetching URL Data Sources and shared Google Sheets (docs/features/data-sources.md 4.2, 4.3)
// through the shared bounded downloader (https_download): conditional requests with the last
// validators, the 64 MiB bound, a sheet's CSV export, and the reading of the answer (new data,
// unchanged, private sheet, Offline). Used by the References panel's watcher on a worker and by
// automation; both apply the result through the Data Source commands.
#include "vecto/core/action_result.hpp"
#include "vecto/core/data_table_store.hpp"
#include "vecto/core/data_url.hpp"

#include <QtCore/QString>

#include <atomic>
#include <functional>
#include <optional>
#include <string>

class QObject;

namespace vecto::core {
struct EditorServices;
}

namespace vecto::ui::windows {

// The validators a server sent with the data last loaded (session state, never saved).
struct DataUrlValidators {
  QString etag;
  QString last_modified;
};

struct DataUrlFetch {
  // New bytes parsed with the source's options (or detected, for a new source); `unchanged` for
  // 304 Not Modified; otherwise no bytes, the message in `error` and `offline` for a failed fetch.
  core::DataSourceLoad load;
  core::DataUrlOutcome outcome{core::DataUrlOutcome::failed};
  // A new source's format: from the response type, else the record's.
  core::DataFormat format{core::DataFormat::csv};
  // The name the response gives (Content-Disposition), empty when none.
  std::string name;
  DataUrlValidators validators;
  std::optional<double> retry_after;
  [[nodiscard]] bool failed() const noexcept {
    return outcome != core::DataUrlOutcome::data && outcome != core::DataUrlOutcome::unchanged;
  }
};

// Blocking: call it on a worker. `detect` reads a new source (delimiter, encoding and decimal are
// detected and the format is taken from the response type).
[[nodiscard]] DataUrlFetch fetch_data_url(const core::DataSourceIntent& source, const DataUrlValidators& validators,
                                          bool detect, const std::atomic_bool& canceled);

// Paste URL (4.2, 4.3): checks the address; a source with the same address (or the same sheet and
// tab) is reused. Otherwise the address is fetched on a worker, its options detected and its name
// taken from the response, and the source is added in one undo step on `context`'s thread. `done`
// is not called when `context` is gone.
void add_data_url(QObject* context, core::EditorServices& editor, const QString& text,
                  std::function<void(const core::ActionResult&, const core::Uuid&)> done);

}  // namespace vecto::ui::windows
