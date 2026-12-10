#pragma once
#include "vecto/core/document_value_types.hpp"
#include <array>
#include <string_view>

namespace vecto::core {
class Document;
inline constexpr std::array<std::string_view, 12> lens_blur_preset_names{
    "Circle", "Triangle", "Square", "Pentagon", "Hexagon", "Octagon",
    "Donut", "Star 3", "Star 4", "Star 5", "Heart", "Cross"};
// Native, white artwork with a live medium Chromatic Aberration effect. The
// hidden container is an ordinary editable source, never a baked bokeh bitmap.
[[nodiscard]] Uuid create_lens_blur_preset(Document&, const Uuid& artboard,
                                           std::size_t preset);
} // namespace vecto::core
