#pragma once
#include "vecto/core/action_result.hpp"
#include <string>
#include <string_view>
namespace vecto::core {
class Document;
// Self-contained, bounded snapshot of original preset intent and raster resources.
std::string encode_preset_default(const Document&);
ActionResult decode_preset_default(std::string_view, Document&);
}
