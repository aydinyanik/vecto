#pragma once
#include "vecto/core/document_value_types.hpp"
#include <unordered_set>
namespace vecto::core {
class Document;
[[nodiscard]] bool valid_document_hierarchy(const Document&, std::unordered_set<Uuid>& owned);
}
