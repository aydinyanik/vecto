#pragma once
#include "vecto/core/document_value_types.hpp"
#include <string>
#include <cstdint>
namespace vecto::core {
class Document;
struct AppearanceEntry;
struct EffectEntry;
// Complete persistence projection of paint/effect settings, kept in step with
// registered properties without duplicating their field lists.
std::string semantic_entry_encoding(const Document&, const Uuid&, const AppearanceEntry&, std::uint32_t);
std::string semantic_effect_encoding(const Document&, const Uuid&, const EffectEntry&, std::uint32_t);
}
