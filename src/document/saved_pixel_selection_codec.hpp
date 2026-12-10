#pragma once
// Saved selections in the document file (Selection › Save Selection).
#include <span>
#include <string>
#include <vector>

namespace vecto::core {
struct Json;
struct SavedPixelSelection;

// A JSON array: id, name, to_world [a, b, c, d, tx, ty], bounds [x, y, w, h] and
// the coverage bytes as base64 PackBits (paint_layer_tile_codec.hpp).
[[nodiscard]] std::string encode_saved_pixel_selections(std::span<const SavedPixelSelection>);
[[nodiscard]] bool decode_saved_pixel_selections(const Json&, std::vector<SavedPixelSelection>&);
}  // namespace vecto::core
