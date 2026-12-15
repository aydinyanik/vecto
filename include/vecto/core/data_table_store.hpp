#pragma once
// Session runtime state of Data Sources (docs/features/data-sources.md 3.2, 3.3, 7, 10.1).
// For each source: the current bytes, the parsed table, a revision and a status. Never part of
// Document: a reload is not an undo step and does not mark the document modified. Evaluation
// reads an immutable snapshot (one pinned revision per source) passed explicitly.
// Framework-free; the desktop does file reads, watching and the UI (phase C).
#include "vecto/core/data_image_cache.hpp"
#include "vecto/core/data_image_files.hpp"
#include "vecto/core/data_source.hpp"
#include "vecto/core/data_table.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vecto::core {

enum class DataSourceStatus : std::uint8_t { ok, warning, error, offline, missing };
[[nodiscard]] std::string_view data_source_status_name(DataSourceStatus) noexcept;

// One source's state. `table` is null until bytes parse; a failed parse keeps the previous table.
struct DataTableEntry final {
  DataSourceBytesRef bytes;
  std::shared_ptr<const DataTable> table;
  DataDecimal decimal{DataDecimal::point};
  std::uint64_t revision{};
  DataSourceStatus status{DataSourceStatus::missing};
  std::string message;                // The error or the first warning; empty when OK.
  std::vector<std::string> warnings;  // Parse warnings of the current table.
  // The options the table was parsed with (an option edit re-parses).
  DataParseOptions parsed;
  std::int64_t loaded_at{};  // Seconds since the epoch of the last successful load; 0 = embedded.
  std::string files_folder;  // Where relative file names in cells start (6.4); empty when unset.
};

// The pinned view one evaluation reads. Immutable once built; copies share it.
class DataTableSnapshot final {
 public:
  [[nodiscard]] const DataTableEntry* find(const Uuid&) const noexcept;
  [[nodiscard]] const std::unordered_map<Uuid, DataTableEntry>& entries() const noexcept { return entries_; }
  // Folds every source's revision; equal identities mean equal data (playback cache identity).
  [[nodiscard]] std::uint64_t identity() const noexcept { return identity_; }
  // Parses every source's embedded bytes (headless use without a store: probes, tests).
  [[nodiscard]] static std::shared_ptr<const DataTableSnapshot> from_document(const Document&);

  // The image a resolved file name shows (6.4). Null while it loads, which this call starts, or
  // when this session cannot load images. Thread-safe.
  [[nodiscard]] std::shared_ptr<const DataImage> image(const std::string& file) const;
  [[nodiscard]] const std::shared_ptr<const DataImageMap>& images() const noexcept { return images_; }
  // For output: waits for the images an evaluation with `snapshot` asked for, then returns a view
  // that adds them to the images already pinned. Null when that evaluation was complete, or when
  // the wait was stopped or timed out (`timed_out`).
  [[nodiscard]] static std::shared_ptr<const DataTableSnapshot> with_requested_images(
      const DataTableSnapshot& snapshot, std::stop_token, std::chrono::steady_clock::time_point deadline, bool& timed_out);

 private:
  friend class DataTableStore;
  std::unordered_map<Uuid, DataTableEntry> entries_;
  std::uint64_t identity_{};
  std::shared_ptr<const DataImageMap> images_;
  std::shared_ptr<DataImageCache> image_cache_;
  mutable std::atomic_bool images_requested_{};
};

// A prepared load: parsed off the UI thread (parse_data_source_load), applied on it.
struct DataSourceLoad final {
  Uuid source;
  DataSourceBytesRef bytes;
  DataParseResult parsed;
  DataParseOptions options;
  std::string error;  // A read error (the file is missing or unreadable): status Missing.
  bool missing{};
  // A URL fetch that failed (DATA-001b): status Offline, the last data and load time kept.
  bool offline{};
  // A URL fetch answered 304 Not Modified: the data stays, the status and load time refresh.
  bool unchanged{};
};
// Parses `bytes` with the source's stored options. Thread-safe; no Document access after the copy.
[[nodiscard]] DataSourceLoad parse_data_source_load(const DataSourceIntent&, DataSourceBytesRef bytes);
// Reads the source's resolved file (bounded at 64 MiB) and parses it. Thread-safe and blocking:
// call it on a worker. A URL source reports an error (the desktop fetches URLs, 4.2).
[[nodiscard]] DataSourceLoad read_data_source_file(const DataSourceIntent&);
// Reads a new source's file and detects its delimiter, encoding and decimal (4.4); the load's
// options hold the detected values, so add_loaded stores them resolved. Thread-safe, blocking.
[[nodiscard]] DataSourceLoad read_new_data_source_file(const DataSourceIntent&);
// As read_new_data_source_file, for bytes already fetched (a new URL source).
[[nodiscard]] DataSourceLoad detect_new_data_source(const DataSourceIntent&, std::vector<std::uint8_t> bytes);
// The options a source's table is parsed with.
[[nodiscard]] DataParseOptions data_parse_options(const DataSourceIntent&);
// Reads a file's bytes, bounded at 64 MiB; nullopt with `error` when missing or too large.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> read_data_file(const std::string& path, std::string& error);

class DataTableStore final {
 public:
  // Brings the store in line with the document: new sources are seeded from their embedded
  // bytes, removed ones dropped, and sources whose parse options changed re-parsed from their
  // current bytes. Another document (by id) clears the store first. Returns the ids whose
  // table or status changed (their readers re-evaluate).
  std::vector<Uuid> sync(const Document&);
  // Applies a prepared load. Unchanged bytes (same digest and options) keep the revision. A
  // failed read or parse keeps the previous table and records the status. Returns true when the
  // table changed (the revision was bumped).
  bool apply(const Document&, DataSourceLoad);
  // Convenience: parses and applies new bytes synchronously (automation, tests, Push).
  bool reload(const Document&, const Uuid& source, std::vector<std::uint8_t> bytes);
  // Reads and applies the resolved file synchronously (headless and automation reloads).
  bool reload_from_file(const Document&, const Uuid& source);
  // Marks a source Missing/Offline with a message, keeping its data (no revision bump).
  void set_status(const Uuid& source, DataSourceStatus, std::string message);
  void clear() noexcept;

  // Images named by cells (6.4). `sync_images` drops those no reader's column names any more.
  [[nodiscard]] DataImageCache& images() const noexcept { return *images_; }
  void sync_images(const Document&);
  // How many distinct files the source's file-name columns name, and how many are decoded.
  struct ImageCounts {
    std::size_t files{};
    std::size_t ready{};
  };
  [[nodiscard]] ImageCounts image_counts(const Uuid& source) const;
  // The source's file names that could not be shown, as resolved files with the reason.
  [[nodiscard]] std::vector<std::shared_ptr<const DataImage>> unavailable_images(const Uuid& source) const;

  // Hold (7.1): freezes what a source shows. Loads that bring other data wait instead, the newest
  // one only, and releasing shows it. Session state, like the tables: never saved, never an undo
  // step. `hold` returns whether the shown table changed.
  bool hold(const Document&, const Uuid& source, bool on);
  [[nodiscard]] bool held(const Uuid& source) const noexcept { return holds_.contains(source); }
  [[nodiscard]] bool waiting(const Uuid& source) const noexcept;

  [[nodiscard]] const DataTableEntry* find(const Uuid&) const noexcept;
  // The current pinned view; rebuilt only after a change.
  [[nodiscard]] std::shared_ptr<const DataTableSnapshot> snapshot() const;
  // Whether a reload changed data since the bytes the document holds (3.3: closing then offers
  // to save so the stored copy matches what was last shown).
  [[nodiscard]] bool unsaved(const Document&) const;
  // Save hook (3.3): gives every source of `document` the store's current bytes handle without
  // marking a change. Call it on the copy written, and after a successful save on both the
  // session document and saved_document, so the document stays unmodified.
  void adopt_into(Document&) const;

 private:
  bool parse_into(DataTableEntry&, const DataSourceIntent&);
  std::unordered_map<Uuid, DataTableEntry> entries_;
  // The held sources, each with the load that waits (none yet when empty).
  std::unordered_map<Uuid, std::optional<DataSourceLoad>> holds_;
  Uuid document_;  // The document the entries belong to; another document starts over.
  std::uint64_t next_revision_{1};
  mutable std::shared_ptr<const DataTableSnapshot> snapshot_;
  std::shared_ptr<DataImageCache> images_ = std::make_shared<DataImageCache>();
  std::vector<DataImageUse> image_uses_;
  std::uint64_t image_document_{};  // The document revision `image_uses_` was listed from.
  std::uint64_t image_tables_{};  // The table identity `image_keys_` was listed from.
  // The files each source's file-name columns name; a source too long to list is absent.
  std::unordered_map<Uuid, std::unordered_set<std::string>> image_keys_;
};

}  // namespace vecto::core
