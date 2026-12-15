#pragma once
// Data Source commands (docs/features/data-sources.md 3, 5, 7, 8). Record edits are ordinary
// undoable document edits; reloads replace the session's runtime table (DataTableStore) and are
// neither undo steps nor modifications. Owned by Editor as `data_sources`.
#include "vecto/core/data_link.hpp"

#include <functional>
#include "vecto/core/data_table_store.hpp"
#include "vecto/core/editor_types.hpp"

#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace vecto::core {

class EditorCore;

// An option edit; unset fields keep their value.
struct DataSourceEdit final {
  std::optional<std::string> name;
  std::optional<DataFormat> format;
  std::optional<bool> header;
  std::optional<DataDelimiter> delimiter;
  std::optional<DataEncoding> encoding;
  std::optional<DataDecimal> decimal;
  std::optional<std::string> records_path;  // JSON (4.5).
  std::optional<DataReloadMode> reload;
  std::optional<double> poll_seconds;
  std::optional<std::string> files_folder;
  std::optional<bool> files_folder_relative;
  // Relink: a new file (absolute) or URL; the record keeps its id, the data reloads.
  std::optional<std::string> locator;
  std::optional<bool> relative_path;
  std::optional<std::string> url;
};

// Rows given by a script instead of a file or address (Push, 7.2). Numbers are written with the
// source's decimal mark.
using DataPushCell = std::variant<std::string, double>;
struct DataPush final {
  // Column titles for a source whose first row is a header; unset keeps the current ones.
  std::optional<std::vector<std::string>> titles;
  std::vector<std::vector<DataPushCell>> rows;
  // A JSON source takes a whole JSON text instead of titles and rows.
  std::optional<std::string> json;
};

// One property a link drives.
struct DataLinkRequest final {
  Uuid owner;
  std::string property;
};
// Several selected objects: the same row, or one row per object in Object Manager order.
enum class DataLinkRows : std::uint8_t { same, one_per_object };

class DataSourceCommands final {
 public:
  explicit DataSourceCommands(EditorCore& editor) noexcept : editor_(editor) {}
  DataSourceCommands(const DataSourceCommands&) = delete;
  DataSourceCommands& operator=(const DataSourceCommands&) = delete;

  // Adds a CSV/TSV file (absolute path), reading and parsing it now; delimiter, encoding and
  // decimal are detected and stored resolved. A source with the same path is reused (its id
  // returned, no new record). One undo step.
  ActionResult add_file(const std::string& path, Uuid* created = nullptr, bool relative_path = true);
  // Adds a source from a prepared load (the desktop reads files and URLs on a worker): the
  // record's options are taken from the load's detected values.
  ActionResult add_loaded(DataSourceIntent record, DataSourceLoad load, Uuid* created = nullptr);
  // Option, name, Reload mode and location edits (one undo step). A changed header keeps every
  // link on the same cells (8.4); a changed location reloads the data.
  ActionResult edit(const Uuid& source, const DataSourceEdit&);
  // "Detect again" (3.1): re-detects delimiter, encoding and decimal from the current data.
  // Collect to CSV (5): saves a URL source's current data as a file at `path` (absolute) and relinks
  // the source to it in one undo step. The data is unchanged by the move.
  ActionResult collect(const Uuid& source, const std::string& path);
  // Removes the record; `readers` receives the graph owners still reading it (they stay with
  // Valid false, so undo or Relink restores them).
  ActionResult remove(const Uuid& source, std::vector<Uuid>* readers = nullptr);

  // Reloads (7): not undo steps, never mark the document modified. `changed` reports whether
  // the table changed (unchanged bytes keep the revision).
  ActionResult reload(const Uuid& source, bool* changed = nullptr);
  ActionResult reload_bytes(const Uuid& source, std::vector<std::uint8_t> bytes, bool* changed = nullptr);
  // Push (7.2): shows `data` as the source's data, like a reload. The next reload from the
  // source's own file or address replaces it.
  ActionResult push(const Uuid& source, const DataPush& data, bool* changed = nullptr);
  // Adds a source without a file or address, whose data only Push sets. One undo step.
  ActionResult add_pushed(const std::string& name, const DataPush& data, Uuid* created = nullptr);
  // Hold (7.1): freezes what the source shows while its data keeps loading; off shows the newest
  // data. Neither an undo step nor a modification.
  ActionResult hold(const Uuid& source, bool on, bool* changed = nullptr);
  // Applies a load prepared on a worker (read_data_source_file / parse_data_source_load).
  ActionResult apply_load(DataSourceLoad, bool* changed = nullptr);
  // Status for the References row (Missing, Offline, …), keeping the data.
  void set_status(const Uuid& source, DataSourceStatus, std::string message);

  [[nodiscard]] const DataTableStore& store() const noexcept;
  [[nodiscard]] const DataTableEntry* entry(const Uuid& source) const noexcept;
  // Images named by cells (6.4). The desktop installs the decoder; `changed` runs on a worker.
  // Every open document has its own cache: attach_image_decoder gives it to the active one.
  void set_image_decoder(DataImageDecoder decoder, std::function<void()> changed);
  void attach_image_decoder();
  // Shows the images that finished loading since the last evaluation.
  void refresh_images();
  // The tables and images for an output job, following the document as it is now.
  [[nodiscard]] std::shared_ptr<const DataTableSnapshot> output_tables();
  // Used by (5): graph owners reading the source.
  [[nodiscard]] std::vector<Uuid> used_by(const Uuid& source) const;
  // Whether reloaded data differs from the copy the document would save (closing offers Save).
  [[nodiscard]] bool unsaved_data() const;

  // Link to Data Source (8): builds a data link on each target in one undo step. With
  // `rows == one_per_object` and Row by Index, consecutive rows go to the targets in Object
  // Manager order starting at `settings.row`. `created` receives the new tags' references.
  ActionResult link(const std::vector<DataLinkRequest>& targets, const DataLinkSettings& settings,
                    DataLinkRows rows = DataLinkRows::same, std::vector<NodeGraphRef>* created = nullptr);
  // Link to Data Source with Fixed Row off (9.8): a Data Source Field reading the column from
  // Row Index, one row per clone, added by the route of 9.1 in one undo step. Route B: the
  // target's own Fields list takes the layer (Individual), Text Content as text. Route A: a
  // clone property an Effector drives (position, rotation, scale, opacity) gets a Plain
  // Effector on the nearest Cloner whose Fields list takes the layer. `field` receives the
  // new Field.
  ActionResult link_per_clone(const std::vector<DataLinkRequest>& targets, const DataLinkSettings& settings,
                              Uuid* field = nullptr);
  // Edits a link's Data Table settings (the Node FX flyout); Remap rebuilds the link. One undo step.
  ActionResult set_link(const NodeGraphRef& link, const DataLinkSettings& settings);
  // Applies `change` to the settings of each of `links` (a multi-selection's matching links) in
  // one undo step. Links `change` leaves unchanged are skipped.
  ActionResult set_links(const std::vector<NodeGraphRef>& links, const std::function<void(DataLinkSettings&)>& change);

 private:
  ActionResult refresh(const Uuid& source, bool table_changed);
  EditorCore& editor_;
  DataImageDecoder image_decoder_;
  std::function<void()> images_changed_;
};

}  // namespace vecto::core
