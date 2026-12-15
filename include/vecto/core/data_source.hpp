#pragma once
// Data Sources (docs/features/data-sources.md 3.1): document-level records with a location,
// parse options, a reload mode and an embedded copy of the last loaded bytes. Not scene
// objects. The parsed table is session state (data_table_store.hpp), never stored here.
// Reached as `document.data`.
#include "vecto/core/data_format.hpp"
#include "vecto/core/document_value_types.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

class Document;

enum class DataReloadMode : std::uint8_t { manual, always_on };
[[nodiscard]] std::string_view data_reload_mode_name(DataReloadMode) noexcept;
[[nodiscard]] std::optional<DataReloadMode> data_reload_mode_from_name(std::string_view) noexcept;

inline constexpr double kDataSourcePollDefault = 30.0;  // Owner 2026-12-14: polling must not tax the system or the host.
inline constexpr double kDataSourcePollMinimum = 10.0;  // Edits; shorter stored values poll at this.
inline constexpr double kDataSourcePollStoredMinimum = 2.0;  // Files saved before 2026-12-14 still load.
inline constexpr double kDataSourcePollMaximum = 86400.0;

// Immutable loaded bytes and their SHA-256 (lowercase hex). A source over the 16 MiB embed
// bound, or one whose stored copy was not embedded, keeps the digest with no bytes.
struct DataSourceBytes final {
  std::string digest;
  std::vector<std::uint8_t> bytes;
};
// Shared value handle; copies share the bytes and equality compares the digest.
struct DataSourceBytesRef final {
  std::shared_ptr<const DataSourceBytes> value;
  [[nodiscard]] explicit operator bool() const noexcept { return value != nullptr; }
  [[nodiscard]] const DataSourceBytes* operator->() const noexcept { return value.get(); }
  [[nodiscard]] std::string_view digest() const noexcept { return value ? std::string_view(value->digest) : std::string_view{}; }
  [[nodiscard]] bool has_bytes() const noexcept { return value && !value->bytes.empty(); }
  friend bool operator==(const DataSourceBytesRef& a, const DataSourceBytesRef& b) noexcept {
    return a.digest() == b.digest();
  }
};
// Makes a handle for `bytes`, computing its digest.
[[nodiscard]] DataSourceBytesRef make_data_source_bytes(std::vector<std::uint8_t> bytes);
[[nodiscard]] bool valid_data_digest(std::string_view digest) noexcept;

struct DataSourceIntent final {
  Uuid id;
  std::string name;
  // Location: a file (`locator`, absolute in the session, with the shared reference path
  // contract's `relative_path`) or an http(s) URL (DATA-001b). Exactly one is set; both may
  // be empty only for a source whose location was cleared.
  std::string locator;
  bool relative_path{true};
  std::string url;
  DataFormat format{DataFormat::csv};
  bool header{true};
  // Stored resolved at the first load; never re-detected by Reload.
  DataDelimiter delimiter{DataDelimiter::comma};
  DataEncoding encoding{DataEncoding::utf8};
  DataDecimal decimal{DataDecimal::point};
  // JSON: the path of the list whose items are the rows (4.5); empty = the whole document.
  std::string records_path;
  DataReloadMode reload{DataReloadMode::manual};
  double poll_seconds{kDataSourcePollDefault};  // URLs with Always On (DATA-001b).
  // Base folder for cells used as file names (DATA-003); stored now, unused in DATA-001.
  std::string files_folder;
  bool files_folder_relative{true};
  DataSourceBytesRef data;
  friend bool operator==(const DataSourceIntent&, const DataSourceIntent&) = default;
};

[[nodiscard]] bool valid_data_source(const DataSourceIntent&) noexcept;
// The source's identity for paste matching and deduplication: its locator, or its URL.
[[nodiscard]] std::string data_source_location_key(const DataSourceIntent&);
// Takes the format a relinked location implies when it changes to or from JSON: a JSON source
// cannot read a .csv file and the other way around. Other relinks keep the stored options.
void follow_relinked_format(DataSourceIntent&);
// The default name: the file stem, the URL's last path part, or "Google Sheet" for a sheet link.
[[nodiscard]] std::string data_source_default_name(const DataSourceIntent&);

// Document's Data Source family, reached as `document.data`. It holds only a reference to
// its Document (see detail::DocumentFamilies). Mutations validate first and commit in full;
// they mark the readers changed so the evaluator re-runs them.
class DataFamily final {
 public:
  explicit DataFamily(Document& document) noexcept : document_(document) {}
  DataFamily(const DataFamily&) = delete;
  DataFamily& operator=(const DataFamily&) = delete;

  [[nodiscard]] std::span<const DataSourceIntent> sources() const noexcept;
  [[nodiscard]] const DataSourceIntent* find(const Uuid&) const noexcept;
  // The first source with this location key (data_source_location_key), if any.
  [[nodiscard]] const DataSourceIntent* find_location(std::string_view key) const noexcept;
  // Assigns a fresh id when empty; returns the id, or empty on rejection.
  [[nodiscard]] Uuid add(DataSourceIntent);
  // Replaces the record with the same id (options, name, location, bytes).
  [[nodiscard]] bool replace(DataSourceIntent);
  [[nodiscard]] bool remove(const Uuid&);
  // Sets the bytes handle of every listed source without marking a change: the save path
  // (3.3) adopts the store's bytes so the document stays clean. Unknown ids are ignored.
  void adopt_bytes(const Uuid&, DataSourceBytesRef);

 private:
  [[nodiscard]] Document& doc() noexcept { return document_; }
  [[nodiscard]] const Document& doc() const noexcept { return document_; }
  Document& document_;
};

[[nodiscard]] bool valid_data_sources(const Document&);

// Readers (5, 10.1): Data Source Fields reading the source, and graph owners whose node graphs
// (attached, instanced or through Node Group definitions) hold a Data Table node reading it.
// The "Used by" list.
[[nodiscard]] std::vector<Uuid> data_source_readers(const Document&, const Uuid& source);
// Every source id with its reader owners, built in one scan (the invalidation index).
struct DataSourceReaders final {
  Uuid source;
  std::vector<Uuid> owners;
};
[[nodiscard]] std::vector<DataSourceReaders> data_source_reader_index(const Document&);
// Copy and paste (12): brings the sources read by the graphs and Data Source Fields of `owners` (already copied into
// `target`) from `source`. A source with the same path or URL in `target` is reused; otherwise
// the record is copied (under a new id when its id is taken). Readers are remapped.
[[nodiscard]] bool transfer_data_sources(const Document& source, Document& target, const std::vector<Uuid>& owners);

}  // namespace vecto::core
