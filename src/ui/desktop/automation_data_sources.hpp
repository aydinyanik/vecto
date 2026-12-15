#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// DATA-001: Data Sources (docs/features/data-sources.md). Reads: `data_source_describe` (every
// source, its status, size, column titles and readers) and `data_source_cells` (a bounded window
// of parsed cells). Edits: `data_source_add`, `data_source_set`, `data_source_remove` (undoable)
// and `data_source_reload` (not an undo step, never marks the document modified). DATA-001b:
// `data_source_add` with `url` (an http(s) address or a Google Sheets link, fetched now),
// URL reloads, and `data_source_collect` (Collect to CSV: save the data as a file and relink).
// DATA-006: `data_source_push` (sets the rows or JSON of a source) and `data_source_hold`; neither
// is an undo step. `data_source_add` with `rows` or `json` makes a source only Push feeds.
[[nodiscard]] QJsonObject describe_data_sources(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] QJsonObject data_source_cells(vecto::core::EditorServices&, const QJsonObject& params);
// DATA-004: the single values of a JSON source with their paths, for Row by Path links.
[[nodiscard]] QJsonObject data_source_values(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool data_source_method(const QString& method);
[[nodiscard]] QJsonObject data_source_mutation(const QString& method, const QJsonObject& params,
                                               vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
