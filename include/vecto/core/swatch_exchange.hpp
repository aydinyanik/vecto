#pragma once

// SWATCH-003 swatch exchange: Adobe Swatch Exchange (ASE) codec, swatch transfer
// between documents (paste, library use, ASE import) with collision naming, and
// user swatch libraries. A library is a native Vecto document file that holds only
// swatch intent (groups, swatches, swatch tracks and stop links), so it stores
// everything a document swatch can. Framework-free; the UI supplies directories.

#include "vecto/core/action_result.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/swatch.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

// ---- ASE ------------------------------------------------------------------
// Decodes groups, names, RGB/LAB/CMYK/Gray values and Global/Spot/Process types
// into a scratch document holding only swatches. RGB is sRGB; Lab and CMYK keep
// their authored space; Gray (no Vecto encoding) becomes neutral sRGB. Process
// swatches become Plain. nullopt with `error` on malformed input.
struct AseImport final {
  Document swatches;
  std::size_t gray_converted{};
};
[[nodiscard]] std::optional<AseImport> decode_ase(std::span<const std::uint8_t> bytes, std::string& error);
// Encodes color swatches in stored (manual) order with their groups. Lab and CMYK
// keep their model; RGB encodings are written as sRGB. Gradients are skipped;
// animated swatches export their base value; alpha is dropped (ASE has none).
struct AseExport final {
  std::vector<std::uint8_t> bytes;
  std::size_t exported{}, skipped_gradients{}, animated{}, translucent{};
  std::string error;  // Non-empty means no bytes were produced.
};
[[nodiscard]] AseExport encode_ase(const Document&);
// "Exported 12 swatches · skipped 2 gradients · …" including the spot note.
[[nodiscard]] std::string ase_export_summary(const AseExport&, std::size_t spot_count);

// ---- Transfer and collision naming ---------------------------------------
// `Brand Blue (Logo.vecto)`; a numeric counter is added only if still taken.
[[nodiscard]] std::string swatch_collision_name(const Document& target, std::string_view name,
                                                std::string_view source_label);
// Same kind, type, value, stops and animation (ids ignored).
[[nodiscard]] bool swatches_identical(const Document& a, const Uuid& first, const Document& b,
                                      const Uuid& second);
struct SwatchTransfer final {
  std::vector<std::pair<Uuid, Uuid>> mapped;  // Source id -> target id.
  std::size_t created{}, reused{}, renamed{};
  [[nodiscard]] std::optional<Uuid> target_of(const Uuid& source) const;
};
// Copies `ids` (every source swatch when empty) into `target`: groups by name,
// swatch tracks, and the color swatches gradient stops link to. A same-name
// identical swatch (or its collision-named copy) is reused; otherwise a new
// swatch is created, renamed with the source label on a name collision. A
// non-empty `library` records {library, source id} as the created swatch's origin.
[[nodiscard]] SwatchTransfer transfer_swatches(const Document& source, Document& target,
                                               std::vector<Uuid> ids, std::string_view source_label,
                                               std::string_view library = {});
[[nodiscard]] std::string swatch_transfer_summary(const SwatchTransfer&);

// ---- User libraries -------------------------------------------------------
inline constexpr std::string_view kSwatchLibraryExtension = ".vectoswatches";
// Library files in `directory`, sorted by name.
[[nodiscard]] std::vector<std::filesystem::path> swatch_library_files(const std::filesystem::path& directory);
[[nodiscard]] std::string swatch_library_name(const std::filesystem::path& file);
// A missing file reads as a new empty library.
[[nodiscard]] ActionResult read_swatch_library(const std::filesystem::path& file, Document& library);
[[nodiscard]] ActionResult write_swatch_library(const std::filesystem::path& file, const Document& library);
// One library entry: the swatch with its group, own tracks and stop links.
struct SwatchLibraryEntry final {
  Uuid id;
  std::optional<SwatchIntent> swatch;
  std::optional<SwatchGroupIntent> group;
  std::size_t index{};  // Stored position (restore hint; not part of identity).
  std::vector<AnimationTrack> tracks;
  std::vector<SwatchLink> links;
  // Other swatches' stop links to this one (restore only; not part of identity).
  std::vector<SwatchLink> incoming;
  [[nodiscard]] bool same_state(const SwatchLibraryEntry& other) const;
};
[[nodiscard]] SwatchLibraryEntry swatch_library_entry(const Document& library, const Uuid& id);
// Replaces each entry's swatch in `library` with the recorded state (absent
// swatch: removed). Present swatches are updated in place, so other swatches'
// links to them survive; recreated ones regain recorded incoming links whose
// targets are still unlinked. Returns the entries as actually restored (fresh track ids).
[[nodiscard]] std::optional<std::vector<SwatchLibraryEntry>> restore_swatch_library_entries(
    Document& library, const std::vector<SwatchLibraryEntry>& entries);
// Undo record of a library edit, owned by the originating document's history.
struct SwatchLibraryEdit final {
  std::filesystem::path file;
  std::vector<SwatchLibraryEntry> before, after;
};

}  // namespace vecto::core
