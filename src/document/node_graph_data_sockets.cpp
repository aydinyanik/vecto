// Sockets of the Data Table and Text to Choice nodes (docs/features/data-sources.md 8.4).
#include "vecto/core/data_table.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/node_graph_data.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using T = GraphSocketType;
using K = PropertyGraphNodeKind;

GraphSocketDefinition socket(std::string_view id, T type, std::string name, AnimationValue initial,
                             std::string description = {}) {
  GraphSocketDefinition spec;
  spec.id = Uuid{std::string(id)};
  spec.name = std::move(name);
  spec.type = type;
  spec.initial = std::move(initial);
  spec.description = std::move(description);
  return spec;
}

GraphSocketDefinition output(std::string_view id, T type, std::string name, std::string description) {
  return socket(id, type, std::move(name), 0.0, std::move(description));
}

bool valid_column(const GraphDataColumn& column) {
  return column.title.size() <= 4096 && valid_utf8(column.title) && column.position >= -1;
}

}  // namespace

std::vector<GraphSocketDefinition> graph_data_sockets(const PropertyGraphNode& node, bool outputs) {
  if (node.kind == K::data_table) {
    if (outputs) {
      return {output(kDataTableText, T::string, "Text", "The cell as written, or Empty Text when the cell is missing."),
              output(kDataTableNumber, T::number, "Number",
                     "The cell as a number, read with the source's Decimal setting; Empty Number when it is not one."),
              output(kDataTableSwitch, T::boolean, "Switch",
                     "On for yes, true, on or a number other than 0; off for no, false, off or 0."),
              output(kDataTableColor, T::color, "Color", "The cell as a color: #E30613, rgb(227, 6, 19) or a CSS color name."),
              output(kDataTableValid, T::boolean, "Valid",
                     "On when the cell exists and converts to the type the link reads; off when a fallback is used."),
              output(kDataTableIsNumber, T::boolean, "Is Number", "On when the cell reads as a number."),
              output(kDataTableRowCount, T::integer, "Row Count", "The number of data rows in the source."),
              output(kDataTableFile, T::string, "File",
                     "The file the cell names, found in the source's Files Folder; connect it to an image's Image Source. "
                     "Empty when the cell is empty.")};
    }
    auto row_by = socket(kDataTableRowBy, T::enumeration, "Row by", std::string(kDataRowByIndex),
                         "Index reads a row by its number; Key reads the row whose Key Column has the Key; Path reads one "
                         "value of a JSON source, whatever the Column.");
    row_by.choices = std::string(kDataRowByIndex) + "|" + std::string(kDataRowByKey) + "|" + std::string(kDataRowByPath);
    auto row = socket(kDataTableRowIndex, T::number, "Row Index", 0.0,
                      "0 is the first data row. Fractional rows blend neighbors when Interpolate is on.");
    row.minimum = 0;
    row.maximum = kDataTableRowIndexMaximum;
    auto empty_number = socket(kDataTableEmptyNumber, T::number, "Empty Number", 0.0,
                               "The Number when the cell is missing or not a number.");
    return {row_by, row,
            socket(kDataTableInterpolate, T::boolean, "Interpolate", false,
                   "Blends numbers and colors between neighboring rows at fractional Row Index values."),
            socket(kDataTableKey, T::string, "Key", std::string{}, "Row by Key: the Key Column value to find."),
            socket(kDataTableEmptyText, T::string, "Empty Text", std::string{}, "The Text when the cell is missing."),
            empty_number,
            socket(kDataTablePath, T::string, "Path", std::string{},
                   "Row by Path: where the value is in the JSON, such as match.home.score or goals[0].player.")};
  }
  if (node.kind == K::text_to_choice) {
    if (outputs) {
      return {output(kTextToChoiceIndex, T::integer, "Index", "The stored number of the matching choice, or Fallback."),
              output(kTextToChoiceName, T::string, "Name", "The saved name of the matching choice, or Fallback Name."),
              output(kTextToChoiceValid, T::boolean, "Valid", "On when the text matched a choice.")};
    }
    auto fallback = socket(kTextToChoiceFallback, T::integer, "Fallback", std::int64_t{0},
                           "The Index when the text matches no choice.");
    fallback.minimum = -1000000;
    fallback.maximum = 1000000;
    return {socket(kTextToChoiceText, T::string, "Text", std::string{}, "A choice's shown or saved name, or its position."),
            fallback,
            socket(kTextToChoiceFallbackName, T::string, "Fallback Name", std::string{},
                   "The Name when the text matches no choice.")};
  }
  return {};
}

bool valid_graph_data_node(const PropertyGraphNode& node) {
  if (!valid_column(node.data_cell.column) || !valid_column(node.data_cell.key_column)) return false;
  if (node.choices.size() > kGraphChoiceLimit) return false;
  for (const auto& choice : node.choices)
    if (!valid_utf8(choice.value) || !valid_utf8(choice.label) || choice.value.size() > 4096 || choice.label.size() > 4096)
      return false;
  return true;
}

DataColumnMatch resolve_data_column(const DataTable& table, const GraphDataColumn& setting) {
  if (!setting.title.empty())
    if (const auto found = table.column(setting.title)) return {found, false};
  if (setting.position >= 0 && static_cast<std::size_t>(setting.position) < table.column_count())
    return {static_cast<std::size_t>(setting.position), !setting.title.empty()};
  return {};
}

}  // namespace vecto::core
