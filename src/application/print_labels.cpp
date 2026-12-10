#include "print_labels.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include <algorithm>
#include <stdexcept>

namespace vecto::application {
void prepare_print_labels(std::span<PrintPlacement> placements, std::stop_token stop) {
  if (std::none_of(placements.begin(), placements.end(), [](const auto& p) {
        return !p.tile_label.empty() && !p.label_path;
      })) return;
  core::Document document;
  core::RectangleEvaluator evaluator;
  const auto id = document.create_text({document.artboard().id});
  bool frozen = false;
  constexpr std::size_t label_budget = 64ULL * 1024 * 1024;
  std::size_t label_bytes = 0;
  for (const auto& placement : placements) {
    if (placement.label_path) label_bytes += core::canonical_path_bytes(*placement.label_path);
  }
  if (label_bytes > label_budget) throw std::runtime_error("Poster label geometry exceeds the 64 MiB budget");
  for (auto& placement : placements) {
    if (placement.tile_label.empty() || placement.label_path) continue;
    if (stop.stop_requested()) throw std::runtime_error("Print annotation preparation cancelled");
    auto text = *document.find_text(id);
    text.content = placement.tile_label;
    text.size = 8;
    if (!document.replace_text(id, std::move(text)))
      throw std::runtime_error("Cannot prepare poster assembly label");
    const auto result = evaluator.evaluate(document);
    if (!result.scene || result.scene->items.size() != 1)
      throw std::runtime_error("Cannot shape poster assembly label");
    const auto& item = result.scene->items.front();
    if (!item.path || item.path->elements.empty() || item.stale)
      throw std::runtime_error("Poster assembly label has no usable font outlines");
    if (item.path->bounds.width > placement.tile_window.width || item.path->bounds.height > 10)
      throw std::runtime_error("Paper is too small for a readable poster assembly label");
    const auto bytes = core::canonical_path_bytes(*item.path);
    if (bytes > label_budget - label_bytes)
      throw std::runtime_error("Poster label geometry exceeds the 64 MiB budget; select fewer tiles");
    label_bytes += bytes;
    placement.label_path = item.path;
    if (!frozen) {
      auto fonts = evaluator.accepted_text_fonts(id);
      if (fonts.blobs.empty()) throw std::runtime_error("Cannot capture poster assembly label font");
      evaluator.set_output_fonts({{id.text(), std::move(fonts)}});
      frozen = true;
    }
  }
}
}
