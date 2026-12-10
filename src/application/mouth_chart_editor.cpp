#include "vecto/core/editor_core.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/animation_clip_sheets.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {

ActionResult DrawingLayerCommands::set_mouth_chart(const Uuid& layer, std::optional<MouthChart> chart) {
  return edit_drawing_layers("Edit Mouth Chart", [&](Document& candidate, const Uuid& id) {
    auto sheet = *drawing_sheet_for_edit(candidate, id);
    // Only references this edit introduces are checked, so a reference that went
    // stale (a drawing moved out of the layer) never blocks unrelated chart edits.
    const auto& before = sheet.mouth_chart;
    const auto existing = [&](const Uuid& drawing) {
      return before && std::ranges::find(before->phonemes, drawing, &MouthPhoneme::drawing) != before->phonemes.end();
    };
    if (chart) {
      for (const auto& phoneme : chart->phonemes)
        if (!phoneme.drawing.text().empty() && !existing(phoneme.drawing) && candidate.parent_of(phoneme.drawing) != id)
          return std::string{"A phoneme names a drawing of another Drawing Layer"};
      if (!chart->dialogue.text().empty() && !(before && before->dialogue == chart->dialogue) &&
          !is_dialogue_source(candidate, chart->dialogue))
        return std::string{"Dialogue must be an audio clip or a Sound"};
    }
    sheet.mouth_chart = chart;
    if (!valid_drawing_sheet(sheet)) return std::string{"Phoneme labels must be unique and 1 to 32 bytes; at most 64 phonemes"};
    return candidate.set_drawing_sheet(id, std::move(sheet));
  }, {layer});
}

ActionResult DrawingLayerCommands::place_mouth_phoneme(const Uuid& layer, std::size_t index, std::int32_t frame) {
  const auto* group = editor_.session_.document.find_group(layer);
  const auto* chart = group && group->drawing_sheet && group->drawing_sheet->mouth_chart ? &*group->drawing_sheet->mouth_chart : nullptr;
  if (!chart || index >= chart->phonemes.size()) return {false, "No such phoneme"};
  const auto& phoneme = chart->phonemes[index];
  if (phoneme.drawing.text().empty() || editor_.session_.document.parent_of(phoneme.drawing) != layer)
    return {false, "Assign a drawing to " + phoneme.label + " first"};
  return expose_at("Place Phoneme", layer, frame, phoneme.drawing);
}
}  // namespace vecto::core
