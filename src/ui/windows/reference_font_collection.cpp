#include "reference_jobs.hpp"
#include "../../evaluation/text_font_resources.hpp"
#include <stdexcept>

namespace vecto::ui::windows {
ReferenceFontResources complete_reference_fonts(const core::Document& document, ReferenceFontResources fonts,
                                                std::stop_token stop) {
  // Capture hidden text and authored font choices which are not sampled at the playhead.
  for (const auto& text : document.texts()) {
    if (!core::text_resources::complete_text_fonts(document, text, fonts[text.id.text()], stop))
      throw std::runtime_error("Cannot capture font resources for " + text.name);
  }
  return fonts;
}
} // namespace vecto::ui::windows
