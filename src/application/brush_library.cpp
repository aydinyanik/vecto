#include "vecto/core/brush_library.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>

namespace vecto::core {
BrushLibrary::BrushLibrary() : presets_(builtin_brush_presets()) {}
const BrushPreset* BrushLibrary::find(const Uuid& id) const noexcept {
  const auto found = std::ranges::find(presets_, id, &BrushPreset::id);
  return found == presets_.end() ? nullptr : &*found;
}
Uuid BrushLibrary::save(std::string name, AppearanceEntry stroke, std::optional<Uuid> replace) {
  if (name.empty() || name.size() > 256 || stroke.kind != AppearanceEntryKind::stroke || !valid_appearance_entry(stroke)) return {};
  if (replace) for (auto& preset : presets_) if (preset.id == *replace && !preset.builtin) {
    preset.name = std::move(name); preset.stroke = std::move(stroke); return preset.id;
  }
  if (presets_.size() >= 256) return {};
  presets_.push_back({make_uuid_v7(), std::move(name), std::move(stroke), false});
  return presets_.back().id;
}
bool BrushLibrary::remove(const Uuid& id) {
  return std::erase_if(presets_, [&](const auto& preset) { return preset.id == id && !preset.builtin; }) != 0;
}
// Reuse the authoritative codec: a library is named sample objects carrying
// Stroke intent, so importing/exporting never needs a second appearance schema.
std::string BrushLibrary::encode(bool include_builtin) const {
  Document library;
  for (const auto& preset : presets_) if (include_builtin || !preset.builtin) {
    const auto owner = library.create_rectangle();
    if (!library.rename_node(owner, preset.name) || !library.appearance.apply_appearance_entry(owner, preset.stroke)) return {};
  }
  return DocumentCodec::encode(library);
}
ActionResult BrushLibrary::load(std::string_view bytes, bool append) {
  Document library{false};
  if (bytes.size() > kBrushLibraryFileLimit)
    return {false, "Brush library is larger than the " + std::to_string(kBrushLibraryFileLimit >> 20) + " MB limit"};
  const auto decoded = DocumentCodec::decode(bytes, library);
  if (!decoded.ok) return decoded;
  auto next = append ? presets_ : builtin_brush_presets();
  for (const auto& object : library.primitives()) {
    if (object.kind != PrimitiveKind::rectangle) continue;
    const auto* entries = library.appearance.appearance_entries({AppearanceOwnerKind::base, object.id});
    if (entries) for (auto it = entries->rbegin(); it != entries->rend(); ++it)
      if (it->kind == AppearanceEntryKind::stroke && it->brush_family != BrushFamily::none) {
        if (next.size() >= 256) return {false, "Brush library supports up to 256 presets"};
        next.push_back({make_uuid_v7(), object.name, *it, false}); break;
      }
  }
  presets_ = std::move(next);
  return {true, {}};
}
}  // namespace vecto::core
