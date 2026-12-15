// Data Source Field sampling (docs/features/data-sources.md 6, 9.2-9.4).
#include "data_source_field_sampler.hpp"

#include "effector_field_evaluator.hpp"
#include "vecto/core/data_source_field.hpp"
#include "vecto/core/data_table.hpp"
#include "vecto/core/data_table_store.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/node_graph_data.hpp"

namespace vecto::core {

std::shared_ptr<const PreparedDataSourceField> prepare_data_source_field(
    const EvalContext& eval, const Document& document, const FieldIntent& field) {
  const auto& settings = field.data_source;
  if (settings.source.empty()) return nullptr;
  auto prepared = std::make_shared<PreparedDataSourceField>();
  const DataTableSnapshot* tables = eval.data_tables;
  if (!tables) {
    // Headless passes without a store read the document's embedded copy.
    prepared->embedded = DataTableSnapshot::from_document(document);
    tables = prepared->embedded.get();
  }
  const auto* entry = tables ? tables->find(settings.source) : nullptr;
  if (!entry || !entry->table) return nullptr;
  const auto column = resolve_data_column(*entry->table, settings.column);
  if (!column.column) return nullptr;
  prepared->table = entry->table;
  prepared->column = *column.column;
  prepared->decimal = entry->decimal;
  prepared->files_folder = entry->files_folder;
  return prepared;
}

std::optional<FieldSourceSample> sample_data_source_field(
    const PreparedDataSourceField& prepared, const FieldIntent& field, std::uint32_t ordinal) {
  if (!prepared.table) return std::nullopt;
  const auto& settings = field.data_source;
  const auto read = read_data_source_field(settings, *prepared.table, prepared.column, prepared.decimal, ordinal);
  if (settings.output == DataSourceFieldOutput::color) {
    if (!read.color) return std::nullopt;
    const auto& color = *read.color;
    FieldSourceSample sample{0.2126 * color.red + 0.7152 * color.green + 0.0722 * color.blue};
    sample.color = color;
    return sample;
  }
  if (!read.number) return std::nullopt;
  double value = *read.number;
  if (settings.remap) {
    // Remap (6.2): position between Input Min/Max, Invert, the Field Remap curve, then Output.
    double position = data_source_remap_position(settings, value);
    if (field.invert) position = 1.0 - position;
    if (!identity_field_remap(field.remap))
      position = evaluate_spline_profile(field.remap, position).value_or(position);
    value = data_source_remap_output(settings, position);
  }
  return FieldSourceSample{value};
}

}  // namespace vecto::core
