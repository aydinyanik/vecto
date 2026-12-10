#include "vecto/core/editor_core.hpp"
#include "vecto/core/artboard_commands.hpp"

namespace vecto::core {
bool ArtboardCommands::artboard_background_edit_active(const Uuid& id) const noexcept {
  return editor_.session_.transaction && editor_.session_.transaction->artboard_background &&
      editor_.session_.transaction->captured_targets.size()==1 && editor_.session_.transaction->captured_targets.front()==id;
}
ActionResult ArtboardCommands::begin_artboard_background_edit(const Uuid& id) {
  if(!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit || editor_.tools_.pencil_stroke)
    return {false,"Finish or cancel the active edit before editing the artboard background"};
  const auto* board=editor_.session_.document.find_artboard(id);
  if(!board || board->locks.contains(LockScope::full_branch))
    return {false,"The artboard is unavailable or locked"};
  // Artboards are not object selections. Capture the explicit target without
  // changing object selection, active ID, playhead, Auto Key or evaluation quality.
  editor_.session_.transaction=Transaction{"Artboard Background",editor_.snapshot(),{id},std::nullopt};
  editor_.session_.transaction->artboard_background=true;
  return {true,{}};
}
ActionResult ArtboardCommands::set_artboard_background(const Uuid& id,std::optional<Color> color,
                                                       std::optional<bool> transparent) {
  if(!editor_.session_.document_open || editor_.session_.text_edit || editor_.tools_.pencil_stroke ||
      (editor_.session_.transaction && !artboard_background_edit_active(id)))
    return {false,"Finish or cancel the active edit before editing the artboard background"};
  const auto* board=editor_.session_.document.find_artboard(id);
  if(!board || board->locks.contains(LockScope::full_branch))
    return {false,"The artboard is unavailable or locked"};
  const auto next_color=color.value_or(board->background);
  const auto next_transparent=transparent.value_or(board->transparent_background);
  if(!valid_color(next_color)) return {false,"Invalid artboard background color"};
  if(next_color==board->background && next_transparent==board->transparent_background)
    return {true,"Artboard background unchanged"};
  std::optional<Snapshot> before;
  if(!editor_.session_.transaction) before=editor_.snapshot();
  if(!editor_.session_.document.set_artboard_background(id,next_color,next_transparent))
    return {false,"Unable to change artboard background"};
  editor_.evaluate();
  if(before) editor_.push_history("Artboard Background",std::move(*before));
  return {true,"Artboard background updated"};
}
ActionResult ArtboardCommands::set_artboard_seamless(const Uuid& id, ArtboardSeamless seamless) {
  if(!editor_.session_.document_open || editor_.session_.text_edit || editor_.tools_.pencil_stroke ||
      editor_.session_.transaction)
    return {false,"Finish or cancel the active edit before changing Seamless"};
  const auto* board=editor_.session_.document.find_artboard(id);
  if(!board || board->locks.contains(LockScope::full_branch))
    return {false,"The artboard is unavailable or locked"};
  if(artboard_seamless_name(seamless).empty()) return {false,"Invalid Seamless setting"};
  if(board->seamless==seamless) return {true,"Seamless unchanged"};
  auto before=editor_.snapshot();
  if(!editor_.session_.document.set_artboard_seamless(id,seamless))
    return {false,"Unable to change Seamless"};
  editor_.evaluate();
  editor_.push_history("Artboard Seamless",std::move(before));
  return {true,"Artboard Seamless updated"};
}
} // namespace vecto::core
