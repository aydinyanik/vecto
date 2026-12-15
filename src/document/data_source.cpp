// Data Source records (docs/features/data-sources.md 3.1): storage, validation and readers.
#include "vecto/core/data_source.hpp"

#include "vecto/color/icc.hpp"
#include "vecto/core/data_table.hpp"
#include "vecto/core/data_url.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {

constexpr std::size_t kMaxDataSources = 4096;
constexpr std::size_t kMaxDataText = 8192;

std::string_view file_part(std::string_view path) noexcept {
  const auto slash = path.find_last_of("/\\");
  return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

bool valid_text(std::string_view text) noexcept { return text.size() <= kMaxDataText && valid_utf8(text); }

// Sources read by one graph, its Node Group definitions included.
void collect_graph_sources(const Document& doc, const NodeGraphTag& graph, std::unordered_set<Uuid>& visited,
                           std::vector<Uuid>& sources, unsigned depth) {
  if (depth > 32 || !visited.insert(graph.id).second) return;
  for (const auto& node : graph.nodes) {
    if (node.kind == PropertyGraphNodeKind::data_table && !node.data_cell.source.empty() &&
        std::ranges::find(sources, node.data_cell.source) == sources.end())
      sources.push_back(node.data_cell.source);
    if (node.kind == PropertyGraphNodeKind::group)
      if (const auto* definition = doc.find_node_group(node.group_definition))
        collect_graph_sources(doc, *definition, visited, sources, depth + 1);
  }
}

std::vector<Uuid> owner_sources(const Document& doc, const Uuid& owner) {
  std::vector<Uuid> sources;
  const auto* object = doc.object_of(owner);
  if (!object) return sources;
  std::unordered_set<Uuid> visited;
  for (const auto& attached : object->node_graphs)
    if (const auto* source = graph_instance_source(doc, attached))
      collect_graph_sources(doc, *source, visited, sources, 0);
  return sources;
}

}  // namespace

std::string_view data_reload_mode_name(DataReloadMode mode) noexcept {
  return mode == DataReloadMode::always_on ? "always_on" : "manual";
}

std::optional<DataReloadMode> data_reload_mode_from_name(std::string_view name) noexcept {
  if (name == "manual") return DataReloadMode::manual;
  if (name == "always_on") return DataReloadMode::always_on;
  return std::nullopt;
}

DataSourceBytesRef make_data_source_bytes(std::vector<std::uint8_t> bytes) {
  auto value = std::make_shared<DataSourceBytes>();
  value->digest = color::icc::sha256_hex(bytes);
  value->bytes = std::move(bytes);
  return {std::move(value)};
}

bool valid_data_digest(std::string_view digest) noexcept {
  return digest.size() == 64 &&
         std::ranges::all_of(digest, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

bool valid_data_source(const DataSourceIntent& source) noexcept {
  if (!is_uuid_v7(source.id.text()) || !valid_text(source.name) || !valid_text(source.locator) ||
      !valid_text(source.url) || !valid_text(source.files_folder) || !valid_text(source.records_path))
    return false;
  if (!valid_data_json_path(source.records_path)) return false;
  if (!source.locator.empty() && !source.url.empty()) return false;
  if (!source.url.empty() && !source.url.starts_with("https://") && !source.url.starts_with("http://")) return false;
  if (!std::isfinite(source.poll_seconds) || source.poll_seconds < kDataSourcePollStoredMinimum ||
      source.poll_seconds > kDataSourcePollMaximum)
    return false;
  if (source.data) {
    if (!valid_data_digest(source.data->digest) || source.data->bytes.size() > kDataSourceMaxBytes) return false;
  }
  return true;
}

void follow_relinked_format(DataSourceIntent& source) {
  const bool web = !source.url.empty();
  const auto implied = web ? data_format_from_url(source.url) : data_format_from_path(source.locator);
  if (implied == DataFormat::json) {
    if (source.format == DataFormat::json) return;
    source.format = DataFormat::json;
    source.records_path.clear();
    source.decimal = DataDecimal::point;
  } else if (source.format == DataFormat::json && !web) {
    // A web address without a .json ending can still answer with JSON; a file's extension decides.
    source.format = implied;
    source.records_path.clear();
  }
}

std::string data_source_location_key(const DataSourceIntent& source) {
  // A Google Sheets link and its tab form one key (8.2), whichever link form was pasted.
  if (const auto sheet = google_sheet_link(source.url)) return "sheet:" + sheet->id + "#" + sheet->gid;
  if (!source.url.empty()) return "url:" + source.url;
  if (source.locator.empty()) return {};
  auto path = source.locator;
#ifdef _WIN32
  for (auto& c : path) {
    if (c == '\\') c = '/';
    else if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
#endif
  return "file:" + path;
}

std::string data_source_default_name(const DataSourceIntent& source) {
  if (data_url_is_sheet(source.url)) return "Google Sheet";
  auto name = std::string(file_part(source.url.empty() ? source.locator : std::string_view(source.url)));
  if (const auto query = name.find_first_of("?#"); query != std::string::npos) name.resize(query);
  if (source.url.empty())
    if (const auto dot = name.find_last_of('.'); dot != std::string::npos && dot > 0) name.resize(dot);
  return name.empty() ? std::string("Data") : name;
}

std::span<const DataSourceIntent> DataFamily::sources() const noexcept { return doc().data_sources_.values(); }

const DataSourceIntent* DataFamily::find(const Uuid& id) const noexcept {
  if (id.empty()) return nullptr;
  const auto& values = doc().data_sources_.values();
  const auto found = std::ranges::find(values, id, &DataSourceIntent::id);
  return found == values.end() ? nullptr : &*found;
}

const DataSourceIntent* DataFamily::find_location(std::string_view key) const noexcept {
  if (key.empty()) return nullptr;
  for (const auto& source : doc().data_sources_.values())
    if (data_source_location_key(source) == key) return &source;
  return nullptr;
}

Uuid DataFamily::add(DataSourceIntent source) {
  if (source.id.empty()) source.id = make_uuid_v7();
  if (source.name.empty()) source.name = data_source_default_name(source);
  if (!valid_data_source(source) || find(source.id) || doc().contains_node(source.id) ||
      doc().data_sources_.size() >= kMaxDataSources)
    return {};
  const auto id = source.id;
  doc().data_sources_.push_back(std::move(source));
  doc().mark_paint_changed(data_source_readers(doc(), id));
  return id;
}

bool DataFamily::replace(DataSourceIntent source) {
  const auto* current = find(source.id);
  if (!current || !valid_data_source(source)) return false;
  if (*current == source && current->data.value == source.data.value) return true;
  const auto at = static_cast<std::size_t>(current - doc().data_sources_.values().data());
  const auto id = source.id;
  doc().data_sources_.write()[at] = std::move(source);
  doc().mark_paint_changed(data_source_readers(doc(), id));
  return true;
}

bool DataFamily::remove(const Uuid& id) {
  if (!find(id)) return false;
  const auto readers = data_source_readers(doc(), id);
  (void)doc().data_sources_.erase_if([&](const DataSourceIntent& source) { return source.id == id; });
  doc().mark_paint_changed(readers);
  return true;
}

void DataFamily::adopt_bytes(const Uuid& id, DataSourceBytesRef bytes) {
  const auto* current = find(id);
  if (!current || current->data.value == bytes.value) return;
  const auto at = static_cast<std::size_t>(current - doc().data_sources_.values().data());
  doc().data_sources_.write()[at].data = std::move(bytes);
}

bool valid_data_sources(const Document& doc) {
  const auto sources = doc.data.sources();
  if (sources.size() > kMaxDataSources) return false;
  std::unordered_set<Uuid> ids;
  for (const auto& source : sources)
    if (!valid_data_source(source) || !ids.insert(source.id).second) return false;
  return true;
}

std::vector<Uuid> data_source_readers(const Document& doc, const Uuid& source) {
  std::vector<Uuid> owners;
  if (source.empty()) return owners;
  // Data Source Fields (9) read the source directly; their consumers follow by dependency.
  for (const auto& field : doc.fields())
    if (field.kind == FieldKind::data_source && field.data_source.source == source) owners.push_back(field.id);
  if (!doc.has_node_graphs()) return owners;
  for (const auto& owner : graph_objects(doc)) {
    const auto sources = owner_sources(doc, owner);
    if (std::ranges::find(sources, source) != sources.end()) owners.push_back(owner);
  }
  return owners;
}

std::vector<DataSourceReaders> data_source_reader_index(const Document& doc) {
  std::vector<DataSourceReaders> index;
  for (const auto& source : doc.data.sources()) index.push_back({source.id, {}});
  if (index.empty()) return index;
  for (const auto& field : doc.fields())
    if (field.kind == FieldKind::data_source)
      if (const auto found = std::ranges::find(index, field.data_source.source, &DataSourceReaders::source);
          found != index.end())
        found->owners.push_back(field.id);
  if (!doc.has_node_graphs()) return index;
  for (const auto& owner : graph_objects(doc))
    for (const auto& source : owner_sources(doc, owner))
      if (const auto found = std::ranges::find(index, source, &DataSourceReaders::source); found != index.end())
        found->owners.push_back(owner);
  return index;
}

bool transfer_data_sources(const Document& source, Document& target, const std::vector<Uuid>& owners) {
  std::unordered_map<Uuid, Uuid> mapped;
  const auto target_of = [&](const Uuid& id) -> std::optional<Uuid> {
    if (const auto found = mapped.find(id); found != mapped.end()) return found->second;
    const auto* record = source.data.find(id);
    if (!record) return std::nullopt;
    const auto key = data_source_location_key(*record);
    const auto* existing = key.empty() ? nullptr : target.data.find_location(key);
    if (!existing) {
      if (const auto* same = target.data.find(id); same && *same == *record) existing = same;
    }
    Uuid result;
    if (existing) {
      result = existing->id;
    } else {
      auto copy = *record;
      if (target.data.find(copy.id) || target.contains_node(copy.id)) copy.id = make_uuid_v7();
      result = target.data.add(std::move(copy));
      if (result.empty()) return std::nullopt;
    }
    mapped.emplace(id, result);
    return result;
  };
  for (const auto& owner : owners) {
    // A copied Data Source Field reads the target's copy of its source.
    if (const auto* field = target.find_field(owner); field && !field->data_source.source.empty()) {
      const auto to = target_of(field->data_source.source);
      if (to && *to != field->data_source.source) {
        auto copy = *field;
        copy.data_source.source = *to;
        if (!target.replace_field(owner, std::move(copy))) return false;
      }
    }
    const auto* object = target.object_of(owner);
    if (!object || object->node_graphs.empty()) continue;
    auto graphs = object->node_graphs;
    bool changed = false;
    for (auto& graph : graphs) {
      for (auto& node : graph.nodes) {
        if (node.kind != PropertyGraphNodeKind::data_table || node.data_cell.source.empty()) continue;
        const auto to = target_of(node.data_cell.source);
        if (!to) continue;  // Unknown in the source too: the reader stays with Valid false.
        if (*to != node.data_cell.source) {
          node.data_cell.source = *to;
          changed = true;
        }
      }
    }
    if (changed && !target.replace_node_graphs(owner, std::move(graphs))) return false;
  }
  return true;
}

}  // namespace vecto::core
