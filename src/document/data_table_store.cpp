// Data Source runtime state (docs/features/data-sources.md 3.2, 3.3, 7, 10.1).
#include "vecto/core/data_table_store.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/node_graph_data.hpp"
#include "vecto/core/references.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>

namespace vecto::core {
namespace {

std::int64_t now_seconds() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// Whether bytes a server or file calls CSV are a JSON document (3.1: "then sniff").
bool looks_like_json(std::span<const std::uint8_t> bytes) {
  const auto text = decode_data_text(bytes, detect_data_encoding(bytes));
  const auto first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos || (text[first] != '{' && text[first] != '[')) return false;
  std::string error;
  return DataJson::parse(text, error) != nullptr;
}

void record(DataTableEntry& entry, DataParseResult parsed) {
  if (!parsed.table) {
    entry.status = DataSourceStatus::error;
    entry.message = parsed.error;
    return;
  }
  entry.table = std::move(parsed.table);
  entry.decimal = parsed.decimal;
  entry.warnings = std::move(parsed.warnings);
  entry.status = entry.warnings.empty() ? DataSourceStatus::ok : DataSourceStatus::warning;
  entry.message = entry.warnings.empty() ? std::string{} : entry.warnings.front();
}

}  // namespace

std::string_view data_source_status_name(DataSourceStatus status) noexcept {
  switch (status) {
    case DataSourceStatus::ok: return "ok";
    case DataSourceStatus::warning: return "warning";
    case DataSourceStatus::error: return "error";
    case DataSourceStatus::offline: return "offline";
    case DataSourceStatus::missing: return "missing";
  }
  return "ok";
}

const DataTableEntry* DataTableSnapshot::find(const Uuid& id) const noexcept {
  const auto found = entries_.find(id);
  return found == entries_.end() ? nullptr : &found->second;
}

std::shared_ptr<const DataTableSnapshot> DataTableSnapshot::from_document(const Document& document) {
  DataTableStore store;
  (void)store.sync(document);
  return store.snapshot();
}

std::shared_ptr<const DataImage> DataTableSnapshot::image(const std::string& file) const {
  if (file.empty()) return nullptr;
  if (images_) {
    if (const auto found = images_->find(data_image_key(file)); found != images_->end()) {
      static std::atomic<std::uint64_t> clock;
      found->second->last_used = ++clock;
      return found->second;
    }
  }
  if (image_cache_ && image_cache_->request(file)) images_requested_ = true;
  return nullptr;
}

std::shared_ptr<const DataTableSnapshot> DataTableSnapshot::with_requested_images(
    const DataTableSnapshot& snapshot, std::stop_token stop, std::chrono::steady_clock::time_point deadline,
    bool& timed_out) {
  timed_out = false;
  if (!snapshot.images_requested_ || !snapshot.image_cache_) return nullptr;
  if (!snapshot.image_cache_->wait(stop, deadline)) {
    timed_out = !stop.stop_requested();
    return nullptr;
  }
  auto result = std::make_shared<DataTableSnapshot>();
  result->entries_ = snapshot.entries_;
  result->identity_ = snapshot.identity_;
  result->image_cache_ = snapshot.image_cache_;
  // Pinned images win: a file changed on disk since the job started does not mix into it.
  auto images = std::make_shared<DataImageMap>(*snapshot.image_cache_->images());
  if (snapshot.images_)
    for (const auto& [key, image] : *snapshot.images_) images->insert_or_assign(key, image);
  result->images_ = std::move(images);
  return result;
}

DataParseOptions data_parse_options(const DataSourceIntent& source) {
  DataParseOptions options;
  options.format = source.format;
  options.header = source.header;
  options.delimiter = source.delimiter;
  options.encoding = source.encoding;
  options.decimal = source.decimal;
  options.records_path = source.records_path;
  return options;
}

std::optional<std::vector<std::uint8_t>> read_data_file(const std::string& path, std::string& error) {
  std::ifstream in(reference_file_path(path), std::ios::binary | std::ios::ate);
  if (!in) {
    error = "The file is missing or cannot be read";
    return std::nullopt;
  }
  const auto end = in.tellg();
  if (end < 0) {
    error = "The file cannot be read";
    return std::nullopt;
  }
  if (static_cast<std::uint64_t>(end) > kDataSourceMaxBytes) {
    error = "The file is larger than 64 MiB";
    return std::nullopt;
  }
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(end));
  in.seekg(0);
  if (!bytes.empty() && !in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
    error = "The file cannot be read";
    return std::nullopt;
  }
  return bytes;
}

DataSourceLoad parse_data_source_load(const DataSourceIntent& source, DataSourceBytesRef bytes) {
  DataSourceLoad load;
  load.source = source.id;
  load.options = data_parse_options(source);
  if (bytes) load.parsed = parse_data_table(bytes->bytes, load.options);
  load.bytes = std::move(bytes);
  return load;
}

DataSourceLoad read_data_source_file(const DataSourceIntent& source) {
  DataSourceLoad load;
  load.source = source.id;
  load.options = data_parse_options(source);
  if (source.locator.empty()) {
    load.error = source.url.empty() ? "The source has no location" : "URL sources are fetched by the desktop";
    load.missing = source.url.empty();
    return load;
  }
  auto bytes = read_data_file(source.locator, load.error);
  if (!bytes) {
    load.missing = true;
    return load;
  }
  return parse_data_source_load(source, make_data_source_bytes(std::move(*bytes)));
}

DataSourceLoad read_new_data_source_file(const DataSourceIntent& source) {
  DataSourceLoad load;
  load.source = source.id;
  auto bytes = read_data_file(source.locator, load.error);
  if (!bytes) {
    load.missing = true;
    return load;
  }
  return detect_new_data_source(source, std::move(*bytes));
}

DataSourceLoad detect_new_data_source(const DataSourceIntent& source, std::vector<std::uint8_t> bytes) {
  DataSourceLoad load;
  load.source = source.id;
  load.bytes = make_data_source_bytes(std::move(bytes));
  // Unset delimiter, encoding and decimal are detected; the load keeps the values found.
  DataParseOptions detect;
  detect.format = source.format;
  if (detect.format == DataFormat::csv && looks_like_json(load.bytes->bytes)) detect.format = DataFormat::json;
  detect.header = source.header;
  load.parsed = parse_data_table(load.bytes->bytes, detect);
  load.options = detect;
  load.options.delimiter = load.parsed.delimiter;
  load.options.encoding = load.parsed.encoding;
  load.options.decimal = load.parsed.decimal;
  load.options.records_path = load.parsed.records_path;
  return load;
}

bool DataTableStore::parse_into(DataTableEntry& entry, const DataSourceIntent& source) {
  entry.parsed = data_parse_options(source);
  if (!entry.bytes.has_bytes()) {
    entry.table.reset();
    entry.status = DataSourceStatus::missing;
    entry.message = entry.bytes ? "The data was not embedded; reload the source" : "No data loaded";
    return true;
  }
  record(entry, parse_data_table(entry.bytes->bytes, entry.parsed));
  return true;
}

std::vector<Uuid> DataTableStore::sync(const Document& document) {
  std::vector<Uuid> changed;
  if (document.id() != document_) {
    for (const auto& [id, entry] : entries_) changed.push_back(id);
    entries_.clear();
    holds_.clear();
    images_->clear();
    snapshot_.reset();
    document_ = document.id();
  }
  const auto sources = document.data.sources();
  for (auto it = entries_.begin(); it != entries_.end();) {
    if (!document.data.find(it->first)) {
      changed.push_back(it->first);
      holds_.erase(it->first);
      it = entries_.erase(it);
    } else {
      ++it;
    }
  }
  for (const auto& source : sources) {
    auto found = entries_.find(source.id);
    auto folder = data_files_folder(source);
    if (found == entries_.end()) {
      DataTableEntry entry;
      entry.files_folder = std::move(folder);
      entry.bytes = source.data;
      (void)parse_into(entry, source);
      entry.revision = next_revision_++;
      entries_.emplace(source.id, std::move(entry));
      changed.push_back(source.id);
      continue;
    }
    auto& entry = found->second;
    if (entry.files_folder != folder) {
      // The same names are other files now: readers evaluate again.
      entry.files_folder = std::move(folder);
      entry.revision = next_revision_++;
      changed.push_back(source.id);
      snapshot_.reset();
    }
    // A store without bytes takes newly embedded ones (paste, undo of a removal, relinked copy).
    if (!entry.bytes.has_bytes() && source.data.has_bytes()) entry.bytes = source.data;
    else if (entry.parsed == data_parse_options(source)) continue;
    (void)parse_into(entry, source);
    entry.revision = next_revision_++;
    changed.push_back(source.id);
  }
  if (!changed.empty()) snapshot_.reset();
  return changed;
}

bool DataTableStore::apply(const Document& document, DataSourceLoad load) {
  const auto* source = document.data.find(load.source);
  if (!source) return false;
  auto& entry = entries_[load.source];
  snapshot_.reset();
  if (load.unchanged && entry.table) {
    // 304 Not Modified (4.2): the data is current.
    entry.status = entry.warnings.empty() ? DataSourceStatus::ok : DataSourceStatus::warning;
    entry.message = entry.warnings.empty() ? std::string{} : entry.warnings.front();
    entry.loaded_at = now_seconds();
    return false;
  }
  if (!load.bytes) {
    // A failed read keeps the last data (7): Missing for files, Offline for a failed fetch (4.2).
    entry.status = load.offline ? DataSourceStatus::offline
                   : load.missing ? DataSourceStatus::missing
                                  : DataSourceStatus::error;
    entry.message = load.error;
    return false;
  }
  const auto options = load.options;
  const bool same = entry.table && entry.bytes.digest() == load.bytes.digest() && entry.parsed == options;
  const auto hold = holds_.find(load.source);
  if (same) {
    // The feed is back to what is shown: nothing waits any more.
    if (hold != holds_.end()) hold->second.reset();
    // Unchanged bytes skip the parse and keep the revision (4.2).
    entry.status = entry.warnings.empty() ? DataSourceStatus::ok : DataSourceStatus::warning;
    entry.message = entry.warnings.empty() ? std::string{} : entry.warnings.front();
    entry.loaded_at = now_seconds();
    return false;
  }
  if (!load.parsed.table) {
    entry.status = DataSourceStatus::error;
    entry.message = load.parsed.error.empty() ? load.error : load.parsed.error;
    return false;
  }
  if (hold != holds_.end() && entry.table) {
    entry.status = entry.warnings.empty() ? DataSourceStatus::ok : DataSourceStatus::warning;
    entry.message = entry.warnings.empty() ? std::string{} : entry.warnings.front();
    hold->second = std::move(load);
    return false;
  }
  entry.bytes = std::move(load.bytes);
  entry.parsed = options;
  record(entry, std::move(load.parsed));
  entry.loaded_at = now_seconds();
  entry.revision = next_revision_++;
  return true;
}

bool DataTableStore::hold(const Document& document, const Uuid& source, bool on) {
  const auto* intent = document.data.find(source);
  if (!intent) return false;
  if (on) {
    holds_.try_emplace(source);
    return false;
  }
  auto released = holds_.extract(source);
  if (released.empty() || !released.mapped()) return false;
  auto load = std::move(*released.mapped());
  // An option edited during the hold applies to the data that waited as well.
  if (load.options != data_parse_options(*intent)) load = parse_data_source_load(*intent, std::move(load.bytes));
  return apply(document, std::move(load));
}

bool DataTableStore::waiting(const Uuid& source) const noexcept {
  const auto found = holds_.find(source);
  return found != holds_.end() && found->second.has_value();
}

bool DataTableStore::reload(const Document& document, const Uuid& source, std::vector<std::uint8_t> bytes) {
  const auto* intent = document.data.find(source);
  if (!intent) return false;
  return apply(document, parse_data_source_load(*intent, make_data_source_bytes(std::move(bytes))));
}

bool DataTableStore::reload_from_file(const Document& document, const Uuid& source) {
  const auto* intent = document.data.find(source);
  if (!intent) return false;
  return apply(document, read_data_source_file(*intent));
}

void DataTableStore::set_status(const Uuid& source, DataSourceStatus status, std::string message) {
  const auto found = entries_.find(source);
  if (found == entries_.end()) return;
  found->second.status = status;
  found->second.message = std::move(message);
  snapshot_.reset();
}

void DataTableStore::clear() noexcept {
  entries_.clear();
  holds_.clear();
  images_->clear();
  snapshot_.reset();
}

const DataTableEntry* DataTableStore::find(const Uuid& id) const noexcept {
  const auto found = entries_.find(id);
  return found == entries_.end() ? nullptr : &found->second;
}

std::shared_ptr<const DataTableSnapshot> DataTableStore::snapshot() const {
  auto images = images_->images();
  if (snapshot_ && snapshot_->images_ == images) return snapshot_;
  auto snapshot = std::make_shared<DataTableSnapshot>();
  snapshot->entries_ = entries_;
  snapshot->image_cache_ = images_;
  std::uint64_t identity = 1469598103934665603ULL;
  // Order-independent fold: XOR of each (id, revision) mix.
  for (const auto& [id, entry] : entries_) {
    std::uint64_t mix = std::hash<Uuid>{}(id) ^ (entry.revision * 0x9e3779b97f4a7c15ULL);
    mix ^= mix >> 31;
    identity ^= mix * 0xbf58476d1ce4e5b9ULL;
  }
  // A published image changes the frames that show it (the playback cache identity).
  if (!images->empty()) identity ^= (images_->revision() + 1) * 0x94d049bb133111ebULL;
  snapshot->images_ = std::move(images);
  snapshot->identity_ = identity;
  snapshot_ = std::move(snapshot);
  return snapshot_;
}

void DataTableStore::sync_images(const Document& document) {
  // Longer columns are not listed on this thread: their files stay until the link is removed.
  constexpr std::size_t kListedRows = 20000;
  if (images_->empty()) return;
  std::uint64_t tables{};
  for (const auto& [id, entry] : entries_) tables = std::max(tables, entry.revision);
  const auto revision = document.mutation_revision();
  if (revision == image_document_ && tables == image_tables_) return;
  image_document_ = revision;
  auto uses = data_image_uses(document);
  if (uses == image_uses_ && tables == image_tables_) return;
  image_uses_ = std::move(uses);
  image_tables_ = tables;
  image_keys_.clear();
  bool listed = true;
  std::unordered_set<std::string> keys;
  for (const auto& use : image_uses_) {
    const auto* entry = find(use.source);
    if (use.source.empty() || use.by_path || (entry && entry->table && entry->table->row_count() > kListedRows)) {
      listed = false;
      continue;
    }
    if (!entry || !entry->table) continue;
    const auto column = resolve_data_column(*entry->table, use.column);
    if (!column.column) continue;
    auto& own = image_keys_[use.source];
    for (std::size_t row = 0; row < entry->table->row_count(); ++row)
      own.insert(data_image_key(resolve_data_file(entry->files_folder, entry->table->cell(row, *column.column))));
    keys.insert(own.begin(), own.end());
  }
  if (listed) images_->retain(keys);
}

DataTableStore::ImageCounts DataTableStore::image_counts(const Uuid& source) const {
  ImageCounts counts;
  const auto keys = image_keys_.find(source);
  if (keys == image_keys_.end()) return counts;
  const auto images = images_->images();
  for (const auto& key : keys->second) {
    if (key.empty()) continue;
    ++counts.files;
    const auto found = images->find(key);
    if (found != images->end() && found->second->status == DataImageStatus::ready) ++counts.ready;
  }
  return counts;
}

std::vector<std::shared_ptr<const DataImage>> DataTableStore::unavailable_images(const Uuid& source) const {
  std::vector<std::shared_ptr<const DataImage>> result;
  if (std::ranges::find(image_uses_, source, &DataImageUse::source) == image_uses_.end()) return result;
  const auto keys = image_keys_.find(source);
  for (const auto& [key, image] : *images_->images())
    if (image->status != DataImageStatus::ready && (keys == image_keys_.end() || keys->second.contains(key)))
      result.push_back(image);
  std::ranges::sort(result, {}, &DataImage::file);
  return result;
}

bool DataTableStore::unsaved(const Document& document) const {
  for (const auto& source : document.data.sources()) {
    const auto* entry = find(source.id);
    if (entry && entry->bytes && entry->bytes.digest() != source.data.digest()) return true;
  }
  return false;
}

void DataTableStore::adopt_into(Document& document) const {
  for (const auto& [id, entry] : entries_)
    if (entry.bytes) document.data.adopt_bytes(id, entry.bytes);
}

}  // namespace vecto::core
