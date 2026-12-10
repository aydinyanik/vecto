#include "vecto/core/custom_property.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/preset_default_codec.hpp"
#include "project_paint.hpp"
#include <cstdint>
#include <stdexcept>

namespace vecto::core {
void CustomPropertyFamily::rewrite_preset_fallbacks(const std::function<void(Document&)>& rewrite) {
  // Each decoded default, and the document holding it, stays alive while its own
  // nested defaults decode: their Paint counts against the decoded budget.
  const auto held_paint = [](const Document& document) {
    std::uint64_t total{};
    for (const auto& layer : document.raster.paint_layers()) total += project_storage::decoded_paint_bytes(layer);
    return total;
  };
  const project_storage::HeldDecodedPaint root_paint{held_paint(document_)};
  std::size_t bytes{};
  const auto visit = [&](auto&& self, Document& document, unsigned depth) -> void {
    if (depth > 16) throw std::runtime_error("Preset default nesting exceeds the document resource limit");
    for (auto& record : document.custom_properties_) for (auto& preset : record.presets) {
      if (!preset.fallback_document) continue;
      bytes += preset.fallback_document->size();
      if (bytes > (256U << 20)) throw std::runtime_error("Preset defaults exceed the document resource limit");
      Document fallback;
      const auto decoded = decode_preset_default(*preset.fallback_document, fallback);
      if (!decoded.ok) throw std::runtime_error("Cannot read retained preset default: " + decoded.message);
      {
        const project_storage::HeldDecodedPaint fallback_paint{held_paint(fallback)};
        self(self, fallback, depth + 1);
      }
      rewrite(fallback);
      auto encoded = encode_preset_default(fallback);
      if (encoded.size() > (64U << 20)) throw std::runtime_error("Retained preset default exceeds 64 MiB");
      preset.fallback_document = std::make_shared<const std::string>(std::move(encoded));
    }
  };
  visit(visit, document_, 0);
}
}
