// Evaluation of the Data Table and Text to Choice nodes (docs/features/data-sources.md 6, 8.4).
#include "vecto/core/data_cell_conversion.hpp"
#include "vecto/core/data_table_store.hpp"
#include "vecto/core/node_graph_data.hpp"
#include "vecto/core/data_image_files.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

#include <cmath>

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;

template <class T>
const T* arg(const std::vector<GraphValue>& args, std::size_t port) {
  return port < args.size() ? std::get_if<T>(&args[port]) : nullptr;
}

double number_arg(const std::vector<GraphValue>& args, std::size_t port) {
  if (const auto* number = arg<double>(args, port)) return *number;
  if (const auto* integer = arg<std::int64_t>(args, port)) return static_cast<double>(*integer);
  return 0.0;
}

std::string string_arg(const std::vector<GraphValue>& args, std::size_t port) {
  const auto* text = arg<std::string>(args, port);
  return text ? *text : std::string{};
}

std::optional<GraphValue> data_table(const DataTableSnapshot* tables, const PropertyGraphNode& node,
                                     const std::vector<GraphValue>& args, std::string_view socket) {
  const auto* entry = tables ? tables->find(node.data_cell.source) : nullptr;
  const DataTable* table = entry && entry->table ? entry->table.get() : nullptr;
  const auto empty_text = string_arg(args, kDataTableEmptyTextPort);
  const auto empty_number = number_arg(args, kDataTableEmptyNumberPort);
  if (socket == kDataTableRowCount)
    return GraphValue{static_cast<std::int64_t>(table ? table->row_count() : 0)};
  DataCellRead read;
  const auto row_by = string_arg(args, kDataTableRowByPort);
  if (table && row_by == kDataRowByPath) {
    read = read_data_path(*table, string_arg(args, kDataTablePathPort));
  } else if (table) {
    const auto column = resolve_data_column(*table, node.data_cell.column);
    std::optional<double> row;
    bool interpolate = false;
    if (row_by == kDataRowByKey) {
      const auto key_column = resolve_data_column(*table, node.data_cell.key_column);
      if (key_column.column) {
        const auto match = table->find_key(*key_column.column, string_arg(args, kDataTableKeyPort));
        if (match.row) row = static_cast<double>(*match.row);
      }
    } else {
      row = number_arg(args, kDataTableRowIndexPort);
      const auto* blend = arg<bool>(args, kDataTableInterpolatePort);
      interpolate = blend && *blend;
    }
    if (column.column && row)
      read = read_data_cell(*table, *column.column, *row, interpolate, entry->decimal, node.data_cell.factorize);
  }
  if (socket == kDataTableText) return GraphValue{read.exists ? read.text : empty_text};
  if (socket == kDataTableFile) return GraphValue{read.exists ? resolve_data_file(entry->files_folder, read.text) : std::string{}};
  if (socket == kDataTableNumber) return GraphValue{read.number.value_or(empty_number)};
  if (socket == kDataTableSwitch) return GraphValue{read.boolean.value_or(empty_number != 0.0)};
  if (socket == kDataTableColor) {
    if (read.color) return GraphValue{*read.color};
    return GraphValue{parse_data_color(empty_text).value_or(Color{0.0, 0.0, 0.0, 0.0})};
  }
  if (socket == kDataTableValid) return GraphValue{read.exists};
  if (socket == kDataTableIsNumber) return GraphValue{read.number.has_value()};
  return std::nullopt;
}

std::optional<GraphValue> text_to_choice(const PropertyGraphNode& node, const std::vector<GraphValue>& args,
                                         std::string_view socket) {
  std::vector<DataChoice> choices;
  choices.reserve(node.choices.size());
  for (const auto& choice : node.choices) choices.push_back({choice.label, choice.value});
  const auto match = parse_data_choice(string_arg(args, kTextToChoiceTextPort), choices, DataDecimal::point);
  if (socket == kTextToChoiceValid) return GraphValue{match.has_value()};
  if (socket == kTextToChoiceIndex) {
    if (match) return GraphValue{node.choices[*match].index};
    if (const auto* fallback = arg<std::int64_t>(args, kTextToChoiceFallbackPort)) return GraphValue{*fallback};
    return GraphValue{static_cast<std::int64_t>(std::llround(number_arg(args, kTextToChoiceFallbackPort)))};
  }
  if (socket == kTextToChoiceName) {
    if (match) return GraphValue{node.choices[*match].value};
    return GraphValue{string_arg(args, kTextToChoiceFallbackNamePort)};
  }
  return std::nullopt;
}

}  // namespace

std::optional<GraphValue> evaluate_graph_data(const DataTableSnapshot* tables, const PropertyGraphNode& node,
                                              const std::vector<GraphValue>& args, std::string_view socket,
                                              std::string& error) {
  std::optional<GraphValue> value;
  if (node.kind == K::data_table) value = data_table(tables, node, args, socket);
  else if (node.kind == K::text_to_choice) value = text_to_choice(node, args, socket);
  if (!value) error = "Unknown output socket";
  return value;
}

}  // namespace vecto::core
