#pragma once

#include "vecto/core/color.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/lens_flare.hpp"
#include "vecto/core/population_members.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace vecto::core {
// Disposable, fully resolved Lens Flare draw data: sampled animation, Fields and
// Look macros are already applied. Coordinates and lengths are artboard units;
// `artboard_to_owner` maps them into the FX raster's owner-local frame and
// `artboard_to_world` onto the canvas (the board's transform; identity in export).
// LF-2a appends Ring (Ring and Hoop), Star (Starburst, Glint, Sparkle, Shimmer) and
// Caustic; Multi-Streak becomes Streak instances and Iris one Ghost. LF-5 appends
// Texture (a Textured element), drawn in its own pass after the procedural instances.
// LF-7 appends Fan (a Chroma Fan's spectral wedge).
enum class LensFlareInstanceKind : std::uint8_t { disc, glow, streak, ghost, dirt, ring, star, caustic, texture, fan, moon, image_ghost };
struct ImagePixels;

struct LensFlareInstance final {
  LensFlareInstanceKind kind{LensFlareInstanceKind::glow};
  Point center{};
  double radius{};     // disc/glow core radius, streak half length, ghost radius
  double extent{};     // glow halo radius, streak half thickness
  double halo{};       // glow halo strength relative to the core
  double shape{};      // glow falloff exponent, streak taper, ghost roundness
  double aspect{1.0};  // horizontal stretch (anamorphic)
  double angle{};      // streak direction or polygon rotation, in radians
  double edge{}, fill{}, softness{}; // ghost ring and body
  double chroma{};     // ghost: lateral R/B offset along the axis, relative to the radius
  std::int32_t blades{};
  Color color{255, 255, 255, 255}; // authored tint (sRGB-encoded intent); ghost: inner side
  double energy{};     // linear radiance multiplier
  // Ghost optics. `axis` is the unit direction from the Lens Center through the
  // ghost; the lens rim circle sits `clip` radii towards the centre, so off-axis
  // ghosts lose their outer side (cat's eye). `far_color` is the coating colour on
  // the outer side, `side` the brightness falloff towards it, `core` the hot core
  // of small ghosts, `wobble`/`phase` the low-frequency edge distortion.
  Point axis{1, 0};
  double clip{}, clip_softness{}, side{}, core{}, wobble{}, phase{};
  Color far_color{255, 255, 255, 255};
  double dirt{};       // glow/ghost: Dirt Influence on the fill and haze
  double reveal{}, contrast{}; // dirt: energy -> visibility gain and mask contrast
  double spread{}, veil{};     // dirt: scattering reach and veiling glare (chroma: fringe)
  double highlights{}, sharpness{}, reach{}; // dirt: glints of line-like marks across the light
  Uuid element{};      // source element (empty for the light's own disc)
  // Occlusion: brightness x V^occlusion_response (V = the light's visible fraction);
  // a glow or the light's disc also moves towards the visible part of the disc.
  double occlusion_response{};
  // LF-2a kinds. Ring: radius/extent = ring radius and width, `axis` points from the
  // ring's centre towards the light, `arc` keeps only Arc Start..Arc End (radians,
  // around that direction). Star: radius = ray length, extent = ray width, halo =
  // core radius, shape = taper, angle = rotation, `rays` fine rays whose lengths vary
  // by `jitter` from `seed` and move with `phase`, `spikes` principal spikes of
  // `spike_gain`. Caustic: radius, extent = line width, shape = depth, `rays` = folds.
  std::int32_t rays{}, spikes{};
  double spike_gain{}, jitter{}, seed{};
  bool arc{};
  double arc_start{}, arc_end{};
  // LF-2c. Ring: `side` is the Side Falloff towards the unit direction `side_axis`
  // (the side away from the light). Star: `motion` is the fine rays' Ray Motion
  // offset (zero keeps the static rays).
  Point side_axis{1, 0};
  Point motion{};
  // Population lights (LF-4a): the index of the light in EvaluatedLensFlare::lights
  // that produced the instance (0 for a single light).
  std::uint32_t light{};
  // How far the instance moves when its light moves (Bright Spots, LF-4b): 1 for
  // elements at the light, the axis position d for ghosts, rings and caustics
  // (P = C + d (S - C)), after the group's Stretch.
  double follow{1};
  // Texture (LF-5): `texture` is the built-in optical texture, unless the flare's
  // `images` holds an image for `element`; radius = half height, aspect = width over
  // height, angle = rotation, chroma = Chromatic Spread.
  std::int32_t texture{};
  // LF-7 (lens_flare.hpp; every default is neutral, so an instance without them draws
  // exactly as before). Lengths are artboard units, angles radians.
  // Rays (Streak, Star), Glow and Fan: Inner Radius / Softness fade the element in
  // from its centre; `ramp` holds the element's colour ramp at 0, 0.5 and 1 along it
  // (empty: none); Rainbow mixes the spectrum along it (signed: the order); the cone
  // keeps directions within `cone_spread` / 2 of `cone_direction` (2 pi: all), its edge
  // fading over `cone_softness`; Ray Softness widens the rays' cross-section.
  double inner{}, inner_softness{}, rainbow{}, ray_softness{};
  std::vector<Color> ramp;
  double cone_direction{}, cone_spread{6.283185307179586}, cone_softness{};
  // Star: each fine ray's width spread (1: the earlier 0.6 .. 2 spread) and the long /
  // short tiers of Complexity.
  double thickness_jitter{1.}, complexity{};
  // Streak: Asymmetry (the side `angle` points to grows), Chromatic
  // Split (red and blue copies across) and the soft glow's width over the thickness.
  double asymmetry{}, split{}, glow_width{3.};
  // Streak break-up (lens_flare.hpp): the amount after Opens with Size, a piece's length
  // and sideways reach after Size, and how much the pieces hold to the lens, as pieces per
  // artboard unit of the light's position. `seed` picks the pattern and `dirt` the Lens
  // Surface's hold on its brightness. `break_edge` is Piece Edge.
  double break_up{}, break_size{1.}, break_spread{}, break_slide{}, break_edge{};
  // Chroma Fan: how much the shared air noise breaks up its light, the noise's size in
  // artboard units, and how far the noise has drifted sideways by now (artboard units).
  double fog{}, fog_size{1.}, fog_shift{};
  // Moon: the share of its disc that is lit; `seed` picks its surface, `angle` turns it.
  double moon_phase{};
  // Ring and Hoop streaks (lens_flare.hpp): `seed` picks them, the length is after Size.
  double streaks{}, streak_length{}, streak_rainbow{}, streak_thickness{1.};
  // Streak Motion: how fully the streaks respond, and the light's move that drives them.
  double streak_response{};
  Point streak_phase{};
  std::int32_t streak_count{};
  // Ring (Hoop): the feather of the arc's ends (the earlier value is the Softness).
  double arc_softness{};
  // Ghost: the body from the centre (-1, bright centre) to the edge (1); 0.45 is the
  // earlier profile. Texture: `masked` keeps it inside its ghost's aperture shape
  // (`blades`, roundness `shape`, `softness`), drawn instead of the ghost's fill.
  double fill_gradient{.45};
  // Ghost: Lens Sweep, the shape's reach along circles around the Lens Center (1: unchanged,
  // below 1: squashed), and how far out those circles run through the ghost's centre.
  double lens_sweep{1}, lens_distance{};
  // Which of its element's ghosts or orbs this is, whether or not the others were drawn, so its
  // Shimmer keeps its own rhythm when another one leaves the frame (-1: its place in the list).
  std::int32_t shimmer_index{-1};
  bool masked{};
  // Image Ghost: one reflection of the frame's highlights. radius = aperture radius,
  // `center` = where its mapping pivots (the Lens Center, decentered); `magnification`
  // scales the frame around it, `tilt` turns it (radians), `anisotropy` squashes it across, `curvature` bends it towards the
  // rim, `chroma`/`chroma_growth` disperse it. veil is drawn once, on the element's first.
  double magnification{}, tilt{}, anisotropy{1}, curvature{}, chroma_growth{};
  double threshold{}, knee{}, recovery{}, source_color{1}, flare_lights{}, source_mask{};
  friend bool operator==(const LensFlareInstance&, const LensFlareInstance&) = default;
};

// How much further than its round size a ghost can reach under Lens Sweep: its sweep, plus
// the circles widening outwards, whose centre sits at least 2.5 radii from the ghost.
inline double lens_flare_ghost_shape_reach(const LensFlareInstance& ghost) noexcept {
  return ghost.lens_distance > 0 ? (ghost.lens_sweep > 1 ? ghost.lens_sweep : 1.) * 1.8 : 1.;
}

// Whether the instance uses an LF-7 value that the earlier shaders cannot draw (the
// renderer then uses its LF-7 variant for the instance's batch).
[[nodiscard]] bool lens_flare_instance_featured(const LensFlareInstance&) noexcept;

// A Textured element's document image (LF-5), resolved by the evaluator.
struct LensFlareElementImage final {
  Uuid element;
  std::shared_ptr<const ImagePixels> image;
  friend bool operator==(const LensFlareElementImage&, const LensFlareElementImage&) = default;
};

// The flare's lens-surface mask: generator values after animation and Per Light
// Fields, or a document image. `used` is false when no element reads it.
struct LensFlareDirtMask final {
  bool used{};
  LensFlareDirtSource source{LensFlareDirtSource::generated};
  double dust{}, smudges{}, fingerprints{}, scratches{}, density{}, scale{1.0};
  std::int32_t seed{};
  LensFlareSurface surface{LensFlareSurface::dusty}; // Library source (LF-5)
  std::int32_t surface_seed{1};
  double surface_scale{1.};
  std::shared_ptr<const ImagePixels> image; // Image source when it is a plain still image
  bool live_source{};                       // Image source captured live every frame instead
  friend bool operator==(const LensFlareDirtMask&, const LensFlareDirtMask&) = default;
};

// Occlusion over the light's disc: kLensFlareOcclusionSamples points of a fixed
// area-uniform pattern (lens_flare_occlusion_sample, in disc radii) at `radius`
// artboard units around the light. `fields` holds each point's Field occluder
// coverage (0 open .. 1 blocked); the renderer adds the Mask-object occluders'
// coverage on the GPU and reduces both to the visibility V and the visible
// centroid. Inactive when no Field occluder reaches the disc.
inline constexpr std::size_t kLensFlareOcclusionSamples = 32;
struct LensFlareOcclusion final {
  bool fields{};
  double radius{};
  std::array<float, kLensFlareOcclusionSamples> coverage{};
  friend bool operator==(const LensFlareOcclusion&, const LensFlareOcclusion&) = default;
};
// Sample `index` of the pattern as an offset inside the unit disc.
[[nodiscard]] Point lens_flare_occlusion_sample(std::size_t index) noexcept;
// The radius visibility is measured over: the light's disc, at least one unit.
[[nodiscard]] double lens_flare_occlusion_radius(double source_size, double size) noexcept;

// One population light (LF-4a): a published member of the Light Object. `identity`
// is the member's stable upstream identity (hashed), never its index; `color` is
// Light Color or the member's colour; `full` is false for a light that Fast quality
// renders as its disc and Glow elements only. `occlusion` holds this light's Field
// occluder coverage over its own disc. `brightness` is what ranks the lights (the same
// ranking with or without Normalize); the canvas guide starts on the brightest.
struct LensFlareLight final {
  Point position{};
  Color color{255, 255, 255, 255};
  std::uint64_t identity{};
  double brightness{};
  bool full{true};
  LensFlareOcclusion occlusion;
  friend bool operator==(const LensFlareLight&, const LensFlareLight&) = default;
};

// Bright Spots (LF-4b): the fixed analysis cells over the frame (artboard units). Each
// cell is one candidate light with the cell's identity; the GPU finds the brightest
// spot whose centre lies in the cell, so a spot keeps its light while it moves inside
// the cell and hands over to the neighbour across the edge (cross-faded over the
// Stability margin). Cells are at least Min Spacing and 1/16 of the long edge, at most
// kLensFlareSpotMaxCells; the analysis image has 16 to 32 texels per cell. Every cell is
// drawn as a candidate (the GPU skips it without a spot), so the cell count bounds the
// cost: 144 cells on a 16:9 frame at the smallest cell.
inline constexpr std::size_t kLensFlareSpotMaxCells = 256;
inline constexpr double kLensFlareSpotMaxColumns = 16;
struct LensFlareSpotGrid final {
  Rect frame{};
  double cell{};          // cell side, artboard units
  double texel{};         // analysis texel side, artboard units
  std::int32_t columns{}, rows{};
  std::int32_t texels_x{}, texels_y{};
  friend bool operator==(const LensFlareSpotGrid&, const LensFlareSpotGrid&) = default;
};
[[nodiscard]] LensFlareSpotGrid lens_flare_spot_grid(Rect frame, double min_spacing) noexcept;
// The candidate cell's centre and its stable identity.
[[nodiscard]] Point lens_flare_spot_cell_center(const LensFlareSpotGrid&, std::int32_t column, std::int32_t row) noexcept;
[[nodiscard]] std::uint64_t lens_flare_spot_identity(const LensFlareSpotGrid&, std::int32_t column, std::int32_t row) noexcept;
// How far a light may move from its cell centre (half a cell plus the Stability margin).
[[nodiscard]] double lens_flare_spot_reach(const LensFlareSpotGrid&, double stability) noexcept;
// The largest Size by Area factor a spot can reach (instances are bounded by it).
[[nodiscard]] double lens_flare_spot_max_scale(double size_by_area) noexcept;

// The Bright Spots draw data: the grid (lights[i] is cell i in row order, laid out at
// the cell centre), the frame's report key (effect, frame and detection values, so a
// report names the render it came from) and the Field occluders' coverage over the
// frame as a `field_columns` x `field_rows` map (empty without Field occluders): the
// lights' positions are found on the GPU, so their visibility samples this map there.
struct LensFlareSpots final {
  LensFlareSpotGrid grid;
  std::uint64_t key{};
  std::vector<float> fields;
  std::int32_t field_columns{}, field_rows{};
  friend bool operator==(const LensFlareSpots&, const LensFlareSpots&) = default;
};

struct EvaluatedLensFlare final {
  Rect frame{};                 // the owning artboard, artboard units
  Rect owner_frame{};           // the same frame in owner-local units (FX bounds)
  AffineTransform artboard_to_owner{};
  AffineTransform artboard_to_world{};
  Point light{}, center{};      // resolved light and lens centre, artboard units
  double fog_phase{};           // how far the air's Fog noise has evolved by now
  std::vector<LensFlareInstance> instances;
  LensFlareDirtMask dirt;
  LensFlareOcclusion occlusion;
  // Population lights (LF-4a), in member order; empty for a single light, which
  // keeps `light`, `occlusion` and the single-light draw path.
  std::vector<LensFlareLight> lights;
  PopulationKind population{PopulationKind::none}; // what published the lights
  std::optional<LensFlareSpots> spots;              // Bright Spots mode (LF-4b)
  std::vector<LensFlareElementImage> images;        // Textured elements' images (LF-5)
  friend bool operator==(const EvaluatedLensFlare&, const EvaluatedLensFlare&) = default;
};
// Whether any instance reacts to occlusion (a response above zero).
[[nodiscard]] bool lens_flare_reacts_to_occlusion(const EvaluatedLensFlare&) noexcept;
// The light and Look values one flare uses after animation and Per Light Fields.
// `seconds` is absolute artboard time (Flicker is already in `strength`; Shimmer,
// Sparkle and Shimmer rays read it); the aperture is the FX's shared Aperture.
struct LensFlareLightValues final {
  double strength{}, source_size{}, intensity{}, size{}, anamorphic{}, ghosts{}, chromatic{};
  double seconds{};
  double lens_dirt{1};  // the Lens Dirt macro (LF-5)
  double aperture_blades{}, aperture_roundness{}, aperture_rotation{};
};
[[nodiscard]] LensFlareLightValues lens_flare_light_values(const LensFlareSettings&, double seconds = 0) noexcept;
// The mask values of the settings (no Fields); `used` when an enabled element reads it.
[[nodiscard]] LensFlareDirtMask lens_flare_dirt_mask(const LensFlareSettings&);
// The light's own disc and one element's instances around `flare.light`/`flare.center`
// inside `flare.frame`; ghosts entirely outside the frame are skipped.
// `moon_is_light` (lens_flare_moon_is_light): a Moon at the light stands in for the disc.
void append_lens_flare_disc(EvaluatedLensFlare&, const LensFlareLightValues&, bool moon_is_light);
[[nodiscard]] bool lens_flare_moon_is_light(const std::vector<LensFlareElement>& elements) noexcept;
// No light disc: a Moon stands in for it, or the flare only reflects the image and has no light of its own.
[[nodiscard]] bool lens_flare_hides_disc(const std::vector<LensFlareElement>& elements) noexcept;
void append_lens_flare_element(EvaluatedLensFlare&, const LensFlareElement& resolved, const LensFlareLightValues&);
// One element through its group (LF-2b): a muted group skips it; otherwise the
// group's Strength, Tint, Stretch and Offset act on the instances it produced.
// An ungrouped element is exactly append_lens_flare_element.
void append_lens_flare_member(EvaluatedLensFlare&, const LensFlareSettings&, const LensFlareElement& resolved,
                              const LensFlareLightValues&);
// The group's values on instances [first, end): brightness x Strength, colours x Tint,
// distance from the light x Stretch, then moved by Offset (artboard units).
void apply_lens_flare_group(EvaluatedLensFlare&, std::size_t first, const LensFlareGroup&) noexcept;
// A member of a population Light Object (LF-4a).
using LensFlareMember = PopulationMember;
// One flare per member into `flare` (whose frame and center are set): at most Max
// Lights (the brightest, ties in member order), each member's colour / opacity / scale
// by the Use Member toggles, Center Falloff and the per-light variation seeded by
// identity; Fast marks all but the kLensFlareFastFullLights brightest lights as
// glow-only. Lens Dirt elements are laid out once, for the whole population.
void layout_lens_flare_population(EvaluatedLensFlare&, const LensFlareSettings&, std::span<const LensFlareMember>,
                                  double seconds);
// Bright Spots (LF-4b): every analysis cell as one light at its centre (Offset added),
// with the population's per-light variation and Center Falloff but no ranking: the GPU
// detects which cells hold a spot, Max Lights and Fast. Sets `flare.spots`.
void layout_lens_flare_spots(EvaluatedLensFlare&, const LensFlareSettings&, double seconds);
// The per-light variation in -1..1 for a member identity, seed and channel.
[[nodiscard]] double lens_flare_light_jitter(std::uint64_t identity, double seed, std::uint32_t channel) noexcept;

// A whole flare without Fields (thumbnails, previews): the light at `light`, the
// Lens Center at the frame centre plus the settings' offsets, at `seconds`.
[[nodiscard]] EvaluatedLensFlare layout_lens_flare(const LensFlareSettings&, Point light, Rect frame,
                                                   double seconds = 0);
} // namespace vecto::core
