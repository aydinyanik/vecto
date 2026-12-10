#pragma once
// One shared bridge for every FX spline curve the inspector edits in a curve editor
// (falloffs, remaps, responses, profiles, Curves and HSV Curves channels): a table of
// curves per FX kind, a read of their points and the EffectProperties edit the
// inspector's curve editor sends, so the bridge reuses its keying, Auto Key and undo.
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/automation_deformers.hpp"
#include "vecto/core/effect_types.hpp"
#include "vecto/core/noise.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
struct EffectEntry;
struct EffectProperties;

inline constexpr std::size_t kEffectProfilePoints = 64;

struct EffectProfileCurve final {
  EffectType type{EffectType::unknown};
  std::string_view name;     // the bridge's curve name, unique per FX kind
  std::string_view label;    // the inspector's name, used in the undo label
  std::string_view address;  // the animation address segment before the point ID
  std::size_t channel{};
  double minimum{}, maximum{1.0};  // the value range; positions run from 0 to 1
  bool replaceable{true};          // replace_values (the editor's whole-profile apply)
};
// Every FX kind's curves, kind by kind in the inspector's order.
[[nodiscard]] std::span<const EffectProfileCurve> effect_profile_curves() noexcept;
[[nodiscard]] const EffectProfileCurve* find_effect_profile_curve(EffectType, std::string_view name) noexcept;
[[nodiscard]] const std::vector<SplineProfilePoint>* effect_profile_points(const EffectEntry&,
                                                                           const EffectProfileCurve&) noexcept;

// The edit the curve editor sends for `points` on `effect` (the primary and only target).
[[nodiscard]] EffectProperties effect_profile_edit(const EffectProfileCurve&, const Uuid& effect,
                                                   std::vector<SplineProfilePoint> points, bool replace_values);

// Request points against the displayed (current-frame) curve: an `id` starts from that point,
// a point without one is new and needs position and value, except that the first and last
// requested points keep the displayed endpoints' IDs. Refuses unknown IDs, non-finite
// coordinates, counts outside 2-64, endpoints off 0 and 1, unsorted positions and values out
// of the curve's range; handle bounds are the model's check in the command.
[[nodiscard]] std::optional<LifecycleRefusal> resolve_effect_profile_points(
    const EffectProfileCurve&, const std::vector<SplineProfilePoint>& displayed,
    const std::vector<DeformerRemapPoint>& request, std::vector<SplineProfilePoint>& out);
}  // namespace vecto::core
