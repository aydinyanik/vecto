#pragma once
// File names in Data Source cells (docs/features/data-sources.md 6.4): the file a cell names, and
// the columns of a document that are read as file names.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/graph_data_cell.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

class Document;
struct DataSourceIntent;

// The folder a source's relative file names start in: its Files Folder, else its data file's
// folder. Empty for an address without one; a relative name then stays unresolved.
[[nodiscard]] std::string data_files_folder(const DataSourceIntent& source);

// The file `cell` names: an https address or an absolute path as written, otherwise a path in
// `folder`. Empty for an empty cell. The disk is not read.
[[nodiscard]] std::string resolve_data_file(std::string_view folder, std::string_view cell);

// One reader of file names. `source` is empty when a graph computes the name itself, so its
// files cannot be listed from a column.
struct DataImageUse final {
  Uuid source;
  GraphDataColumn column;
  Uuid reader;  // The Data Source Field or the graph's owner.
  Uuid image;
  bool by_path{};  // Row by Path (4.5): the path can be keyed, so its files are not listed either.
  friend bool operator==(const DataImageUse&, const DataImageUse&) = default;
};
[[nodiscard]] std::vector<DataImageUse> data_image_uses(const Document&);

}  // namespace vecto::core
