#pragma once
// Drawing Layer exposures carried by animation clips (plan section 5, "Drawing Layer exposures in
// clips"). A clip's exposures stay in source frames; sampling composes a scene-frame sheet from the
// clips that win each frame (Step, from 50 % weight) and the layer's own exposures elsewhere. The
// authored sheet is never rewritten by sampling.
#include "vecto/core/animation_clips.hpp"
#include "vecto/core/drawing_sheet.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {

class Document;

// The source's exposures for the layer slot `slot`; nullptr when it carries none.
[[nodiscard]] const AnimationSourceSheet* animation_source_sheet(const AnimationSource&, const Uuid& slot) noexcept;
// The source exposures a Base clip plays on the Drawing Layer `layer`; nullptr when none.
[[nodiscard]] const AnimationSourceSheet* animation_clip_sheet(
    const AnimationSource&, const AnimationClip&, const Uuid& layer) noexcept;
// The sheet's exposures with each drawing resolved through the clip's bindings, still in source
// frames. A drawing the clip does not bind, or that no longer exists, shows as a blank.
[[nodiscard]] std::vector<DrawingExposure> animation_clip_bound_exposures(
    const Document&, const AnimationClip&, const AnimationSourceSheet&);

// The layer's exposures in scene frames as they play: each winning clip's exposures mapped through
// its timing (boundaries rounded to whole frames, never shorter than one frame), the layer's own
// exposures where no clip wins. nullopt when no clip plays this layer's drawings.
[[nodiscard]] std::optional<std::vector<DrawingExposure>> animation_clip_composed_exposures(
    const Document&, const Uuid& layer);
// Whole-frame spans [start, end) where a clip plays the layer's drawings at all; edits of the
// layer's own exposures there are refused. Sorted; empty when no clip plays them.
[[nodiscard]] std::vector<std::pair<std::int32_t, std::int32_t>> animation_clip_sheet_spans(
    const Document&, const Uuid& layer);

// What the drawing editors and views read for a Drawing Layer: in Edit Source of a clip carrying
// its exposures, the layer's sheet with the source's exposures (source frames, drawings resolved);
// otherwise the layer's sheet with the composed exposures. nullopt for anything else.
[[nodiscard]] std::optional<DrawingSheetIntent> drawing_sheet_for_edit(const Document&, const Uuid& layer);
// True when drawing_sheet_for_edit shows the edited source's exposures for this layer.
[[nodiscard]] bool drawing_sheet_edits_source(const Document&, const Uuid& layer) noexcept;
// The frame of drawing_sheet_for_edit's sheet that plays at `scene_frame`: the edited clip's own
// frame where Edit Source shows the layer's drawings, the scene frame otherwise.
[[nodiscard]] std::int32_t drawing_sheet_frame(const Document&, const Uuid& layer, std::int32_t scene_frame) noexcept;

// Why these objects cannot be deleted: a clip source still uses one of them as a drawing of a
// Drawing Layer that stays. Empty when none is.
[[nodiscard]] std::string animation_clip_drawing_delete_refusal(const Document&, const std::vector<Uuid>& deleted);

// Flatten Instance to Keys for exposures: writes the frames `clip` shows (from `original`) into the
// exposures in use of each Drawing Layer it plays, in `candidate`, which no longer holds the clip.
// Refused when the drawings would not play as they did. Adds the changed layers to `owners`.
[[nodiscard]] std::string flatten_animation_clip_sheets(const Document& original, const AnimationClip& clip,
                                                        Document& candidate, std::vector<Uuid>& owners);

// One sample per Drawing Layer a clip plays, keyed to the pseudo-channel; its value describes what
// shows at `frame`, so an unchanged drawing keeps its evaluated branch.
void append_animation_clip_sheet_samples(const Document&, double frame, std::vector<AnimationSample>&,
                                         const std::function<bool(const Uuid&)>& include_owner);
// Writes the composed exposures of the sample's layer into a sampled snapshot.
void apply_animation_clip_sheet_sample(Document& snapshot, const AnimationSample&);

}  // namespace vecto::core
