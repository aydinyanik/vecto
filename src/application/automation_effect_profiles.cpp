#include "vecto/core/automation_effect_profiles.hpp"
#include "vecto/core/appearance.hpp"

#include <algorithm>
#include <array>
#include <cmath>

// The FX curve bridge (Python API / MCP): the curves the inspector's curve editors edit and the
// EffectProperties each editor sends, so bridge edits take the same EffectCommands path.
namespace vecto::core {
namespace {
using T = EffectType;
constexpr std::array kCurves{
    EffectProfileCurve{T::distance, "falloff", "Distance Falloff", "distance.falloff.point.", 0, 0., 1.},
    EffectProfileCurve{T::light_wrap, "falloff", "Light Wrap Falloff", "light_wrap.falloff.point.", 0, 0., 1.},
    EffectProfileCurve{T::erode_dilate, "profile", "Erode / Dilate Falloff Profile", "morphology.profile.point.", 0, 0., 1.},
    EffectProfileCurve{T::swirl, "remap", "Swirl Remap", "swirl.remap.point.", 0, 0., 1.},
    EffectProfileCurve{T::auto_gain, "remap", "Auto Gain Remap", "auto_gain.remap.point.", 0, 0., 1.},
    EffectProfileCurve{T::organic_flow, "source_remap", "Source Remap", "organic_flow.source_remap.point.", 0, 0., 1.},
    EffectProfileCurve{T::surface_map, "response", "Reflection Response", "surface_map.response.point.", 0, 0., 1.},
    EffectProfileCurve{T::contour_lines, "remap", "Contour Remap", "contour.remap.point.", 0, 0., 1.},
    EffectProfileCurve{T::bevel_emboss, "inner", "Bevel Profile", "bevel.profile.inner.point.", 0, 0., 1.},
    EffectProfileCurve{T::bevel_emboss, "outer", "Bevel Profile", "bevel.profile.outer.point.", 1, 0., 1.},
    EffectProfileCurve{T::bevel_emboss, "gloss", "Bevel Profile", "bevel.profile.gloss.point.", 2, 0., 1.},
    EffectProfileCurve{T::echo, "opacity", "Echo Curve", "echo.opacity.point.", 0, 0., 1.},
    EffectProfileCurve{T::echo, "hue", "Echo Curve", "echo.hue.point.", 1, -180., 180.},
    EffectProfileCurve{T::echo, "scale", "Echo Curve", "echo.scale.point.", 2, 0., 2.},
    EffectProfileCurve{T::hsv_curves, "hue_hue", "HSV Curve", "hsv.hue_hue.point.", 0, -1., 1.},
    EffectProfileCurve{T::hsv_curves, "hue_saturation", "HSV Curve", "hsv.hue_saturation.point.", 1, -1., 1.},
    EffectProfileCurve{T::hsv_curves, "hue_brightness", "HSV Curve", "hsv.hue_brightness.point.", 2, -1., 1.},
    EffectProfileCurve{T::hsv_curves, "luminance_saturation", "HSV Curve", "hsv.luminance_saturation.point.", 3, -1., 1.},
    EffectProfileCurve{T::hsv_curves, "saturation_saturation", "HSV Curve", "hsv.saturation_saturation.point.", 4, -1., 1.},
    EffectProfileCurve{T::hsv_curves, "saturation_brightness", "HSV Curve", "hsv.saturation_brightness.point.", 5, -1., 1.},
    // Curves resets a channel to identity instead of applying a whole profile.
    EffectProfileCurve{T::curves, "master", "Curves", "curves.master.point.", 0, 0., 1., false},
    EffectProfileCurve{T::curves, "red", "Curves", "curves.red.point.", 1, 0., 1., false},
    EffectProfileCurve{T::curves, "green", "Curves", "curves.green.point.", 2, 0., 1., false},
    EffectProfileCurve{T::curves, "blue", "Curves", "curves.blue.point.", 3, 0., 1., false},
    EffectProfileCurve{T::curves, "alpha", "Curves", "curves.alpha.point.", 4, 0., 1., false},
};

LifecycleRefusal invalid(std::string message) { return {"invalid_request", std::move(message)}; }
bool finite(const std::optional<double>& value) { return !value || std::isfinite(*value); }
bool finite(const std::optional<Point>& value) { return !value || (std::isfinite(value->x) && std::isfinite(value->y)); }
}  // namespace

std::span<const EffectProfileCurve> effect_profile_curves() noexcept { return kCurves; }

const EffectProfileCurve* find_effect_profile_curve(EffectType type, std::string_view name) noexcept {
  const auto found = std::ranges::find_if(kCurves, [&](const EffectProfileCurve& curve) {
    return curve.type == type && curve.name == name;
  });
  return found == kCurves.end() ? nullptr : &*found;
}

const std::vector<SplineProfilePoint>* effect_profile_points(const EffectEntry& effect,
                                                             const EffectProfileCurve& curve) noexcept {
  if (effect.type != curve.type) return nullptr;
  switch (curve.type) {
    case T::distance: return &effect.distance.falloff;
    case T::light_wrap: return &effect.light_wrap.falloff;
    case T::erode_dilate: return &effect.morphology.profile;
    case T::swirl: return &effect.swirl.remap;
    case T::auto_gain: return &effect.auto_gain.remap;
    case T::organic_flow: return &effect.organic_flow.source_remap;
    case T::surface_map: return &effect.surface_map.response;
    case T::contour_lines: return &effect.contour.remap;
    case T::bevel_emboss: return &effect.bevel_profiles[curve.channel];
    case T::echo: return &effect.echo_profiles[curve.channel];
    case T::hsv_curves: return &effect.hsv.curves[curve.channel];
    case T::curves: return &effect.curves.channels[curve.channel];
    default: return nullptr;
  }
}

EffectProperties effect_profile_edit(const EffectProfileCurve& curve, const Uuid& effect,
                                     std::vector<SplineProfilePoint> points, bool replace_values) {
  EffectProperties p;
  auto& v = points;
  const bool r = replace_values;
  switch (curve.type) {
    case T::distance: p.distance_falloff = DistanceFalloffProperties{effect, std::move(v), r}; break;
    case T::light_wrap: p.light_wrap_falloff = LightWrapFalloffProperties{effect, std::move(v), r}; break;
    case T::erode_dilate: p.morphology_profile = MorphologyProfileProperties{effect, std::move(v), r}; break;
    case T::swirl: p.swirl_remap = SwirlRemapProperties{effect, std::move(v), r}; break;
    case T::auto_gain: p.auto_gain_remap = AutoGainRemapProperties{effect, std::move(v), r}; break;
    case T::organic_flow: p.organic_source_remap = OrganicSourceRemapProperties{effect, std::move(v), r}; break;
    case T::surface_map: p.surface_response = SurfaceResponseProperties{effect, std::move(v), r}; break;
    case T::contour_lines: p.contour_remap = ContourRemapProperties{effect, std::move(v), r}; break;
    case T::bevel_emboss: p.bevel_profile = BevelProfileProperties{curve.channel, effect, std::move(v), r}; break;
    case T::echo: p.echo_profile = EchoProfileProperties{curve.channel, effect, std::move(v), r}; break;
    case T::hsv_curves: {
      auto& edit = p.hsv_curve.emplace();
      edit.source_effect = effect;
      edit.channel = curve.channel;
      edit.points = std::move(v);
      edit.replace_values = r;
      break;
    }
    case T::curves: {
      auto& edit = p.curve_channel.emplace();
      edit.channel = static_cast<EffectColorChannel>(curve.channel);
      edit.source_effect = effect;
      edit.points = std::move(v);
      break;
    }
    default: break;
  }
  return p;
}

std::optional<LifecycleRefusal> resolve_effect_profile_points(
    const EffectProfileCurve& curve, const std::vector<SplineProfilePoint>& displayed,
    const std::vector<DeformerRemapPoint>& request, std::vector<SplineProfilePoint>& out) {
  if (request.size() < 2 || request.size() > kEffectProfilePoints)
    return LifecycleRefusal{"limit_exceeded", "A curve has 2 to 64 points"};
  out.clear();
  for (std::size_t i = 0; i < request.size(); ++i) {
    const auto& point = request[i];
    if (!finite(point.position) || !finite(point.value) || !finite(point.in_handle) || !finite(point.out_handle))
      return invalid("Curve coordinates must be finite");
    SplineProfilePoint value;
    if (!point.id.empty()) {
      const auto found = std::ranges::find_if(displayed, [&](const SplineProfilePoint& p) { return p.id.text() == point.id; });
      if (found == displayed.end()) return LifecycleRefusal{"unknown_point", "The curve has no point " + point.id};
      if (std::ranges::find(out, found->id, &SplineProfilePoint::id) != out.end())
        return invalid("A curve point is listed twice");
      value = *found;
    } else if (!point.position || !point.value) {
      return invalid("A new curve point needs position and value");
    } else {
      // The endpoints keep their identity (and animation tracks), as in the curve editor.
      const bool first = i == 0, last = i + 1 == request.size();
      const bool reuse = !displayed.empty() && (first || last);
      value.id = reuse ? (first ? displayed.front().id : displayed.back().id) : make_uuid_v7();
      if (reuse && std::ranges::find(out, value.id, &SplineProfilePoint::id) != out.end()) value.id = make_uuid_v7();
    }
    if (point.position) value.position = *point.position;
    if (point.value) value.value = *point.value;
    if (point.in_handle) value.in_handle = *point.in_handle;
    if (point.out_handle) value.out_handle = *point.out_handle;
    if (point.linked) value.tangents_linked = *point.linked;
    out.push_back(value);
  }
  if (out.front().position != 0.0 || out.back().position != 1.0)
    return LifecycleRefusal{"out_of_range", "A curve runs from position 0 to position 1"};
  for (std::size_t i = 0; i < out.size(); ++i) {
    if (i && out[i].position <= out[i - 1].position)
      return LifecycleRefusal{"out_of_range", "Curve point positions must increase strictly"};
    if (out[i].value < curve.minimum || out[i].value > curve.maximum)
      return LifecycleRefusal{"out_of_range", "Curve values must lie within the curve's minimum and maximum"};
  }
  return std::nullopt;
}
}  // namespace vecto::core
