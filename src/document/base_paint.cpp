#include "vecto/core/base_paint.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"

#include <algorithm>

namespace vecto::core {
namespace {
const AppearanceEntry* first_base_entry(const Document& document, const Uuid& owner,
                                        AppearanceEntryKind kind) noexcept {
  const auto* appearance = document.appearance.appearance_of(owner);
  if (!appearance) return nullptr;
  const auto found = std::ranges::find(appearance->base_entries, kind, &AppearanceEntry::kind);
  return found == appearance->base_entries.end() ? nullptr : &*found;
}
}  // namespace

bool open_primitive(PrimitiveKind kind) noexcept {
  return kind == PrimitiveKind::arc || kind == PrimitiveKind::line || kind == PrimitiveKind::spiral ||
      kind == PrimitiveKind::fractal_curve || kind == PrimitiveKind::grid || kind == PrimitiveKind::pattern_grid;
}

const AppearanceEntry* base_fill_entry(const Document& document, const Uuid& owner) noexcept {
  return first_base_entry(document, owner, AppearanceEntryKind::fill);
}

const AppearanceEntry* base_stroke_entry(const Document& document, const Uuid& owner) noexcept {
  return first_base_entry(document, owner, AppearanceEntryKind::stroke);
}

AppearanceEntry* mutable_base_fill_entry(Document& document, const Uuid& owner) {
  auto* appearance = document.appearance.mutable_appearance_of(owner);
  if (!appearance) return nullptr;
  const auto found = std::ranges::find(appearance->base_entries, AppearanceEntryKind::fill, &AppearanceEntry::kind);
  return found == appearance->base_entries.end() ? nullptr : &*found;
}

AppearanceEntry* mutable_base_stroke_entry(Document& document, const Uuid& owner) {
  auto* appearance = document.appearance.mutable_appearance_of(owner);
  if (!appearance) return nullptr;
  const auto found = std::ranges::find(appearance->base_entries, AppearanceEntryKind::stroke, &AppearanceEntry::kind);
  return found == appearance->base_entries.end() ? nullptr : &*found;
}

namespace {
// Whether `properties` sets only fields `entry` already holds.
bool holds(const AppearanceEntry& entry, const AppearanceProperties& properties) {
  AppearanceProperties rest = properties;
  if (rest.enabled == entry.enabled) rest.enabled.reset();
  if (rest.color == entry.color) rest.color.reset();
  if (rest.stroke_width == entry.stroke_width) rest.stroke_width.reset();
  if (rest.stroke_cap == entry.stroke_cap) rest.stroke_cap.reset();
  return rest == AppearanceProperties{};
}

bool set_base_entry(Document& document, const Uuid& owner, const AppearanceEntry* entry,
                    const AppearanceProperties& properties) {
  if (!entry) return false;
  if (holds(*entry, properties)) return true;
  return document.appearance.set_appearance_properties({{{AppearanceOwnerKind::base, owner}, entry->id}}, properties);
}
}  // namespace

bool set_base_fill(Document& document, const Uuid& owner, const AppearanceProperties& properties) {
  return set_base_entry(document, owner, base_fill_entry(document, owner), properties);
}

bool set_base_stroke(Document& document, const Uuid& owner, const AppearanceProperties& properties) {
  return set_base_entry(document, owner, base_stroke_entry(document, owner), properties);
}

BasePaint base_paint(const Document& document, const Uuid& owner) noexcept {
  BasePaint result;
  if (const auto* fill = base_fill_entry(document, owner)) {
    result.fill = {fill->id, fill->color};
    result.fill_enabled = fill->enabled;
  }
  if (const auto* stroke = base_stroke_entry(document, owner))
    result.stroke = StrokeIntent{stroke->id, stroke->color, stroke->stroke_width, stroke->stroke_cap};
  return result;
}

}  // namespace vecto::core
