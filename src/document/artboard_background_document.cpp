#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"

namespace vecto::core {
bool Document::set_artboard_background(const Uuid& id, Color background, bool transparent) noexcept {
  if(!valid_color(background)) return false;
  auto* board=mutable_find<ArtboardIntent>(id);
  if(!board || (board->background==background && board->transparent_background==transparent)) return false;
  board->background=background; board->transparent_background=transparent;
  // The backdrop changes, not any object/source dependency or physics bake.
  mark_paint_changed({});
  return true;
}
bool Document::set_artboard_seamless(const Uuid& id, ArtboardSeamless seamless) noexcept {
  if(artboard_seamless_name(seamless).empty()) return false;
  auto* board=mutable_find<ArtboardIntent>(id);
  if(!board || board->seamless==seamless) return false;
  board->seamless=seamless;
  // Only how the board's artwork repeats changes, not any object dependency.
  mark_paint_changed({});
  return true;
}
} // namespace vecto::core
