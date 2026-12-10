#include "paint_index_authored_properties.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/paint_layer.hpp"

#include <algorithm>

namespace vecto::core {
namespace {
template <class D>
auto* paint_index_entry(D& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* layer = find_in<PaintLayerIntent>(document, owner);
  using Pointer = decltype(&layer->indexed->entries.front());
  if (!layer || !layer->indexed) return Pointer{};
  const auto found = std::ranges::find(layer->indexed->entries, binding.ids[0], &PaintColorEntry::id);
  return found == layer->indexed->entries.end() ? Pointer{} : &*found;
}

constexpr AuthoredProperty kPaintIndexProperties[]{
    {"paint.index.*.color", AnimationValueType::color, 0.0, 0.0, false, false,
        [](const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept
            -> std::optional<AnimationValue> {
          const auto* entry = paint_index_entry(document, binding, owner);
          if (!entry) return std::nullopt;
          return entry->color;
        },
        [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
          auto* entry = paint_index_entry(document, binding, owner);
          if (!entry) return false;
          entry->color = std::get<Color>(value);
          return true;
        }}};
}  // namespace

std::span<const AuthoredProperty> paint_index_authored_properties() noexcept { return kPaintIndexProperties; }

}  // namespace vecto::core
