#pragma once
// Game Character export settings (GAME-004, docs/features/game-character-export.md).
// A defined character (CharacterDefinition::game_export, decision D10) is the export unit:
// everything inside its root is the character. The settings are delivery configuration,
// saved and undoable but never keyed (owner decision D5, docs/plans/game-character-runtime.md
// section 11).
#include "vecto/core/game_character_skin.hpp"  // GAME-032

#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace vecto::core {

inline constexpr double kGameCharacterMinimumScale = 0.1;
inline constexpr double kGameCharacterMaximumScale = 8.0;
inline constexpr std::uint32_t kGameCharacterMaximumPadding = 64;
inline constexpr std::size_t kGameCharacterMaximumNameBytes = 120;
// GAME-013: the Tolerance of Corrections, in document units.
inline constexpr double kGameCharacterMinimumTolerance = 0.01;
inline constexpr double kGameCharacterMaximumTolerance = 10.0;
inline constexpr double kGameCharacterDefaultTolerance = 0.25;
// GAME-045: the refusal for an object that is not a defined character (commands, export, bridge).
inline constexpr std::string_view kGameExportNeedsCharacter =
    "This object is not a defined character. Right-click it and choose Define Character first.";

// GAME-013: how the game deforms Mesh-bound parts (docs/plans/game-character-runtime.md 4.2).
// Live Mesh: Vecto's Mesh solver runs in the game. Corrections: fitted skinning weights plus
// correction shapes blended by the Bone angles. Both: the file carries both data sets.
enum class GameCharacterDeformation : std::uint8_t { live_mesh, corrections, both };

// GAME-044: the atlas Sizes, each a multiple of Atlas Scale (one bit each; at least one on).
inline constexpr std::uint8_t kGameCharacterSizeHalf = 1;    // 0.5x
inline constexpr std::uint8_t kGameCharacterSizeOne = 2;     // 1x
inline constexpr std::uint8_t kGameCharacterSizeDouble = 4;  // 2x
inline constexpr std::uint8_t kGameCharacterSizesAll = 7;
// GAME-044: the largest atlas page edge, one of 1024, 2048, 4096 and 8192 pixels.
inline constexpr std::uint32_t kGameCharacterDefaultPageSize = 4096;
// GAME-044: how atlas pages store transparency (format.md INFO alpha_mode).
enum class GameCharacterAlpha : std::uint8_t { premultiplied, straight };

struct GameCharacterIntent final {
  // File name without extension; empty uses the character root's name.
  std::string output_name;
  // Atlas pixels per document unit.
  double atlas_scale{1.0};
  // Transparent pixels between atlas regions and around the page edge.
  std::uint32_t padding{2};
  // GAME-013: the deformation data the export writes, and the largest drift a Corrections fit
  // aims for (document units). Saved only when not the defaults.
  GameCharacterDeformation deformation{GameCharacterDeformation::live_mesh};
  double tolerance{kGameCharacterDefaultTolerance};
  // GAME-044: the atlas options. Saved only when not the defaults (1x only, 4096-pixel pages,
  // premultiplied, no shared atlas), which reproduce the export before them byte for byte.
  std::uint8_t sizes{kGameCharacterSizeOne};
  std::uint32_t page_size{kGameCharacterDefaultPageSize};
  GameCharacterAlpha alpha{GameCharacterAlpha::premultiplied};
  // Characters naming the same Shared Atlas pack into one page set; empty: their own atlas.
  std::string shared_atlas;
  // GAME-032: the character's Skins (structure, never keyed) and Active Skin's base value, a
  // Skin id or empty for None; Active Skin is keyable (kGameCharacterActiveSkin, Step).
  std::vector<GameCharacterSkin> skins;
  Uuid active_skin;
  friend bool operator==(const GameCharacterIntent&, const GameCharacterIntent&) = default;
};

// GAME-013: "live_mesh", "corrections", "both"; empty for an unknown value.
[[nodiscard]] inline std::string_view game_character_deformation_name(GameCharacterDeformation value) noexcept {
  switch (value) {
    case GameCharacterDeformation::live_mesh: return "live_mesh";
    case GameCharacterDeformation::corrections: return "corrections";
    case GameCharacterDeformation::both: return "both";
  }
  return {};
}
[[nodiscard]] inline bool parse_game_character_deformation(std::string_view text, GameCharacterDeformation& out) noexcept {
  for (const auto value : {GameCharacterDeformation::live_mesh, GameCharacterDeformation::corrections,
                           GameCharacterDeformation::both}) {
    if (game_character_deformation_name(value) == text) {
      out = value;
      return true;
    }
  }
  return false;
}

// A file name stem: letters, digits, space, '-', '_' and '.', not starting with '.'
// or a space, at most 120 bytes. Empty is valid (the Group's name is used).
[[nodiscard]] inline bool valid_game_character_output_name(std::string_view name) noexcept {
  if (name.size() > kGameCharacterMaximumNameBytes) return false;
  if (!name.empty() && (name.front() == '.' || name.front() == ' ' || name.back() == ' ')) return false;
  for (const char c : name) {
    const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    const bool digit = c >= '0' && c <= '9';
    if (!letter && !digit && c != ' ' && c != '-' && c != '_' && c != '.') return false;
  }
  return true;
}

// GAME-044: "premultiplied", "straight"; empty for an unknown value.
[[nodiscard]] inline std::string_view game_character_alpha_name(GameCharacterAlpha value) noexcept {
  switch (value) {
    case GameCharacterAlpha::premultiplied: return "premultiplied";
    case GameCharacterAlpha::straight: return "straight";
  }
  return {};
}
[[nodiscard]] inline bool parse_game_character_alpha(std::string_view text, GameCharacterAlpha& out) noexcept {
  for (const auto value : {GameCharacterAlpha::premultiplied, GameCharacterAlpha::straight}) {
    if (game_character_alpha_name(value) == text) {
      out = value;
      return true;
    }
  }
  return false;
}
[[nodiscard]] inline bool valid_game_character_page_size(std::uint32_t size) noexcept {
  return size == 1024 || size == 2048 || size == 4096 || size == 8192;
}
// GAME-044: the multiplier of a Size bit (0.5, 1 or 2), or 0 for another value.
[[nodiscard]] inline double game_character_size_factor(std::uint8_t bit) noexcept {
  switch (bit) {
    case kGameCharacterSizeHalf: return 0.5;
    case kGameCharacterSizeOne: return 1.0;
    case kGameCharacterSizeDouble: return 2.0;
    default: return 0.0;
  }
}

// GAME-044: the main Size (its pages are the ones regions are measured on): 1x when checked,
// otherwise the largest checked Size; and the main pages' texels per document unit.
[[nodiscard]] inline double game_character_main_size(const GameCharacterIntent& value) noexcept {
  if ((value.sizes & kGameCharacterSizeOne) != 0 || value.sizes == 0) return 1.0;
  return (value.sizes & kGameCharacterSizeDouble) != 0 ? 2.0 : 0.5;
}
[[nodiscard]] inline double game_character_page_scale(const GameCharacterIntent& value) noexcept {
  return value.atlas_scale * game_character_main_size(value);
}

[[nodiscard]] inline bool valid_game_character(const GameCharacterIntent& value) noexcept {
  return valid_game_character_output_name(value.output_name) && std::isfinite(value.atlas_scale) &&
      value.atlas_scale >= kGameCharacterMinimumScale && value.atlas_scale <= kGameCharacterMaximumScale &&
      value.padding <= kGameCharacterMaximumPadding &&
      // GAME-013
      !game_character_deformation_name(value.deformation).empty() && std::isfinite(value.tolerance) &&
      value.tolerance >= kGameCharacterMinimumTolerance && value.tolerance <= kGameCharacterMaximumTolerance &&
      // GAME-044: the Shared Atlas name becomes page file names, as Output Name does.
      value.sizes != 0 && (value.sizes & ~kGameCharacterSizesAll) == 0 &&
      valid_game_character_page_size(value.page_size) && !game_character_alpha_name(value.alpha).empty() &&
      valid_game_character_output_name(value.shared_atlas) &&
      valid_game_character_skins(value.skins, value.active_skin);  // GAME-032
}

}  // namespace vecto::core
