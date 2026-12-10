#pragma once
#include "vecto/core/document_value_types.hpp"
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>
namespace vecto::core {
class Document;
struct GltfSource;
struct ImageIntent;
// Index binding is valid only for its accepted source revision and layout.
struct GltfProxy final {
  Uuid reference;
  std::string revision, layout;
  std::size_t node{};
  friend bool operator==(const GltfProxy&, const GltfProxy&) = default;
};
[[nodiscard]] std::string gltf_layout_identity(const GltfSource&);
// Caller stages the document: any failure discards the entire placement/update.
[[nodiscard]] bool reconcile_gltf_hierarchy(Document&, const Uuid&, std::string& error);
[[nodiscard]] bool valid_gltf_hierarchy(const Document&) noexcept;
[[nodiscard]] bool gltf_proxy_property(const Document&, const Uuid&, std::string_view) noexcept;
[[nodiscard]] std::vector<bool> gltf_node_visibility(const Document&, const ImageIntent&);
}
