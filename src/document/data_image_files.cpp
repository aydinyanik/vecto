// File names in Data Source cells (docs/features/data-sources.md 6.4).
#include "vecto/core/data_image_files.hpp"

#include "vecto/core/data_source.hpp"
#include "vecto/core/data_source_field.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_source_target.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_data.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/property_graph_node_kind.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/text_field_targets.hpp"

#include <algorithm>

namespace vecto::core {
namespace {

std::string_view trimmed(std::string_view text) noexcept {
  constexpr std::string_view kSpace = " \t\r\n";
  const auto first = text.find_first_not_of(kSpace);
  if (first == std::string_view::npos) return {};
  return text.substr(first, text.find_last_not_of(kSpace) - first + 1);
}

// The uses of one graph: each Write of Image Source, by the Data Table it reads directly.
void graph_uses(const Uuid& owner, const NodeGraphTag& graph, std::vector<DataImageUse>& uses) {
  for (const auto& node : graph.nodes) {
    if (node.kind != PropertyGraphNodeKind::write_property) continue;
    for (std::size_t port = 0; port < node.input_properties.size() && port < node.inputs.size(); ++port) {
      if (node.input_properties[port] != kImageSource || !node.inputs[port]) continue;
      DataImageUse use;
      use.reader = owner;
      use.image = node.reference.target.empty() ? owner : node.reference.target;
      const auto* source = graph_node(graph, *node.inputs[port]);
      if (source && source->kind == PropertyGraphNodeKind::data_table && port < node.input_outputs.size() &&
          node.input_outputs[port] == kDataTableFile) {
        use.source = source->data_cell.source;
        use.column = source->data_cell.column;
        const auto row_by = graph_socket_value(*source, Uuid{std::string(kDataTableRowBy)}, GraphSocketAxis::none);
        const auto* mode = row_by ? std::get_if<std::string>(&*row_by) : nullptr;
        use.by_path = mode && *mode == kDataRowByPath;
      }
      uses.push_back(std::move(use));
    }
  }
}

}  // namespace

std::string data_files_folder(const DataSourceIntent& source) {
  if (!source.files_folder.empty()) return source.files_folder;
  if (source.locator.empty()) return {};
  return reference_utf8_path(reference_file_path(source.locator).parent_path());
}

std::string resolve_data_file(std::string_view folder, std::string_view cell) {
  cell = trimmed(cell);
  if (cell.empty() || cell.find('\0') != std::string_view::npos) return {};
  // Addresses are used as written; the loader accepts https only.
  if (cell.find("://") != std::string_view::npos) return std::string(cell);
  const auto file = reference_file_path(cell);
  if (file.is_absolute()) return reference_utf8_path(file.lexically_normal());
  if (folder.empty()) return std::string(cell);
  return reference_utf8_path((reference_file_path(folder) / file).lexically_normal());
}

std::vector<DataImageUse> data_image_uses(const Document& document) {
  std::vector<DataImageUse> uses;
  for (const auto& image : document.raster.images()) {
    if (image.field_assignments.empty() || !image_source_target(image)) continue;
    for (const auto& layer : field_layers_for_target(image.field_assignments, kImageSource)) {
      if (!text_valued_layer(document, layer)) continue;
      const auto& settings = document.find_field(layer.field_id)->data_source;
      uses.push_back({settings.source, settings.column, layer.field_id, image.id});
    }
  }
  if (!document.has_node_graphs()) return uses;
  for (const auto& owner : graph_objects(document)) {
    const auto* object = document.object_of(owner);
    if (!object) continue;
    for (const auto& attached : object->node_graphs)
      if (const auto* graph = graph_instance_source(document, attached)) graph_uses(owner, *graph, uses);
  }
  return uses;
}

bool image_source_target(const ImageIntent& image) noexcept {
  return !image.video && !image.gltf && !image.splat && !image.material_texture;
}

}  // namespace vecto::core
