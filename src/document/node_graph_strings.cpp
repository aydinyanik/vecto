#include "vecto/core/node_graph.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
bool valid_graph_string(std::string_view value) {
  return value.size() <= kGraphStringLimit && valid_utf8(value);
}
bool graph_string_input(PropertyGraphNodeKind kind, std::size_t port) {
  using K = PropertyGraphNodeKind;
  if (port >= graph_node_type(kind)->input_count) return false;
  switch (kind) {
    case K::concatenate: case K::replace: case K::trim: case K::uppercase:
    case K::lowercase: case K::string_length: case K::format: return true;
    case K::substring: return port == 0;
    default: return false;
  }
}
bool graph_string_parameter(PropertyGraphNodeKind kind, std::size_t port) {
  if (kind == PropertyGraphNodeKind::string) return port == 0;
  for (const auto& type : kGraphNodeTypes)
    if (graph_node_family(type.kind) == graph_node_family(kind) && graph_string_input(type.kind, port)) return true;
  return false;
}

} // namespace vecto::core
