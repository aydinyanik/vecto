#pragma once
#include "vecto/core/document_value_types.hpp"
#include <optional>

namespace vecto::core { class Document; }
namespace vecto::application {
// A hierarchy preset uses its ordinary Group as the package boundary. FX-only
// attachments never hide the target's own hierarchy.
[[nodiscard]] std::optional<core::Uuid> setup_package(const core::Document&, const core::Uuid& owner);
}
