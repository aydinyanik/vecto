#include "text_font_resources.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/text_typography.hpp"
#include <algorithm>
#include <initializer_list>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace vecto::core::text_resources {
bool complete_text_fonts(const Document& document, const TextIntent& text, TextFontResources& fonts,
                         std::stop_token stop) {
  Capture capture;
  capture.fonts = std::move(fonts);
  for (const auto& blob : capture.fonts.blobs) capture.bytes += blob->bytes.size();
  std::vector<VectoTextFontBytes> local_fonts;
  for (const auto& link : text.linked_fonts) {
    if (link.resource) local_fonts.push_back({link.resource->bytes.data(), link.resource->bytes.size()});
  }
  std::set<double> weights{text.font.weight};
  std::set<std::uint16_t> stretches{text.font.stretch};
  for (const auto& span : text.spans) {
    if (!span.style.font) continue;
    const auto request = span.style.font->resolve(text.font);
    weights.insert(request.weight);
    stretches.insert(request.stretch);
  }
  for (const auto& track : document.composed_read_animation_tracks()) {
    if (track.owner != text.id) continue;
    const auto property = text_unranged_property(track.property);
    if (property != kTextFontWeight && property != kTextFontStretch) continue;
    double low = std::numeric_limits<double>::infinity(), high = -low;
    for (const auto& key : track.keys) {
      const auto* number = std::get_if<double>(&key.value);
      if (!number) continue;
      low = std::min(low, *number);
      high = std::max(high, *number);
      if (property == kTextFontWeight) weights.insert(*number);
      if (property == kTextFontStretch) stretches.insert(static_cast<std::uint16_t>(*number));
    }
    // Interpolation passes the faces between the keys too: a static family's Regular
    // between Light and Bold keys is otherwise never captured for frozen output.
    if (property == kTextFontWeight)
      for (double weight = 100; weight <= 900; weight += 100)
        if (weight > low && weight < high) weights.insert(weight);
    if (property == kTextFontStretch)
      for (const std::uint16_t stretch : std::initializer_list<std::uint16_t>{50, 62, 75, 87, 100, 112, 125, 150, 200})
        if (stretch > low && stretch < high) stretches.insert(stretch);
  }
  const auto content = text.content.empty() ? std::string("A") : text.content;
  bool complete = true;
  for (const auto& [requested, style] : reference_font_requests(document, text)) {
    auto family = requested;
    const auto linked = std::ranges::find_if(text.linked_fonts, [&](const auto& link) {
      return link.family == requested && link.style == style && link.resource;
    });
    if (linked != text.linked_fonts.end()) family = linked->resolved_family;
    for (const auto weight : weights) {
      for (const auto stretch : stretches) {
        if (stop.stop_requested()) throw std::runtime_error("Cancelled");
        VectoTextShapeInput input{};
        input.abi_version = VECTO_TEXT_ABI_VERSION;
        input.utf8 = reinterpret_cast<const std::uint8_t*>(content.data());
        input.utf8_length = content.size();
        input.family_utf8 = reinterpret_cast<const std::uint8_t*>(family.data());
        input.family_length = family.size();
        input.style_utf8 = reinterpret_cast<const std::uint8_t*>(style.data());
        input.style_length = style.size();
        input.weight = static_cast<float>(weight);
        input.stretch = stretch;
        input.size = 16;
        input.leading = 1.2F;
        input.typography.scale_x = 1;
        input.typography.scale_y = 1;
        input.typography.tab_interval = 96;
        input.font_sink = Capture::receive;
        input.font_sink_context = &capture;
        input.font_family_sink = Capture::receive_family;
        if (!local_fonts.empty()) {
          input.frozen_fonts = local_fonts.data();
          input.frozen_font_count = local_fonts.size();
          input.font_collection_mode = 1;
        }
        VectoTextShapeResult result{};
        if (vecto_text_shape(&input, &result) != 0) complete = false;
        vecto_text_shape_result_free(&result);
      }
    }
  }
  fonts = std::move(capture.fonts);
  return complete;
}
}  // namespace vecto::core::text_resources
