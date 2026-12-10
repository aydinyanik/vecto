#pragma once
#include "vecto/core/lens_flare.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
// Lens Flare presets (LF-3): complete lens designs for the preset gallery. A preset
// stores the look (the Look macros, Flicker, the shared Aperture and the Lens Surface
// generator values), the elements and the groups; never the Light Source (mode,
// position, offsets, size, colour, followed object), the Lens Center, Strength, Show,
// the dirt image or the occluders, which belong to the shot.
//
// Built-in presets are read-only and keep their IDs (the eight starter looks use their
// look tokens); user presets carry a UUID and live in the user's preset library.
inline constexpr std::array<std::string_view, 8> lens_flare_preset_categories{
    "Anamorphic", "Cinematic", "Sun & Sky", "Practical", "Vintage", "Sci-Fi", "Stylized/Cel", "Subtle"};
inline constexpr std::size_t kLensFlareMaxUserPresets = 256;
inline constexpr std::size_t kLensFlareMaxPresetTags = 8;
inline constexpr std::size_t kLensFlarePresetNameLength = 64;
inline constexpr std::size_t kLensFlarePresetTagLength = 32;
// Preset files (and the stored user library) are bounded.
inline constexpr std::size_t kLensFlarePresetFileLimit = 8u << 20;

struct LensFlarePresetValues final {
  // Only preset-owned values (lens_flare_preset_owns); a value a preset leaves unset is
  // the new-FX default when the preset applies.
  LensFlarePatch look;
  std::vector<LensFlareElement> elements;
  std::vector<LensFlareGroup> groups;
  friend bool operator==(const LensFlarePresetValues&, const LensFlarePresetValues&) = default;
};

struct LensFlarePreset final {
  std::string id;
  std::string name;
  std::string category;
  std::vector<std::string> tags;
  bool builtin{};
  LensFlarePresetValues values;
  friend bool operator==(const LensFlarePreset&, const LensFlarePreset&) = default;
};

// How a preset reaches an FX. Keep (Apply with "Keep my Light Source, animation and
// occluders", the default): the preset's look, elements and groups replace the FX's;
// the Light Source, Lens Center, their animation and the occluders stay. Replace (the
// box off): additionally the Light Source and Lens Center return to a new FX's
// defaults, every Lens Flare track of the FX goes and the occluders (Mask objects and
// Field layers) are removed. Merge (Add Its Elements): the preset's elements and groups
// are appended with fresh IDs; nothing else changes.
enum class LensFlarePresetMode : std::uint8_t { keep, replace, merge };

// Whether a "lens_flare.<member>" property (or a bare member name) is a preset value.
[[nodiscard]] bool lens_flare_preset_owns(std::string_view property) noexcept;
// Every preset-owned value of `values.look`, unset ones filled with the new-FX defaults.
[[nodiscard]] LensFlarePatch lens_flare_preset_look(const LensFlarePresetValues& values);
// The look applied over `current`: an Image dirt source (the shot's own image) stays.
[[nodiscard]] LensFlarePatch lens_flare_preset_look_for(const LensFlareSettings& current,
                                                        const LensFlarePresetValues& values);
// The preset values of an FX (every owned value, the elements and groups) with fresh
// element, group, ramp stop and curve point IDs.
[[nodiscard]] LensFlarePresetValues capture_lens_flare_preset(const LensFlareSettings&);
// The same values with fresh IDs (memberships follow their groups). Applying or
// merging always renews, so a preset never shares IDs (or tracks) with an FX.
[[nodiscard]] LensFlarePresetValues renew_lens_flare_preset(const LensFlarePresetValues&);
// The settings after applying `values` in `mode` (IDs as given: renew first). Empty
// when a merge would exceed kLensFlareMaxElements or kLensFlareMaxGroups.
[[nodiscard]] std::optional<LensFlareSettings> apply_lens_flare_preset(LensFlareSettings settings,
    const LensFlarePresetValues& values, LensFlarePresetMode mode);
// Whether the settings still show the preset: equal owned values, elements and groups
// apart from their IDs.
[[nodiscard]] bool lens_flare_shows_preset(const LensFlareSettings&, const LensFlarePresetValues&);

// Name (1..64 bytes), category (1..64 bytes), at most 8 tags of 1..32 bytes, a valid
// look and element list (as valid_lens_flare checks it) and only owned look values.
[[nodiscard]] bool valid_lens_flare_preset(const LensFlarePreset&);

// The built-in library: the eight starter looks first (IDs = lens_flare_look_names),
// then the seed presets, in gallery order.
[[nodiscard]] const std::vector<LensFlarePreset>& builtin_lens_flare_presets();
[[nodiscard]] const LensFlarePreset* find_builtin_lens_flare_preset(std::string_view id);

// Portable preset files: versioned JSON ("vecto.lens_flare_presets", version 1) of
// presets with their name, category, tags and values. Decoding refuses unknown formats,
// newer versions and invalid presets (nothing is returned then); decoded presets have
// fresh IDs, are not built-in and keep the file's preset IDs only when they are UUIDs.
[[nodiscard]] std::string encode_lens_flare_presets(std::span<const LensFlarePreset>);
struct LensFlarePresetDecode final {
  std::vector<LensFlarePreset> presets;
  std::string error;  // empty on success
};
[[nodiscard]] LensFlarePresetDecode decode_lens_flare_presets(std::string_view bytes);
} // namespace vecto::core
