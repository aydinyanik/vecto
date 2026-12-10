#pragma once

// SWATCH-001 document swatches: named colors owned by the document, and links
// from typed color animation addresses to global swatches. A link is reference
// intent: the owner's own base value is never overwritten by the swatch value.
// Links resolve where sampled animation values are applied (evaluation copies).

#include "vecto/core/animation.hpp"
#include "vecto/core/material.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

class Document;
// SWATCH-003 exchange types (swatch_exchange.hpp).
struct SwatchLibraryEdit;
struct SwatchTransfer;

enum class SwatchType : std::uint8_t { global, plain, spot };
// Color swatches store a Color; SWATCH-002 gradient swatches store stops only.
enum class SwatchKind : std::uint8_t { color, gradient };
enum class SwatchSort : std::uint8_t { manual, hue, luma, hue_then_luma };
// Automatic: Global/Spot link and Plain copies. Copy is Alt; Link is Ctrl+Alt.
enum class SwatchApplyMode : std::uint8_t { automatic, copy, link };

// Typed animation address of a swatch's own color (owner = swatch id).
inline constexpr std::string_view kSwatchColorProperty = "swatch.color";
// SWATCH-002 gradient swatch stops: `swatch.stop.<stop>.color|offset` (owner =
// swatch id). A stop color may link to a global color swatch through `links`.
inline constexpr std::string_view kSwatchStopPrefix = "swatch.stop.";
// Evaluation-only link samples use this synthetic track-id prefix.
inline constexpr std::string_view kSwatchLinkTrackPrefix = "swatch-link:";
inline constexpr std::size_t kRecentColorLimit = 16;

// SWATCH-003: the user library entry a document swatch was copied from. Used only
// by the manual Update from Library / Save to Library actions; never synced.
struct SwatchLibrarySource final {
  std::string library;  // Library name (file stem in the user library directory).
  Uuid swatch;          // Library swatch id.
  friend bool operator==(const SwatchLibrarySource&, const SwatchLibrarySource&) = default;
};

struct SwatchIntent final {
  Uuid id;
  std::string name{"Swatch"};
  SwatchType type{SwatchType::global};
  SwatchKind kind{SwatchKind::color};
  Uuid group;  // Empty: ungrouped. Manual order is the vector order.
  // Authored value in its own encoding: document RGB, Lab or CMYK (ASE Gray imports as sRGB).
  // Gradient swatches keep the first stop color here for sorting and search only.
  Color color;
  // Gradient kind only: stops (id, position, color), sorted by position. Type,
  // angle, center, mapping and spread stay per-field intent on each owner.
  std::vector<GradientStop> stops{};
  std::optional<SwatchLibrarySource> source{};
  friend bool operator==(const SwatchIntent&, const SwatchIntent&) = default;
};

struct SwatchGroupIntent final {
  Uuid id;
  std::string name{"Group"};
  bool collapsed{};
  friend bool operator==(const SwatchGroupIntent&, const SwatchGroupIntent&) = default;
};

// A linked color field. `target` uses the canonical color animation address;
// `resolved` is the last resolved swatch base value (Make Unique/deletion only).
struct SwatchLink final {
  AnimationPropertyAddress target;
  Uuid swatch;
  Color resolved;
  friend bool operator==(const SwatchLink&, const SwatchLink&) = default;
};

// A gradient field linked to a gradient swatch. `target.property` is
// gradient_field_property(entry, path); `resolved` holds the last resolved stops
// (Make Unique/deletion only). The owner's own stops are never overwritten.
struct GradientSwatchLink final {
  AnimationPropertyAddress target;
  Uuid swatch;
  std::vector<GradientStop> resolved;
  friend bool operator==(const GradientSwatchLink&, const GradientSwatchLink&) = default;
};

struct DocumentSwatches final {
  std::vector<SwatchGroupIntent> groups;  // Stored group order.
  std::vector<SwatchIntent> swatches;     // Stored (manual/ASE) order.
  std::vector<SwatchLink> links;
  std::vector<GradientSwatchLink> gradient_links;
  std::vector<Color> recent;              // Most recent first, unique, <= 16.
  friend bool operator==(const DocumentSwatches&, const DocumentSwatches&) = default;
};

[[nodiscard]] std::string_view swatch_type_name(SwatchType) noexcept;
[[nodiscard]] std::optional<SwatchType> parse_swatch_type(std::string_view) noexcept;
[[nodiscard]] std::string_view swatch_kind_name(SwatchKind) noexcept;
[[nodiscard]] std::optional<SwatchKind> parse_swatch_kind(std::string_view) noexcept;
[[nodiscard]] bool valid_swatches(const Document&) noexcept;

// Canonical color address (first Fill/Stroke aliases resolve to entry IDs).
[[nodiscard]] AnimationPropertyAddress canonical_color_address(
    const Document&, const AnimationPropertyAddress&);
// Link of a color address, or of the color owning a `.component.*` address.
[[nodiscard]] const SwatchLink* swatch_link(const Document&, const AnimationPropertyAddress&);
// Live uses: links whose target still resolves to a color field.
[[nodiscard]] std::vector<AnimationPropertyAddress> swatch_uses(const Document&, const Uuid& swatch);
[[nodiscard]] std::size_t swatch_use_count(const Document&, const Uuid& swatch);
// Live use counts of several swatches in one pass over the links, aligned with `swatches`.
[[nodiscard]] std::vector<std::size_t> swatch_use_counts(const Document&, const std::vector<Uuid>& swatches);
// Hierarchy objects using a swatch (style definitions expand to their owners).
[[nodiscard]] std::vector<Uuid> swatch_using_objects(const Document&, const Uuid& swatch);
// Whether a color address can be linked now: a color field that is editable,
// not already animated (whole or per component), and not itself a swatch.
[[nodiscard]] bool swatch_linkable(const Document&, const AnimationPropertyAddress&);
// Authored solid color fields considered by Document Colors and Convert to Global.
[[nodiscard]] std::vector<AnimationPropertyAddress> document_color_addresses(const Document&);
// Derived Document Colors: distinct unlinked solid colors, first-use order.
[[nodiscard]] std::vector<Color> document_colors(const Document&);
// Sampled swatch color at a frame (base value, whole-color track, components).
[[nodiscard]] std::optional<Color> sampled_swatch_color(const Document&, const Uuid& swatch, double frame);
// Resolved value shown by a linked field (swatch base value), if linked.
[[nodiscard]] std::optional<Color> linked_color_value(const Document&, const AnimationPropertyAddress&);
// Swatch ids in the requested view order; Manual is the stored order.
[[nodiscard]] std::vector<Uuid> sorted_swatch_ids(const Document&, SwatchSort);

// SWATCH-002 gradient swatches.
[[nodiscard]] std::string swatch_stop_property(const Uuid& stop, std::string_view field);
// Gradient field address of an appearance entry: `appearance.entry.<id>.gradient`
// (Fill material stops) or `.path_gradient` (Stroke Path Length stops).
[[nodiscard]] std::string gradient_field_property(const Uuid& entry, bool path = false);
struct GradientFieldRef final { Uuid entry; bool path{}; };
// Parses a gradient field property, or a stop property of one (`.stop.<id>.*`).
[[nodiscard]] std::optional<GradientFieldRef> parse_gradient_field_property(std::string_view);
// Current stops of a live gradient field (null when the field is not a gradient).
[[nodiscard]] const std::vector<GradientStop>* gradient_field_stops(const Document&, const AnimationPropertyAddress&);
[[nodiscard]] std::vector<GradientStop>* mutable_gradient_field_stops(Document&, const AnimationPropertyAddress&);
// Gradient link of a gradient field, or of a stop address inside a linked field.
[[nodiscard]] const GradientSwatchLink* gradient_swatch_link(const Document&, const AnimationPropertyAddress&);
// Whether a linked use currently shows its swatch. A color link on a Fill in a
// gradient mode (or a Stroke with an enabled along-path gradient), and a gradient
// link on a Solid Fill (or a disabled along-path gradient), are kept but inactive
// until the entry switches back. Non-appearance color fields are always active.
[[nodiscard]] bool swatch_use_active(const Document&, const AnimationPropertyAddress& use);
struct InactiveSwatchLink final {
  AnimationPropertyAddress target;
  Uuid swatch;
  bool gradient{};  // A gradient link (else a color link).
  friend bool operator==(const InactiveSwatchLink&, const InactiveSwatchLink&) = default;
};
// The field currently painting a Fill/Stroke color address: its gradient field
// when the entry is in a gradient mode (or has an enabled along-path gradient),
// else the address itself.
[[nodiscard]] AnimationPropertyAddress visible_paint_address(const Document&, const AnimationPropertyAddress&);
// Kept links whose appearance entry exists but currently does not show them.
[[nodiscard]] std::vector<InactiveSwatchLink> inactive_swatch_links(const Document&);
// Swatch a field follows: a color link, or the gradient link of a gradient field.
[[nodiscard]] std::optional<Uuid> linked_swatch_id(const Document&, const AnimationPropertyAddress&);
// An owner stop address inside a gradient-linked field, rewritten to the swatch's
// own stop address (`swatch.stop.<stop>.<field>`): linked stop edits edit the swatch.
[[nodiscard]] std::optional<AnimationPropertyAddress> linked_gradient_stop_address(
    const Document&, const AnimationPropertyAddress&);
// A field linked to a color swatch animates through it: the swatch's color, or the same
// OKLCH component of it (`swatch.color.component.<name>`). nullopt for any other address.
[[nodiscard]] std::optional<AnimationPropertyAddress> swatch_animation_address(
    const Document&, const AnimationPropertyAddress&);
// A color field's own tracks: its whole-color track and its component tracks.
[[nodiscard]] std::vector<AnimationTrack> color_field_tracks(const Document&, const AnimationPropertyAddress&);
// Ctrl+Alt sampling source: linked to a Global/Spot swatch, or a color that can link
// once its own tracks (color_field_tracks) move onto a new swatch.
[[nodiscard]] bool swatch_link_source_eligible(const Document&, const AnimationPropertyAddress&);
// Any link (color or gradient) that makes this field follow a swatch: keys are refused.
[[nodiscard]] bool swatch_linked_field(const Document&, const AnimationPropertyAddress&);
// Gradient field a swatch apply reaches from a color or gradient field address:
// Fill colors map to their material gradient (a solid Fill converts to linear on
// apply), Stroke colors to an existing Path Length gradient.
[[nodiscard]] std::optional<AnimationPropertyAddress> gradient_apply_field(
    const Document&, const AnimationPropertyAddress&);
// Whether a gradient field can be linked now (live, editable, no stop tracks).
[[nodiscard]] bool gradient_swatch_linkable(const Document&, const AnimationPropertyAddress&);
// Resolved gradient swatch stops at a frame: stop tracks, linked stop colors
// (current-frame color swatch values) and position order. NaN: base values.
[[nodiscard]] std::optional<std::vector<GradientStop>> sampled_gradient_swatch_stops(
    const Document&, const Uuid& swatch, double frame);
// Resolved stops shown by a linked gradient field at `frame`, if linked.
[[nodiscard]] std::optional<std::vector<GradientStop>> linked_gradient_value(
    const Document&, const AnimationPropertyAddress&, double frame);

// Evaluation-only link samples for `frame`, filtered by owner scope.
void append_swatch_link_samples(const Document&, double frame, std::vector<AnimationSample>&,
                                const std::function<bool(const Uuid&)>& include_owner = {});
[[nodiscard]] bool swatch_link_sample(const AnimationSample&) noexcept;
// Writes one gradient link sample into an evaluation copy; false for other samples.
bool apply_gradient_swatch_link_sample(Document& evaluation_copy, const AnimationSample&);
// Static (non-frame) evaluation: true when links have not been resolved into
// this copy by apply_animation_samples/resolve_swatch_links.
[[nodiscard]] bool has_unresolved_swatch_links(const Document&) noexcept;
void resolve_swatch_links(Document& evaluation_copy);

}  // namespace vecto::core
