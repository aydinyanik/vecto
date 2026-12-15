#pragma once
// Shared presentation of Data Sources (docs/features/data-sources.md 5, 8.2): the texts and
// menus the References panel, the preview popup, the Link to Data Source picker, the Node FX
// flyout and the Data Table node card show for a source, its columns and its status.
#include "vecto/core/data_source.hpp"
#include "vecto/core/data_table.hpp"
#include "vecto/core/data_table_store.hpp"
#include "vecto/core/graph_data_cell.hpp"

#include <QtGui/QColor>
#include <QtCore/QString>

#include <array>
#include <functional>
#include <optional>
#include <string_view>

class QWidget;

namespace vecto::core {
class Document;
}

namespace vecto::ui::windows {
class MenuButton;

[[nodiscard]] QString data_text(std::string_view text);
// The source's shown name (its name, or the file stem).
[[nodiscard]] QString data_source_name(const core::DataSourceIntent&);
// "16 rows × 5 columns" for a loaded table, or the reason there is none.
[[nodiscard]] QString data_source_size(const core::DataTableEntry*);
// The status word: OK, Warning, Error, Offline or Missing ("Not loaded" without an entry).
[[nodiscard]] QString data_source_status(const core::DataTableEntry*);
// The status line: the latest warning or error in plain words, or the load time when OK.
[[nodiscard]] QString data_source_status_line(const core::DataTableEntry*);
// A URL source's standing note (4.2, 4.3): plain HTTP is not encrypted; published-to-web sheets
// can lag behind edits. Empty for other sources.
[[nodiscard]] QString data_source_location_note(const core::DataSourceIntent&);
// Paste URL (4.2, 4.3): asks for an address, offering the clipboard's when it holds one. nullopt
// when cancelled.
[[nodiscard]] std::optional<QString> prompt_data_url(QWidget* parent, const QString& heading);
// A JSON list as shown in menus and fields: its path, or "Whole document" for the empty one (4.5).
[[nodiscard]] QString data_records_text(std::string_view path);
// "Loaded 14:32:05" or "Saved data" for embedded data.
[[nodiscard]] QString data_source_load_time(const core::DataTableEntry*);
// The status dot's interface color, mapped for the current theme.
[[nodiscard]] QColor data_source_status_color(const core::DataTableEntry*, bool changed_on_disk, const QWidget* widget);
// A column's label: its letters, then its title when the source has a header ("B · Teams").
[[nodiscard]] QString data_column_label(const core::DataTable&, std::size_t column);
// The label of a stored column: the resolved column's label, or the stored title when the
// column is not found (marked as missing).
[[nodiscard]] QString data_column_text(const core::DataTable*, const core::GraphDataColumn&);
// The stored form of a picked column: its title (or letters without a header) and position.
// A Data Table node's Source, Column and Key Column as shown on its card.
[[nodiscard]] std::array<QString, 3> data_cell_texts(const core::Document&, const core::DataTableStore&,
                                                     const core::GraphDataCell&);
[[nodiscard]] core::GraphDataColumn data_column_of(const core::DataTable&, std::size_t column);
// The resolved position of a stored column in `table`, if found.
[[nodiscard]] std::optional<std::size_t> data_column_position(const core::DataTable&, const core::GraphDataColumn&);

// Fills a dropdown with the table's columns; choosing one calls `picked`. `none` adds a first
// "None" entry that picks an empty column.
void fill_data_column_menu(MenuButton&, const core::DataTable*, const core::GraphDataColumn& current, bool none,
                           std::function<void(core::GraphDataColumn)> picked);
// Fills a dropdown with the document's sources ("None" first when `none`); choosing one calls
// `picked` with its id (empty for None).
void fill_data_source_menu(MenuButton&, const core::Document&, const core::DataTableStore&, const core::Uuid& current,
                           bool none, std::function<void(core::Uuid)> picked);
// Fills a dropdown with fixed choices; `current` is the index shown, with `shown_suffix`
// appended to the shown text (" (detected)").
void fill_choice_menu(MenuButton&, const QStringList& choices, int current, const QString& shown_suffix,
                      std::function<void(int)> picked);

}  // namespace vecto::ui::windows
