#pragma once
// Data Table and Text to Choice nodes (docs/features/data-sources.md 8.3, 8.4). Socket-control
// value nodes: typed input sockets with animated defaults (graph.<tag>.<node>.socket.<id>) and
// fixed-type named outputs, always defined (a missing cell gives the fallback with Valid false).
#include "vecto/core/node_graph.hpp"

#include <string_view>
#include <vector>

namespace vecto::core {

class DataTableSnapshot;

// Data Table input sockets (stable ids; the order is the port order).
inline constexpr std::string_view kDataTableRowBy = "01910000-0000-7000-8000-0000000da001";        // Enum Index|Key|Path, Step
inline constexpr std::string_view kDataTableRowIndex = "01910000-0000-7000-8000-0000000da002";     // Number, linear
inline constexpr std::string_view kDataTableInterpolate = "01910000-0000-7000-8000-0000000da003";  // Boolean, Step
inline constexpr std::string_view kDataTableKey = "01910000-0000-7000-8000-0000000da004";          // String, Step
inline constexpr std::string_view kDataTableEmptyText = "01910000-0000-7000-8000-0000000da005";    // String, Step
inline constexpr std::string_view kDataTableEmptyNumber = "01910000-0000-7000-8000-0000000da006";  // Number, linear
inline constexpr std::string_view kDataTablePath = "01910000-0000-7000-8000-0000000da007";         // String, Step
inline constexpr std::size_t kDataTableRowByPort = 0;
inline constexpr std::size_t kDataTableRowIndexPort = 1;
inline constexpr std::size_t kDataTableInterpolatePort = 2;
inline constexpr std::size_t kDataTableKeyPort = 3;
inline constexpr std::size_t kDataTableEmptyTextPort = 4;
inline constexpr std::size_t kDataTableEmptyNumberPort = 5;
inline constexpr std::size_t kDataTablePathPort = 6;
inline constexpr std::string_view kDataRowByIndex = "Index";
inline constexpr std::string_view kDataRowByKey = "Key";
inline constexpr std::string_view kDataRowByPath = "Path";  // One value of a JSON source (4.5).
// Data Table outputs.
inline constexpr std::string_view kDataTableText = "text";
inline constexpr std::string_view kDataTableNumber = "number";
inline constexpr std::string_view kDataTableSwitch = "switch";
inline constexpr std::string_view kDataTableColor = "color";
inline constexpr std::string_view kDataTableValid = "valid";
inline constexpr std::string_view kDataTableIsNumber = "is_number";
inline constexpr std::string_view kDataTableRowCount = "row_count";
// The file the cell names, resolved against the source's Files Folder (data-sources.md 6.4).
inline constexpr std::string_view kDataTableFile = "file";

// Text to Choice input sockets and outputs.
inline constexpr std::string_view kTextToChoiceText = "01910000-0000-7000-8000-0000000dc001";          // String
inline constexpr std::string_view kTextToChoiceFallback = "01910000-0000-7000-8000-0000000dc002";      // Integer
inline constexpr std::string_view kTextToChoiceFallbackName = "01910000-0000-7000-8000-0000000dc003";  // String
inline constexpr std::size_t kTextToChoiceTextPort = 0;
inline constexpr std::size_t kTextToChoiceFallbackPort = 1;
inline constexpr std::size_t kTextToChoiceFallbackNamePort = 2;
inline constexpr std::string_view kTextToChoiceIndex = "index";  // Integer: the choice's stored index
inline constexpr std::string_view kTextToChoiceName = "name";    // String: the choice's saved value
inline constexpr std::string_view kTextToChoiceValid = "valid";

inline constexpr double kDataTableRowIndexMaximum = 4'000'000;

[[nodiscard]] std::vector<GraphSocketDefinition> graph_data_sockets(const PropertyGraphNode&, bool outputs);
[[nodiscard]] bool valid_graph_data_node(const PropertyGraphNode&);

// The resolved column of a node setting in `table`: the title wins, then the position.
// `moved` is set when the position was used (the column moved or was renamed).
class DataTable;
struct DataColumnMatch final {
  std::optional<std::size_t> column;
  bool moved{};
};
[[nodiscard]] DataColumnMatch resolve_data_column(const DataTable&, const GraphDataColumn&);

// Evaluates one output socket. `tables` may be null (no runtime state): the source then reads as
// missing. Never fails for missing data; `error` is set only for malformed inputs.
[[nodiscard]] std::optional<GraphValue> evaluate_graph_data(const DataTableSnapshot* tables, const PropertyGraphNode&,
    const std::vector<GraphValue>& args, std::string_view socket, std::string& error);

}  // namespace vecto::core
