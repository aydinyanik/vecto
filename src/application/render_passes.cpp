#include "vecto/application/render_passes.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <optional>
#include <stdexcept>
#include <string>

namespace vecto::application {
namespace {
using image_io::ExrPass;
constexpr std::size_t kMaxPasses = 64;

// The lowercase last segment of a pass name: "ViewLayer.DiffDir" -> "diffdir",
// "VRayDiffuseFilter" -> "diffusefilter".
std::string segment(std::string_view name) {
  const auto cut = name.find_last_of("./");
  std::string out(cut == std::string_view::npos ? name : name.substr(cut + 1));
  std::ranges::transform(out, out.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  if (out.starts_with("vray") && out.size() > 4) out.erase(0, 4);
  return out;
}
bool has_rgb(const ExrPass& pass) {
  const auto has = [&](char component) {
    return std::ranges::any_of(pass.channels, [&](const std::string& channel) {
      return image_io::exr_channel_component(channel) == component;
    });
  };
  return has('r') && has('g') && has('b');
}
// Raw (unfiltered) lighting: V-Ray's RawLighting, Redshift's DiffuseLightingRaw.
std::optional<std::string_view> raw_base(std::string_view s) {
  if (s.size() > 3 && s.starts_with("raw")) return s.substr(3);
  if (s.size() > 3 && s.ends_with("raw")) return s.substr(0, s.size() - 3);
  return std::nullopt;
}
template <std::size_t N> bool any_of(std::string_view s, const std::array<std::string_view, N>& list,
                                     bool (*match)(std::string_view, std::string_view)) {
  return std::ranges::any_of(list, [&](std::string_view entry) { return match(s, entry); });
}
bool equal(std::string_view s, std::string_view entry) { return s == entry; }
bool prefix(std::string_view s, std::string_view entry) { return s.starts_with(entry); }
bool suffix(std::string_view s, std::string_view entry) { return s.size() > entry.size() && s.ends_with(entry); }

// A color filter's stem and the lighting it multiplies (Cycles DiffCol x DiffDir +
// DiffInd; V-Ray DiffuseFilter x RawLighting + RawGI).
std::optional<std::string> filter_stem(std::string_view s) {
  if (suffix(s, "col")) return std::string(s.substr(0, s.size() - 3));
  if (suffix(s, "filter")) return std::string(s.substr(0, s.size() - 6));
  return std::nullopt;
}
bool lights_filter(std::string_view stem, std::string_view s) {
  if (const auto raw = raw_base(s)) {
    // Diffuse filters multiply direct and indirect raw lighting; totals would add twice.
    if (stem == "diffuse") return *raw == "lighting" || *raw == "gi" || *raw == "diffuselighting";
    return raw->starts_with(stem.substr(0, std::min<std::size_t>(stem.size(), 7)));
  }
  return s.size() > stem.size() && s.starts_with(stem) && (s.substr(stem.size()) == "dir" || s.substr(stem.size()) == "ind");
}
// The combined pass a raw-lighting filter group replaces, so it is not added twice.
bool replaced_by_raw(std::string_view stem, std::string_view s) {
  if (stem == "diffuse") return s == "lighting" || s == "gi" || s == "diffuselighting";
  return s.starts_with(stem.substr(0, std::min<std::size_t>(stem.size(), 7)));
}
std::string filter_title(const std::string& stem, const std::string& fallback) {
  constexpr std::array<std::pair<std::string_view, std::string_view>, 6> titles{{{"diff", "Diffuse"},
      {"diffuse", "Diffuse"}, {"gloss", "Glossy"}, {"trans", "Transmission"}, {"reflection", "Reflection"},
      {"refraction", "Refraction"}}};
  for (const auto& [key, title] : titles) if (stem == key) return std::string(title);
  return fallback;
}
}  // namespace

RenderPassKind classify_render_pass(const ExrPass& pass, bool first) {
  using enum RenderPassKind;
  if (pass.cryptomatte) return cryptomatte;
  const auto s = segment(pass.name);
  constexpr std::array<std::string_view, 17> utility_names{"z", "depth", "n", "p", "normal", "normals", "position",
      "uv", "ao", "velocity", "vector", "mist", "id", "objectid", "materialid", "albedo", "alpha"};
  constexpr std::array<std::string_view, 6> utility_prefixes{"motion", "crypto", "velocity", "denois", "shadow", "matte"};
  if (!has_rgb(pass) || any_of(s, utility_names, equal) || any_of(s, utility_prefixes, prefix)) return utility;
  constexpr std::array<std::string_view, 5> beauty_names{"rgba", "rgb", "beauty", "combined", "image"};
  if (any_of(s, beauty_names, equal)) return beauty;
  if (filter_stem(s)) return color_filter;
  constexpr std::array<std::string_view, 26> light_names{"emission", "emit", "env", "environment", "diffuse",
      "specular", "gi", "lighting", "totallighting", "reflection", "reflect", "reflections", "refraction",
      "refract", "refractions", "sss", "selfillumination", "selfillum", "caustics", "transmission", "coat",
      "sheen", "volume", "diffuselighting", "specularlighting", "background"};
  constexpr std::array<std::string_view, 8> light_prefixes{"diffuse_", "specular_", "sss", "transmission",
      "coat", "sheen", "volume", "subsurface"};
  constexpr std::array<std::string_view, 4> light_suffixes{"_direct", "_indirect", "dir", "ind"};
  if (any_of(s, light_names, equal) || any_of(s, light_prefixes, prefix) || any_of(s, light_suffixes, suffix) ||
      raw_base(s))
    return light;
  return first ? beauty : utility;
}

std::vector<RenderPassKind> classify_render_passes(std::span<const ExrPass> passes) {
  using enum RenderPassKind;
  std::vector<RenderPassKind> kinds;
  for (std::size_t n = 0; n < passes.size(); ++n) kinds.push_back(classify_render_pass(passes[n], n == 0));
  std::vector<bool> paired(passes.size());
  for (std::size_t f = 0; f < passes.size(); ++f) {
    if (kinds[f] != color_filter) continue;
    const auto stem = *filter_stem(segment(passes[f].name));
    bool lit = false, raw = false;
    for (std::size_t n = 0; n < passes.size(); ++n)
      if (kinds[n] == light && lights_filter(stem, segment(passes[n].name))) {
        paired[n] = lit = true;
        raw = raw || raw_base(segment(passes[n].name)).has_value();
      }
    if (!lit) { kinds[f] = utility; continue; }
    if (raw) for (std::size_t n = 0; n < passes.size(); ++n) {
      const auto s = segment(passes[n].name);
      if (kinds[n] == light && !paired[n] && !raw_base(s) && replaced_by_raw(stem, s)) kinds[n] = utility;
    }
  }
  for (std::size_t n = 0; n < passes.size(); ++n)
    if (kinds[n] == light && !paired[n] && raw_base(segment(passes[n].name))) kinds[n] = utility;
  return kinds;
}

core::RenderPassPlacement plan_render_passes(std::span<const ExrPass> passes, const core::ImageIntent& source) {
  using enum RenderPassKind;
  if (passes.size() > kMaxPasses)
    throw std::runtime_error("The file stores " + std::to_string(passes.size()) + " passes; a Render Passes group takes at most 64");
  const auto kinds = classify_render_passes(passes);
  const auto image = [&](const ExrPass& pass, core::ImageAlpha alpha) {
    auto value = source;
    value.id = {}; value.parent.reset(); value.children.clear();
    // An asset identifies one decoded content, so each pass is its own asset of the file.
    value.asset = core::make_uuid_v7();
    value.layer = 0; value.pass = pass.name; value.name = pass.name; value.alpha = alpha;
    if (pass.width && pass.height) { value.width = pass.width; value.height = pass.height; }
    return value;
  };
  core::RenderPassPlacement plan;
  std::vector<bool> used(passes.size());
  for (std::size_t n = 0; n < passes.size(); ++n) {
    if (kinds[n] != beauty) continue;
    used[n] = true;
    if (std::ranges::find(passes[n].channels, "A") != passes[n].channels.end()) {
      plan.alpha = image(passes[n], core::ImageAlpha::automatic);
      plan.alpha->name = passes[n].name + " (alpha)";
    } else {
      plan.utility.push_back(image(passes[n], core::ImageAlpha::automatic));
    }
    break;
  }
  for (std::size_t f = 0; f < passes.size(); ++f) {
    if (kinds[f] != color_filter) continue;
    const auto s = segment(passes[f].name);
    const auto stem = *filter_stem(s);
    core::RenderPassPlacement::Filter filter{filter_title(stem, passes[f].name), image(passes[f], core::ImageAlpha::ignore), {}};
    for (std::size_t n = 0; n < passes.size(); ++n)
      if (kinds[n] == light && !used[n] && lights_filter(stem, segment(passes[n].name))) {
        filter.lighting.push_back(image(passes[n], core::ImageAlpha::ignore));
        used[n] = true;
      }
    used[f] = true;
    plan.filters.push_back(std::move(filter));
  }
  for (std::size_t n = 0; n < passes.size(); ++n) {
    if (used[n]) continue;
    if (kinds[n] == light) plan.light.push_back(image(passes[n], core::ImageAlpha::ignore));
    else plan.utility.push_back(image(passes[n], core::ImageAlpha::automatic));
  }
  if (plan.light.empty() && plan.filters.empty())
    throw std::runtime_error("The file stores no light passes to rebuild; place it as an image and choose a Pass instead");
  return plan;
}

}  // namespace vecto::application
