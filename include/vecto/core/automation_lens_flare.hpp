#pragma once
// LF-1 Lens Flare FX over explicit FX references (docs/features/lens-flare.md): a side-effect free describe of
// the ordered element list (with its groups) and the starter look the FX still matches, and element edits (add,
// remove, duplicate, move, rename, values, ramp, groups), Apply Look and the Mask-object occluders (add, remove, set a slot's
// object) through EffectCommands::set_effect_properties, the inspector's path. Light and Look values are
// ordinary FX parameters of `edit_effects` (`lens_flare.*`); Field occluders are the FX's Field layers (the
// shared Field methods, target "lens_flare.occlusion"). No Lens Flare parameter is a Field target.
#include "vecto/core/automation_effects.hpp"
#include "vecto/core/lens_flare.hpp"
#include "vecto/core/lens_flare_presets.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kLensFlareDescribed = 16, kLensFlareElementParameters = 48;

struct LensFlareEffectDescription final {
  EffectRef ref;  // as named by the caller
  Uuid definition, effect;
  bool enabled{};
  LensFlareSettings settings;          // authored base values
  std::optional<LensFlareLook> look;   // the starter look whose elements and macros the FX still matches
  // element and occluder channels with tracks ("lens_flare.element.<id>.<field>", "lens_flare.occluder.<slot>")
  std::vector<std::string> animated;
  std::vector<LensFlareOccluder> occluders;  // Mask-object occluder slots, in order
  std::size_t field_occluders{};             // the FX's Field layers (its Field occluders)
  // The published frame's lights (LF-4a): how many the flare draws (0 before it is
  // evaluated or without enabled output) and what gives them: "point", "object" (one
  // light following an object) or a population "cloner", "particles", "generator", "group".
  std::size_t lights{};
  std::string source_kind;
  // Bright Spots (LF-4b, source kind "bright_spots"): the analysis cells (candidate
  // lights) and what the GPU detection reported for a rendered frame, asynchronously
  // and never feeding the render: the lights' positions (artboard units, in cell
  // order). `detected_lights` is unset until a render has reported; `spots_current`
  // says the report is of the published frame and values (else it is the newest).
  std::size_t spot_candidates{};
  std::optional<std::size_t> detected_lights;
  std::vector<Point> spots;
  bool spots_current{};
  // Spots of the same report that give no light: closer than Min Spacing to a brighter
  // one, or past Max Lights (the canvas shows them dimmed).
  std::size_t spots_spaced{}, spots_over_max{};
};
struct LensFlareDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<LensFlareEffectDescription> effects;
  AutomationState state;
};

// vary: a seeded Variations take of the current look (LF-2a), as the inspector's button.
// Groups (LF-2b), as the element list's commands: group (Group Selected: `elements` join a new
// group at the first one's place), ungroup (`group`), set_group (`group` values in `parameters`
// — strength, offset_x, offset_y, stretch, enabled, tint — and/or `name`) and join_group
// (`element` moves into `group`, or out of its group with an empty `group`; drag in/out).
// apply_preset / merge_preset (LF-3): the gallery's Apply (`keep`: Keep my Light Source, animation and
// occluders; off: Replace) and Add Its Elements with `preset` (the desktop resolves the preset ID).
enum class LensFlareEditKind { add, remove, duplicate, move, rename, set, apply_look, add_occluder, remove_occluder,
                               set_occluder, vary, group, ungroup, set_group, join_group, apply_preset, merge_preset };
struct LensFlareEditRequest final {
  LensFlareEditKind kind{LensFlareEditKind::set};
  EffectRef effect;
  std::string element;                                  // every kind but add and apply_look
  LensFlareElementKind element_kind{LensFlareElementKind::glow};  // add
  std::optional<std::size_t> index;                     // add, duplicate (optional); move (required)
  std::string name;                                     // rename
  std::string look;                                     // apply_look: a lens_flare_look_names token
  std::string occluder;                                 // remove_occluder, set_occluder: the slot ID
  std::string object;                                   // add_occluder, set_occluder ("" empties the slot)
  // set: element fields ("amount", family attributes, "enabled", "color") and/or a whole ramp of
  // (offset, colour) stops; a ramp with the element's stop count keeps its stop IDs (and their tracks).
  std::vector<std::pair<std::string, AnimationValue>> parameters;
  std::optional<std::vector<GradientStop>> ramp;  // ids ignored
  // set: response curves by field ("center_response", "edge_response", "angle_response") as
  // (position, value) points from position 0 to 1 with smooth handles; an empty list is flat.
  // A curve with the element's point count keeps its point IDs (and their tracks).
  std::vector<std::pair<std::string, std::vector<std::pair<double, double>>>> curves;
  std::uint32_t seed{1};                                // vary
  std::vector<std::string> elements;                    // group: the member element IDs
  std::string group;                                    // ungroup, set_group, join_group ("" leaves)
  std::optional<LensFlarePresetValues> preset;          // apply_preset, merge_preset
  bool keep{true};                                      // apply_preset
};
}  // namespace vecto::core
