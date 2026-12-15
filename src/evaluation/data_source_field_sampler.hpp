#pragma once
// Data Source Field sampling (docs/features/data-sources.md 9.2-9.4): the table a Field reads,
// pinned once per preparation, and each clone's sample from its distribution ordinal.
#include "vecto/core/data_format.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/field_layer_evaluation.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace vecto::core {

class DataTable;
class DataTableSnapshot;
class Document;

struct PreparedDataSourceField final {
  // Keeps an embedded fallback snapshot alive when the pass has no pinned tables.
  std::shared_ptr<const DataTableSnapshot> embedded;
  std::shared_ptr<const DataTable> table;
  std::size_t column{};
  DataDecimal decimal{DataDecimal::point};
  std::string files_folder;  // Where relative file names in the column start (6.4).
};

// The Field's table and resolved column (the title wins, then the position). Null when the
// source, its table or the column is missing: the Field then contributes no value.
[[nodiscard]] std::shared_ptr<const PreparedDataSourceField> prepare_data_source_field(
    const EvalContext&, const Document&, const FieldIntent&);

// One clone's sample. Number: the cell's number, remapped when Remap is on, otherwise
// unclamped. Color: the cell's color, with its luminance as the scalar. nullopt when the row
// or cell has no value, so a Value layer keeps its incoming value.
[[nodiscard]] std::optional<FieldSourceSample> sample_data_source_field(
    const PreparedDataSourceField&, const FieldIntent&, std::uint32_t ordinal);

}  // namespace vecto::core
