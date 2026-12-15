// Data Source commands (docs/features/data-sources.md 3, 5, 7, 8).
#include "vecto/core/data_source_commands.hpp"

#include "vecto/core/data_cell_conversion.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/references.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <optional>
#include <string>

namespace vecto::core {
namespace {

ActionResult failure(std::string message) { return {false, std::move(message)}; }
ActionResult success() { return {true, {}}; }

// The record options a load detected (3.1: stored resolved at the first load).
void take_detected(DataSourceIntent& record, const DataSourceLoad& load) {
  record.delimiter = load.parsed.delimiter;
  record.encoding = load.parsed.encoding;
  record.decimal = load.parsed.decimal;
  if (load.options.format == DataFormat::json) {
    record.format = DataFormat::json;
    record.records_path = load.parsed.records_path;
  }
  record.data = load.bytes;
}

std::string pushed_text(const DataPushCell& cell, DataDecimal decimal) {
  if (const auto* text = std::get_if<std::string>(&cell)) return *text;
  std::array<char, 32> digits{};
  const auto written = std::to_chars(digits.data(), digits.data() + digits.size(), std::get<double>(cell));
  std::string text(digits.data(), written.ptr);
  if (decimal == DataDecimal::comma) std::ranges::replace(text, '.', ',');
  return text;
}

void append_pushed_cell(std::string& out, std::string_view cell, char delimiter) {
  const bool quoted = cell.find(delimiter) != std::string_view::npos || cell.find_first_of("\"\r\n") != std::string_view::npos;
  if (!quoted) {
    out += cell;
    return;
  }
  out += '"';
  for (const char c : cell) {
    if (c == '"') out += '"';
    out += c;
  }
  out += '"';
}

// The bytes a file with this data would hold, in the source's own format, so parsing, saving and
// option edits treat pushed data like any other. Text formats get a UTF-8 byte order mark: the
// source's stored encoding may be another one.
std::optional<std::vector<std::uint8_t>> pushed_bytes(const DataSourceIntent& record, const DataPush& data,
                                                      const DataTable* current, std::string& error) {
  const auto refuse = [&](const char* message) {
    error = message;
    return std::nullopt;
  };
  if (record.format == DataFormat::unknown) return refuse("Unsupported format");
  std::string text;
  if (record.format == DataFormat::json) {
    if (!data.json) return refuse("This is a JSON source: push json, not rows");
    text = *data.json;
  } else {
    if (data.json) return refuse("This source holds rows: push rows, not json");
    const char delimiter = record.format == DataFormat::tsv ? '\t' : data_delimiter_char(record.delimiter);
    const auto line = [&](const auto& cells, const auto& text_of) {
      for (std::size_t at = 0; at < cells.size(); ++at) {
        if (at) text += delimiter;
        append_pushed_cell(text, text_of(cells[at]), delimiter);
      }
      text += "\n";
    };
    text = "\xEF\xBB\xBF";
    if (record.header) {
      std::vector<std::string> titles;
      if (data.titles) titles = *data.titles;
      else if (current) titles.assign(current->titles().begin(), current->titles().end());
      if (titles.empty()) return refuse("Give the column titles: the source's first row is its header");
      line(titles, [](const std::string& title) -> const std::string& { return title; });
    } else if (data.titles) {
      return refuse("The source has no header row, so it takes no column titles");
    }
    for (const auto& row : data.rows) {
      const bool finite = std::ranges::all_of(row, [](const DataPushCell& cell) {
        const auto* number = std::get_if<double>(&cell);
        return !number || std::isfinite(*number);
      });
      if (!finite) return refuse("A pushed number is not finite");
      line(row, [&](const DataPushCell& cell) { return pushed_text(cell, record.decimal); });
    }
  }
  if (text.size() > kDataSourceMaxBytes) return refuse("The data is larger than 64 MiB");
  // Nothing outside the document holds this data, so it has to fit in the saved copy (10.2).
  if (record.locator.empty() && record.url.empty() && text.size() > kDataSourceMaxEmbeddedBytes)
    return refuse("A source without a file holds at most 16 MiB");
  return std::vector<std::uint8_t>(text.begin(), text.end());
}

}  // namespace

const DataTableStore& DataSourceCommands::store() const noexcept { return editor_.session_.data_tables; }

const DataTableEntry* DataSourceCommands::entry(const Uuid& source) const noexcept {
  return editor_.session_.data_tables.find(source);
}

std::vector<Uuid> DataSourceCommands::used_by(const Uuid& source) const {
  return data_source_readers(editor_.session_.document, source);
}

bool DataSourceCommands::unsaved_data() const { return editor_.session_.data_tables.unsaved(editor_.session_.document); }

ActionResult DataSourceCommands::add_file(const std::string& path, Uuid* created, bool relative_path) {
  DataSourceIntent record;
  record.locator = path;
  record.relative_path = relative_path;
  record.format = data_format_from_path(path);
  if (const auto* existing = editor_.session_.document.data.find_location(data_source_location_key(record))) {
    if (created) *created = existing->id;
    return success();
  }
  if (!reference_file_path(path).is_absolute()) return failure("The data file path must be absolute");
  auto load = read_new_data_source_file(record);
  if (!load.bytes) return failure(load.error);
  return add_loaded(std::move(record), std::move(load), created);
}

ActionResult DataSourceCommands::add_loaded(DataSourceIntent record, DataSourceLoad load, Uuid* created) {
  if (!load.bytes) return failure(load.error.empty() ? "No data was loaded" : load.error);
  if (!load.parsed.table) return failure(load.parsed.error.empty() ? "The data could not be read" : load.parsed.error);
  if (const auto* existing = editor_.session_.document.data.find_location(data_source_location_key(record))) {
    if (created) *created = existing->id;
    return success();
  }
  take_detected(record, load);
  record.id = make_uuid_v7();
  if (record.name.empty()) record.name = data_source_default_name(record);
  const auto id = record.id;
  auto result = editor_.structural_action("Add Data Source", [&] {
    return !editor_.session_.document.data.add(std::move(record)).empty();
  });
  if (!result.ok) return result;
  // The record's bytes already seed the store; the load's detection is the stored state.
  (void)editor_.session_.data_tables.sync(editor_.session_.document);
  load.source = id;
  (void)editor_.session_.data_tables.apply(editor_.session_.document, std::move(load));
  editor_.evaluate();
  if (created) *created = id;
  return result;
}

ActionResult DataSourceCommands::edit(const Uuid& source, const DataSourceEdit& change) {
  const auto* current = editor_.session_.document.data.find(source);
  if (!current) return failure("Data Source is missing");
  auto next = *current;
  if (change.name) next.name = *change.name;
  if (change.format) next.format = *change.format;
  if (change.header) next.header = *change.header;
  if (change.delimiter) next.delimiter = *change.delimiter;
  if (change.encoding) next.encoding = *change.encoding;
  if (change.decimal) next.decimal = *change.decimal;
  if (change.records_path) {
    if (!valid_data_json_path(*change.records_path)) return failure("Records is a path such as groups[0].teams");
    next.records_path = *change.records_path;
  }
  if (change.reload) next.reload = *change.reload;
  if (change.poll_seconds) {
    if (!(*change.poll_seconds >= kDataSourcePollMinimum && *change.poll_seconds <= kDataSourcePollMaximum))
      return failure("Poll every must be between 10 seconds and 24 hours");
    next.poll_seconds = *change.poll_seconds;
  }
  if (change.files_folder) {
    if (!change.files_folder->empty() && !reference_file_path(*change.files_folder).is_absolute())
      return failure("The Files Folder must be an absolute path");
    next.files_folder = *change.files_folder;
  }
  if (change.files_folder_relative) next.files_folder_relative = *change.files_folder_relative;
  if (change.locator) {
    if (!change.locator->empty() && !reference_file_path(*change.locator).is_absolute())
      return failure("The data file path must be absolute");
    next.locator = *change.locator;
    next.url.clear();
  }
  if (change.relative_path) next.relative_path = *change.relative_path;
  if (change.url) {
    next.url = *change.url;
    next.locator.clear();
  }
  if (!valid_data_source(next)) return failure("Invalid Data Source settings");
  if (next == *current) return failure("Data Source edit made no change");
  const bool relinked = next.locator != current->locator || next.url != current->url;
  if (relinked && !change.format && (!next.locator.empty() || !next.url.empty())) follow_relinked_format(next);
  // Header toggle (8.4): keep every link on the same cells in the same undo step.
  std::shared_ptr<const DataTable> before;
  std::shared_ptr<const DataTable> after;
  if (next.header != current->header) {
    const auto* entry = editor_.session_.data_tables.find(source);
    if (entry && entry->table && entry->bytes.has_bytes()) {
      before = entry->table;
      auto options = data_parse_options(next);
      after = parse_data_table(entry->bytes->bytes, options).table;
    }
  }
  auto result = editor_.structural_action(relinked ? "Relink Data Source" : "Edit Data Source", [&] {
    auto& document = editor_.session_.document;
    if (before && after && !retarget_data_header(document, source, *before, *after)) return false;
    return document.data.replace(next);
  });
  if (!result.ok || !relinked || next.locator.empty()) return result;
  bool changed = false;
  (void)reload(source, &changed);
  return result;
}

ActionResult DataSourceCommands::collect(const Uuid& source, const std::string& path) {
  const auto* record = editor_.session_.document.data.find(source);
  if (!record) return failure("Data Source is missing");
  if (record->url.empty()) return failure("Only URL sources are collected to a file");
  const auto* entry = editor_.session_.data_tables.find(source);
  const auto bytes = entry && entry->bytes.has_bytes() ? entry->bytes : record->data;
  if (!bytes.has_bytes()) return failure("The source has no data to save");
  const auto file = reference_file_path(path);
  if (!file.is_absolute()) return failure("The data file path must be absolute");
  {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes->bytes.data()), static_cast<std::streamsize>(bytes->bytes.size()));
    if (!out.flush()) return failure("The data file could not be written");
  }
  DataSourceEdit change;
  change.locator = path;
  change.relative_path = true;
  change.format = record->format;  // Whatever the file is called, its content is the same.
  return edit(source, change);
}

ActionResult DataSourceCommands::remove(const Uuid& source, std::vector<Uuid>* readers) {
  if (!editor_.session_.document.data.find(source)) return failure("Data Source is missing");
  if (readers) *readers = used_by(source);
  return editor_.structural_action("Remove Data Source", [&] { return editor_.session_.document.data.remove(source); });
}

ActionResult DataSourceCommands::refresh(const Uuid& source, bool table_changed) {
  (void)source;
  // The evaluator invalidates exactly the readers of a changed revision (set_data_tables).
  if (table_changed) editor_.evaluate();
  return success();
}

void DataSourceCommands::set_image_decoder(DataImageDecoder decoder, std::function<void()> changed) {
  image_decoder_ = std::move(decoder);
  images_changed_ = std::move(changed);
  editor_.session_.data_tables.images().set_decoder(image_decoder_, images_changed_);
}

void DataSourceCommands::attach_image_decoder() {
  auto& images = editor_.session_.data_tables.images();
  if (image_decoder_ && !images.has_decoder()) images.set_decoder(image_decoder_, images_changed_);
}

void DataSourceCommands::refresh_images() { editor_.evaluate(); }

std::shared_ptr<const DataTableSnapshot> DataSourceCommands::output_tables() {
  attach_image_decoder();
  (void)editor_.session_.data_tables.sync(editor_.session_.document);
  return editor_.session_.data_tables.snapshot();
}

ActionResult DataSourceCommands::reload(const Uuid& source, bool* changed) {
  const auto* record = editor_.session_.document.data.find(source);
  if (!record) return failure("Data Source is missing");
  (void)editor_.session_.data_tables.sync(editor_.session_.document);
  // Reload also looks at the images its cells name (6.4), on their own workers.
  editor_.session_.data_tables.images().recheck(true);
  auto load = read_data_source_file(*record);
  const auto error = load.error;
  const bool read = static_cast<bool>(load.bytes);
  const bool table = editor_.session_.data_tables.apply(editor_.session_.document, std::move(load));
  if (changed) *changed = table;
  if (!read) {
    editor_.evaluate();
    return failure(error);
  }
  return refresh(source, table);
}

ActionResult DataSourceCommands::reload_bytes(const Uuid& source, std::vector<std::uint8_t> bytes, bool* changed) {
  if (!editor_.session_.document.data.find(source)) return failure("Data Source is missing");
  (void)editor_.session_.data_tables.sync(editor_.session_.document);
  const bool table = editor_.session_.data_tables.reload(editor_.session_.document, source, std::move(bytes));
  if (changed) *changed = table;
  const auto* entry = editor_.session_.data_tables.find(source);
  if (!table && entry && entry->status == DataSourceStatus::error) return failure(entry->message);
  return refresh(source, table);
}

ActionResult DataSourceCommands::push(const Uuid& source, const DataPush& data, bool* changed) {
  const auto* record = editor_.session_.document.data.find(source);
  if (!record) return failure("Data Source is missing");
  (void)editor_.session_.data_tables.sync(editor_.session_.document);
  const auto* entry = editor_.session_.data_tables.find(source);
  std::string error;
  auto bytes = pushed_bytes(*record, data, entry ? entry->table.get() : nullptr, error);
  if (!bytes) return failure(std::move(error));
  auto load = parse_data_source_load(*record, make_data_source_bytes(std::move(*bytes)));
  // Refused as a whole: the source keeps its data and its status.
  if (!load.parsed.table) return failure(load.parsed.error);
  return apply_load(std::move(load), changed);
}

ActionResult DataSourceCommands::add_pushed(const std::string& name, const DataPush& data, Uuid* created) {
  DataSourceIntent record;
  record.name = name.empty() ? "Pushed data" : name;
  record.format = data.json ? DataFormat::json : DataFormat::csv;
  record.header = data.json || data.titles;
  std::string error;
  auto bytes = pushed_bytes(record, data, nullptr, error);
  if (!bytes) return failure(std::move(error));
  DataSourceLoad load;
  load.bytes = make_data_source_bytes(std::move(*bytes));
  // The written form is known, so only the Records path is detected.
  load.options = data_parse_options(record);
  load.options.records_path.reset();
  load.parsed = parse_data_table(load.bytes->bytes, load.options);
  load.options.records_path = load.parsed.records_path;
  return add_loaded(std::move(record), std::move(load), created);
}

ActionResult DataSourceCommands::hold(const Uuid& source, bool on, bool* changed) {
  if (!editor_.session_.document.data.find(source)) return failure("Data Source is missing");
  (void)editor_.session_.data_tables.sync(editor_.session_.document);
  const bool table = editor_.session_.data_tables.hold(editor_.session_.document, source, on);
  if (changed) *changed = table;
  return refresh(source, table);
}

ActionResult DataSourceCommands::apply_load(DataSourceLoad load, bool* changed) {
  const auto source = load.source;
  if (!editor_.session_.document.data.find(source)) return failure("Data Source is missing");
  (void)editor_.session_.data_tables.sync(editor_.session_.document);
  const bool table = editor_.session_.data_tables.apply(editor_.session_.document, std::move(load));
  if (changed) *changed = table;
  return refresh(source, table);
}

void DataSourceCommands::set_status(const Uuid& source, DataSourceStatus status, std::string message) {
  editor_.session_.data_tables.set_status(source, status, std::move(message));
}

ActionResult DataSourceCommands::link(const std::vector<DataLinkRequest>& targets, const DataLinkSettings& settings,
                                      DataLinkRows rows, std::vector<NodeGraphRef>* created) {
  auto candidate = editor_.session_.document;
  if (!candidate.data.find(settings.source)) return failure("Data Source is missing");
  (void)editor_.session_.data_tables.sync(editor_.session_.document);
  const auto* entry = editor_.session_.data_tables.find(settings.source);
  const DataTable* table = entry && entry->table ? entry->table.get() : nullptr;
  if (settings.row_by == DataRowMode::path) {
    if (!table || !table->json()) return failure("Row by Path reads JSON sources");
    if (settings.path.empty() || !valid_data_json_path(settings.path))
      return failure("Path is a place in the JSON such as match.home.score");
  }
  // One row per object: Object Manager order (the hierarchy walk), duplicates removed.
  auto ordered = targets;
  if (rows == DataLinkRows::one_per_object) {
    const auto order = graph_objects(candidate);
    const auto position = [&](const Uuid& owner) {
      return static_cast<std::size_t>(std::ranges::find(order, owner) - order.begin());
    };
    std::ranges::stable_sort(ordered, {}, [&](const DataLinkRequest& request) { return position(request.owner); });
  }
  std::vector<NodeGraphRef> made;
  std::vector<Uuid> owners_seen;
  for (const auto& target : ordered) {
    if (candidate.effective_lock(target.owner, LockScope::full_branch)) continue;
    auto per_target = settings;
    if (rows == DataLinkRows::one_per_object && settings.row_by == DataRowMode::index) {
      auto index = std::ranges::find(owners_seen, target.owner) - owners_seen.begin();
      if (static_cast<std::size_t>(index) == owners_seen.size()) owners_seen.push_back(target.owner);
      per_target.row = settings.row + static_cast<double>(index);
    }
    auto tag = make_data_link(candidate, target.owner, target.property, per_target, table);
    if (!tag) continue;
    const NodeGraphRef ref{target.owner, tag->id};
    auto graphs = candidate.object_of(target.owner)->node_graphs;
    graphs.push_back(std::move(*tag));
    if (!candidate.replace_node_graphs(target.owner, std::move(graphs))) return failure("Cannot link a property on a locked object");
    made.push_back(ref);
  }
  if (made.empty()) return failure("This property cannot be linked to a Data Source");
  auto result = editor_.structural_action("Link to Data Source", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
  if (result.ok && created) *created = std::move(made);
  return result;
}

namespace {

// Writes `settings` into the data link `ref` of `candidate`. Empty when it applied; "no change"
// when the link already had them; otherwise the reason it failed.
std::optional<std::string> apply_link_settings(Document& candidate, const NodeGraphRef& ref, const DataLinkSettings& settings) {
  const auto* tag = node_graph(candidate, ref);
  auto link = tag ? property_link(candidate, ref.owner, *tag) : std::nullopt;
  if (!link || !link->data) return "Not a Data Source link";
  if (!settings.source.empty() && !candidate.data.find(settings.source)) return "Data Source is missing";
  auto next = *tag;
  const auto target = data_link_target(candidate, ref.owner, link->target);
  const bool numeric = target && (target->kind == DataLinkTargetKind::number || target->kind == DataLinkTargetKind::integer);
  if (numeric && settings.remap != !link->curve.empty()) {
    link->curve = settings.remap ? make_uuid_v7() : Uuid{};
    if (!build_data_link(candidate, ref.owner, *link, next)) return "The link could not be rebuilt";
  }
  if (!set_data_link_settings(next, *link, settings)) return "Invalid Data Source link settings";
  if (next == *tag) return "Data Source link edit made no change";
  if (!candidate.replace_graph(ref, std::move(next))) return "Cannot edit a link on a locked object";
  return std::nullopt;
}

}  // namespace

ActionResult DataSourceCommands::set_link(const NodeGraphRef& ref, const DataLinkSettings& settings) {
  auto candidate = editor_.session_.document;
  if (auto error = apply_link_settings(candidate, ref, settings)) return failure(std::move(*error));
  return editor_.structural_action("Edit Data Source Link", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
}

ActionResult DataSourceCommands::set_links(const std::vector<NodeGraphRef>& links,
                                           const std::function<void(DataLinkSettings&)>& change) {
  auto candidate = editor_.session_.document;
  bool applied{};
  for (const auto& ref : links) {
    const auto* tag = node_graph(candidate, ref);
    const auto link = tag ? property_link(candidate, ref.owner, *tag) : std::nullopt;
    auto settings = link && link->data ? data_link_settings(*tag, *link) : std::nullopt;
    if (!settings) return failure("Not a Data Source link");
    const auto before = *settings;
    change(*settings);
    if (*settings == before) continue;
    if (auto error = apply_link_settings(candidate, ref, *settings)) {
      if (*error == "Data Source link edit made no change") continue;
      return failure(std::move(*error));
    }
    applied = true;
  }
  if (!applied) return failure("Data Source link edit made no change");
  return editor_.structural_action("Edit Data Source Link", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
}

}  // namespace vecto::core
