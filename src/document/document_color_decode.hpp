#pragma once

#include "vecto/core/color.hpp"

#include <optional>
#include <string_view>

namespace vecto::core::detail {

// Parses a serialized document-owned color. While DocumentCodec re-decodes a
// document for Assign/Convert to Profile or a CMYK profile change, the active
// document-wide remap applies, so codecs outside serialization.cpp (custom
// properties, rig poses, particle looks) change with the rest of the document.
[[nodiscard]] std::optional<Color> decoded_document_color(std::string_view text) noexcept;

}  // namespace vecto::core::detail
