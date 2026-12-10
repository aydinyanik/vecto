#pragma once
#include "vecto/core/document_value_types.hpp"
namespace vecto::core {
class Document;
struct PathIntent;
// Called before replacing the primitive, while its semantic controls still exist.
void remap_dimension_attachments(Document&, const Uuid& source, const PathIntent& replacement);
}
