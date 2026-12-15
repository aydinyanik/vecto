#include "automation_data_sources.hpp"

#include "automation_protocol.hpp"
#include "../windows/data_source_url.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/data_table.hpp"
#include "vecto/core/data_url.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QJsonArray>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <system_error>

// DATA-001: Data Source automation (docs/features/data-sources.md 12).
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {

constexpr int kCellRows = 200;     // data_source_cells: rows per call.
constexpr int kCellColumns = 64;   // data_source_cells: columns per call.
constexpr int kValues = 500;        // data_source_values: paths per call.
constexpr int kListedTitles = 256; // data_source_describe: column titles per source.

bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }

QString path_text(const QJsonObject& o, const QString& key) {
  const auto value = o.value(key);
  if (!value.isString() || value.toString().isEmpty() || value.toString().toUtf8().size() > 4096)
    throw Error("invalid_request", (key.toStdString() + " is a nonempty string of at most 4096 bytes").c_str());
  return value.toString();
}

bool boolean(const QJsonObject& o, const QString& key) {
  if (!o.value(key).isBool()) throw Error("invalid_request", (key.toStdString() + " is a Boolean").c_str());
  return o.value(key).toBool();
}

Uuid source_of(const Document& document, const QJsonObject& params) {
  const auto id = string(params, "source", 64).toStdString();
  for (const auto& record : document.data.sources())
    if (record.id.text() == id || record.name == id) return record.id;
  throw Error("not_found", ("No Data Source " + id).c_str());
}

template <typename T, typename Parse>
std::optional<T> token(const QJsonObject& o, const QString& key, Parse parse) {
  if (!present(o, key)) return std::nullopt;
  const auto value = parse(string(o, key, 32).toStdString());
  if (!value) throw Error("invalid_request", ("Unknown enumeration token for " + key.toStdString()).c_str());
  return value;
}

QJsonObject describe(const Document& document, const DataSourceIntent& record, const DataSourceCommands& commands) {
  QJsonObject item{{"id", text(record.id.text())}, {"name", text(record.name)},
                   {"format", text(data_format_name(record.format))}, {"header", record.header},
                   {"delimiter", text(data_delimiter_name(record.delimiter))},
                   {"encoding", text(data_encoding_name(record.encoding))},
                   {"decimal", text(data_decimal_name(record.decimal))},
                   {"reload", text(data_reload_mode_name(record.reload))}, {"poll_seconds", record.poll_seconds},
                   {"embedded", record.data.has_bytes()}, {"digest", text(record.data.digest())}};
  if (!record.url.empty()) {
    // DATA-001b: URL sources and shared Google Sheets (4.2, 4.3).
    item["url"] = text(record.url);
    item["kind"] = data_url_is_sheet(record.url) ? "google_sheet" : "url";
    item["fetch_url"] = text(data_url_fetch_address(record.url));
    item["plain_http"] = record.url.starts_with("http://");
    item["published_sheet"] = google_published_link(record.url);
  } else if (record.locator.empty()) {
    item["kind"] = "pushed";  // DATA-006: only Push sets its data.
  } else {
    item["kind"] = "file";
    item["path"] = QString::fromStdU16String(reference_file_path(record.locator).u16string());
    item["relative_path"] = record.relative_path;
  }
  if (record.format == DataFormat::json) item["records_path"] = text(record.records_path);
  item["held"] = commands.store().held(record.id);
  item["waiting"] = commands.store().waiting(record.id);
  if (!record.files_folder.empty()) item["files_folder"] = text(record.files_folder);
  const auto* entry = commands.entry(record.id);
  auto status = entry ? entry->status : DataSourceStatus::missing;
  // A Manual source is not read on open, so its loaded data stays OK after the file
  // goes away. Report Missing like the References panel; the saved data is still used.
  bool file_gone = false;
  if (record.url.empty() && !record.locator.empty() &&
      (status == DataSourceStatus::ok || status == DataSourceStatus::warning)) {
    std::error_code error;
    file_gone = !std::filesystem::is_regular_file(reference_file_path(record.locator), error);
  }
  if (file_gone) status = DataSourceStatus::missing;
  item["status"] = text(data_source_status_name(status));
  if (file_gone) item["message"] = "The file is missing; showing the data saved with the document";
  if (entry) {
    item["revision"] = static_cast<qint64>(entry->revision);
    // Seconds since the epoch of the last successful load; 0 = the data saved with the document.
    item["loaded_at"] = static_cast<qint64>(entry->loaded_at);
    if (!file_gone && !entry->message.empty()) item["message"] = text(entry->message);
    QJsonArray warnings;
    for (const auto& warning : entry->warnings) warnings.append(text(warning));
    item["warnings"] = warnings;
  }
  if (entry && entry->table) {
    item["rows"] = static_cast<qint64>(entry->table->row_count());
    item["columns"] = static_cast<qint64>(entry->table->column_count());
    QJsonArray titles;
    for (const auto& title : entry->table->titles()) {
      if (titles.size() == kListedTitles) break;
      titles.append(text(title));
    }
    item["titles"] = titles;
    if (const auto* json = entry->table->json()) {
      // DATA-004: the lists a Records path can select.
      QJsonArray lists;
      for (const auto& array : data_json_arrays(*json))
        lists.append(QJsonObject{{"path", text(array.path)}, {"items", static_cast<qint64>(array.items)}});
      item["lists"] = lists;
    }
  }
  // Files named by cells that drive an image's Image Source (6.4). The decode and loading counts
  // are the session's, over all sources: each distinct file is decoded once and shared.
  const auto& store = commands.store();
  if (const auto counts = store.image_counts(record.id); counts.files) {
    QJsonArray unavailable;
    for (const auto& image : store.unavailable_images(record.id))
      unavailable.append(QJsonObject{{"file", text(image->file)}, {"message", text(image->message)}});
    const auto session = store.images().statistics();
    item["images"] = QJsonObject{{"folder", text(data_files_folder(record))},
                                 {"files", static_cast<qint64>(counts.files)},
                                 {"ready", static_cast<qint64>(counts.ready)},
                                 {"missing", unavailable},
                                 {"session_loading", static_cast<qint64>(session.loading)},
                                 {"session_decodes", static_cast<qint64>(session.decodes)}};
  }
  QJsonArray used;
  for (const auto& owner : data_source_readers(document, record.id)) used.append(text(owner.text()));
  item["used_by"] = used;
  return item;
}

QJsonObject receipt(EditorServices& editor, const ActionResult& result, const char* status) {
  QJsonObject out{{"state", state(editor.automation.state())}, {"dirty", editor.session.dirty()}};
  if (!result.ok) {
    out["error"] = QJsonObject{{"code", "refused"}, {"message", text(result.message)}};
    out["status"] = "refused";
    out["committed"] = false;
    return out;
  }
  out["status"] = status;
  out["committed"] = true;
  return out;
}

// Fetches a new URL source and adds it, as the References panel's Add Data URL does. An address
// already added returns its source.
ActionResult add_url(DataSourceCommands& commands, const Document& document, const QString& text, Uuid& created) {
  std::string error;
  DataSourceIntent record;
  record.url = normalize_data_url(text.toStdString(), &error);
  if (record.url.empty()) return {false, error};
  record.format = data_format_from_url(record.url);
  if (const auto* existing = document.data.find_location(data_source_location_key(record))) {
    created = existing->id;
    return {true, {}};
  }
  const std::atomic_bool canceled{false};
  auto fetched = vecto::ui::windows::fetch_data_url(record, {}, true, canceled);
  if (fetched.failed()) return {false, fetched.load.error};
  record.format = fetched.format;
  record.name = fetched.name;
  return commands.add_loaded(std::move(record), std::move(fetched.load), &created);
}

// Push (DATA-006): `json` (JSON text, so its key order survives) or `rows` (lists of text, numbers, Booleans and null)
// with optional `titles`.
DataPush push_of(const QJsonObject& params) {
  DataPush push;
  if (params.contains("json")) {
    if (!params.value("json").isString()) throw Error("invalid_request", "json is JSON text");
    push.json = params.value("json").toString().toStdString();
  }
  if (present(params, "titles")) {
    if (!params.value("titles").isArray()) throw Error("invalid_request", "titles is a list of text");
    auto& titles = push.titles.emplace();
    for (const auto& title : params.value("titles").toArray()) {
      if (!title.isString()) throw Error("invalid_request", "titles is a list of text");
      titles.push_back(title.toString().toStdString());
    }
  }
  if (!present(params, "rows")) {
    if (!push.json) throw Error("invalid_request", "Give rows, or json for a JSON source");
    return push;
  }
  if (push.json) throw Error("invalid_request", "Give either rows or json");
  if (!params.value("rows").isArray()) throw Error("invalid_request", "rows is a list of rows");
  for (const auto& row : params.value("rows").toArray()) {
    if (!row.isArray()) throw Error("invalid_request", "Each row is a list of cells");
    auto& cells = push.rows.emplace_back();
    for (const auto& cell : row.toArray()) {
      if (cell.isString()) cells.emplace_back(cell.toString().toStdString());
      else if (cell.isDouble()) cells.emplace_back(cell.toDouble());
      else if (cell.isBool()) cells.emplace_back(std::string(cell.toBool() ? "true" : "false"));
      else if (cell.isNull()) cells.emplace_back(std::string{});
      else throw Error("invalid_request", "A cell is text, a number, a Boolean or null");
    }
  }
  return push;
}

// Reloads a URL source now (a full request). A failed fetch keeps the data and records Offline or the
// private-sheet message, then reports the failure.
ActionResult reload_url(DataSourceCommands& commands, const DataSourceIntent& record, bool& changed) {
  const std::atomic_bool canceled{false};
  auto fetched = vecto::ui::windows::fetch_data_url(record, {}, false, canceled);
  const auto failure = fetched.load.error;
  const bool failed = fetched.failed();
  auto result = commands.apply_load(std::move(fetched.load), &changed);
  if (failed) return {false, failure};
  return result;
}

DataSourceEdit edit_of(const QJsonObject& params) {
  DataSourceEdit change;
  if (present(params, "name")) change.name = string(params, "name", 256).toStdString();
  change.format = token<DataFormat>(params, "format", data_format_from_name);
  if (present(params, "header")) change.header = boolean(params, "header");
  change.delimiter = token<DataDelimiter>(params, "delimiter", data_delimiter_from_name);
  change.encoding = token<DataEncoding>(params, "encoding", data_encoding_from_name);
  change.decimal = token<DataDecimal>(params, "decimal", data_decimal_from_name);
  change.reload = token<DataReloadMode>(params, "reload", data_reload_mode_from_name);
  if (params.value("records_path").isString()) change.records_path = params.value("records_path").toString().toStdString();
  if (present(params, "poll_seconds")) change.poll_seconds = number(params, "poll_seconds");
  if (present(params, "files_folder")) change.files_folder = path_text(params, "files_folder").toStdString();
  if (present(params, "files_folder_relative")) change.files_folder_relative = boolean(params, "files_folder_relative");
  if (present(params, "path")) change.locator = path_text(params, "path").toStdString();
  if (present(params, "relative_path")) change.relative_path = boolean(params, "relative_path");
  if (present(params, "url")) change.url = path_text(params, "url").toStdString();
  return change;
}

}  // namespace

QJsonObject describe_data_sources(EditorServices& editor, const QJsonObject& params) {
  (void)params;
  const auto& document = editor.session.document();
  QJsonArray sources;
  for (const auto& record : document.data.sources()) sources.append(describe(document, record, editor.data_sources));
  return {{"state", state(editor.automation.state())}, {"sources", sources},
          {"limits", QJsonObject{{"cell_rows", kCellRows}, {"cell_columns", kCellColumns},
                                 {"source_bytes", static_cast<qint64>(kDataSourceMaxBytes)}}}};
}

QJsonObject data_source_cells(EditorServices& editor, const QJsonObject& params) {
  const auto& document = editor.session.document();
  const auto id = source_of(document, params);
  const auto* entry = editor.data_sources.entry(id);
  if (!entry || !entry->table) throw Error("unavailable", "The Data Source has no parsed data");
  const auto& table = *entry->table;
  const auto bounded = [&](const QString& key, double fallback, double limit) {
    const auto value = present(params, key) ? number(params, key) : fallback;
    if (value < 0 || std::floor(value) != value) throw Error("invalid_request", (key.toStdString() + " is a nonnegative integer").c_str());
    return static_cast<std::size_t>(std::min(value, limit));
  };
  const auto row = bounded("row", 0, 1e9);
  const auto rows = bounded("rows", 20, kCellRows);
  const auto column = bounded("column", 0, 1e9);
  const auto columns = bounded("columns", kCellColumns, kCellColumns);
  QJsonArray cells;
  for (auto r = row; r < std::min(table.row_count(), row + rows); ++r) {
    QJsonArray line;
    for (auto c = column; c < std::min(table.column_count(), column + columns); ++c) line.append(text(table.cell(r, c)));
    cells.append(line);
  }
  QJsonArray titles;
  for (auto c = column; c < std::min(table.column_count(), column + columns); ++c) titles.append(text(table.titles()[c]));
  return {{"source", text(id.text())}, {"revision", static_cast<qint64>(entry->revision)}, {"row", static_cast<qint64>(row)},
          {"column", static_cast<qint64>(column)}, {"rows", static_cast<qint64>(table.row_count())},
          {"columns", static_cast<qint64>(table.column_count())}, {"titles", titles}, {"cells", cells}};
}

QJsonObject data_source_values(EditorServices& editor, const QJsonObject& params) {
  const auto id = source_of(editor.session.document(), params);
  const auto* entry = editor.data_sources.entry(id);
  const auto* json = entry && entry->table ? entry->table->json() : nullptr;
  if (!json) throw Error("unavailable", "The Data Source is not a loaded JSON source");
  const auto start = present(params, "start") ? number(params, "start") : 0.0;
  if (start < 0 || start > double(kDataJsonListedValues) || std::floor(start) != start)
    throw Error("invalid_request", "start is a nonnegative integer");
  const auto contains = present(params, "contains") ? string(params, "contains", 256) : QString{};
  const auto all = data_json_values(*json);
  QJsonArray values;
  qint64 matches = 0;
  for (const auto& value : all) {
    const auto path = text(value.path);
    if (!contains.isEmpty() && !path.contains(contains, Qt::CaseInsensitive)) continue;
    if (matches++ >= static_cast<qint64>(start) && values.size() < kValues)
      values.append(QJsonObject{{"path", path}, {"text", text(value.text)}});
  }
  return {{"source", text(id.text())}, {"revision", static_cast<qint64>(entry->revision)}, {"start", start},
          {"total", matches}, {"values", values}, {"truncated", all.size() == kDataJsonListedValues}};
}

bool data_source_method(const QString& method) {
  return method == "data_source_add" || method == "data_source_set" || method == "data_source_remove" ||
         method == "data_source_reload" || method == "data_source_collect" || method == "data_source_push" ||
         method == "data_source_hold";
}

QJsonObject data_source_mutation(const QString& method, const QJsonObject& params, EditorServices& editor) {
  auto& commands = editor.data_sources;
  // The shared mutation precondition (as edit_precondition): an open document, no active edit, and the
  // caller's expected state still current.
  const auto current = editor.automation.state();
  const auto refuse = [&](const char* code, const char* message) {
    QJsonObject out{{"state", state(current)}, {"dirty", editor.session.dirty()}, {"status", "refused"},
                    {"committed", false}};
    out["error"] = QJsonObject{{"code", code}, {"message", message}};
    return out;
  };
  if (!editor.session.document_open()) return refuse("document_closed", "No document is open");
  if (editor.automation.busy()) return refuse("busy", "Finish the active edit, audition or transaction first");
  if (state(object(params, "expected"), current) != current)
    return refuse("stale_context", "The document, history, selection or editing context changed");
  if (method == "data_source_add") {
    Uuid created;
    ActionResult result;
    if (present(params, "url")) {
      // A URL or Google Sheets link (4.2, 4.3): fetched now, like Paste URL, then added in one undo step.
      // The call waits for the transfer (bounded by its timeouts).
      result = add_url(commands, editor.session.document(), path_text(params, "url"), created);
    } else if (params.contains("rows") || params.contains("json")) {
      const auto name = present(params, "name") ? string(params, "name", 256).toStdString() : std::string{};
      result = commands.add_pushed(name, push_of(params), &created);
    } else {
      const bool relative = !present(params, "relative_path") || boolean(params, "relative_path");
      const auto path = path_text(params, "path").toStdU16String();
      result = commands.add_file(reference_utf8_path(std::filesystem::path(path)), &created, relative);
    }
    auto out = receipt(editor, result, "committed");
    if (result.ok) {
      out["source"] = describe(editor.session.document(), *editor.session.document().data.find(created), commands);
      if (present(params, "name") && editor.session.document().data.find(created)->name != string(params, "name", 256).toStdString()) {
        DataSourceEdit rename;
        rename.name = string(params, "name", 256).toStdString();
        (void)commands.edit(created, rename);
        out["source"] = describe(editor.session.document(), *editor.session.document().data.find(created), commands);
      }
    }
    return out;
  }
  const auto id = source_of(editor.session.document(), params);
  if (method == "data_source_set") {
    const auto result = commands.edit(id, edit_of(params));
    auto out = receipt(editor, result, "committed");
    if (result.ok) out["source"] = describe(editor.session.document(), *editor.session.document().data.find(id), commands);
    return out;
  }
  if (method == "data_source_collect") {
    // Collect to CSV (5): the URL source's data becomes a file the source then reads.
    const auto path = path_text(params, "path").toStdU16String();
    const auto result = commands.collect(id, reference_utf8_path(std::filesystem::path(path)));
    auto out = receipt(editor, result, "committed");
    out["source"] = describe(editor.session.document(), *editor.session.document().data.find(id), commands);
    return out;
  }
  if (method == "data_source_remove") {
    std::vector<Uuid> readers;
    const auto result = commands.remove(id, &readers);
    auto out = receipt(editor, result, "committed");
    QJsonArray used;
    for (const auto& owner : readers) used.append(text(owner.text()));
    out["readers"] = used;
    return out;
  }
  // data_source_reload: from the file, or from `text` (UTF-8) given by the caller.
  bool changed = false;
  ActionResult result;
  if (method == "data_source_push") {
    result = commands.push(id, push_of(params), &changed);
  } else if (method == "data_source_hold") {
    result = commands.hold(id, boolean(params, "hold"), &changed);
  } else if (present(params, "text")) {
    const auto bytes = params.value("text").toString().toUtf8();
    if (bytes.size() > static_cast<qsizetype>(kDataSourceMaxBytes)) throw Error("limit_exceeded", "text exceeds 64 MiB");
    result = commands.reload_bytes(id, std::vector<std::uint8_t>(bytes.begin(), bytes.end()), &changed);
  } else if (const auto* record = editor.session.document().data.find(id); record && !record->url.empty()) {
    commands.store().images().recheck(true);
    result = reload_url(commands, *record, changed);
  } else {
    result = commands.reload(id, &changed);
  }
  // Other data came in while the source is on Hold: it waits.
  const bool waits = method != "data_source_hold" && !changed && commands.store().waiting(id);
  auto out = receipt(editor, result, changed ? "reloaded" : waits ? "waiting" : "unchanged");
  out["changed"] = changed;
  out["history"] = QJsonObject{{"recorded", false}};
  out["source"] = describe(editor.session.document(), *editor.session.document().data.find(id), commands);
  return out;
}

}  // namespace vecto_desktop::automation
