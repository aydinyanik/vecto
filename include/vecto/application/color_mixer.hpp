#pragma once
// The Paint tool's Color Mixer (docs/features/color-mixer.md): a small paint
// surface that mixes with the real pigment model, plus its grid view, pins and
// mixer-local history. Per-user tool state: never document state or history.
#include "vecto/core/color.hpp"
#include "vecto/core/paint_layer.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
class PaintBrushDabber;
class PaintLayerStroke;
}

namespace vecto::application {

// Surface pixels: twice the nominal 480 x 48 strip. Coordinates below are
// surface pixels unless named otherwise; the UI maps its widget coordinates
// onto them with one scale.
inline constexpr int kColorMixerWidth = 960, kColorMixerHeight = 96;
// The surface sits this far inside its paint tiles. Generated paint extends
// into the margin, so strokes near an edge pick up paint rather than air.
inline constexpr int kColorMixerMargin = 32;
inline constexpr std::size_t kColorMixerHistory = 32;
inline constexpr int kColorMixerMinimumRows = 2, kColorMixerMaximumRows = 4;

// A grid cell kept at its exact color through Remix, Relight and painting. The
// position is normalized (0..1), so changing Grid Rows maps it to the cell that
// contains it. A pin made by Make Swatch carries the document swatch it made.
struct ColorMixerPin final {
  double x{}, y{};
  core::Color color;
  core::Uuid swatch;
  friend bool operator==(const ColorMixerPin&, const ColorMixerPin&) = default;
};

// One palette color and its share of the mixer (Mix from Canvas, Remix).
struct ColorMixerSwatch final {
  core::Color color;
  double weight{1};
  friend bool operator==(const ColorMixerSwatch&, const ColorMixerSwatch&) = default;
};

// What generated the paint, so Remix can rerun it with a new seed.
struct ColorMixerOrigin final {
  std::string preset;                    // a built-in preset name, or empty
  std::vector<ColorMixerSwatch> colors;  // a palette (Mix from Canvas); empty with a preset
  bool cel{};                            // Cel Shading rows: Remix does not apply
  std::uint64_t seed{1};
  friend bool operator==(const ColorMixerOrigin&, const ColorMixerOrigin&) = default;
};

struct ColorMixerView final {
  bool grid{}, value{};
  // Wet: drags mix with the Wet Paint Mixer brush; off, a soft brush lays clean color.
  bool wet{true};
  int rows{3};
  double brush_radius{20};  // mixer brush, surface pixels
  friend bool operator==(const ColorMixerView&, const ColorMixerView&) = default;
};

// Whole-mixer lighting change (Relight). Temperature and Saturation are -1..1,
// Exposure is in stops, Light Strength 0..1 tints toward the light color.
struct ColorMixerRelight final {
  double temperature{}, exposure{}, saturation{}, light_strength{};
  core::Color light{255, 214, 170, 255};
};

enum class ColorMixerStroke : std::uint8_t {
  mix,    // the Wet Paint Mixer brush lays the ink and picks up the paint
  smear,  // the same brush carries and blends the paint without ink
  soft,   // a soft round brush lays unmixed ink (Wet off)
  clean,  // a firmer round brush lays unmixed ink (dabs, presets)
};

class ColorMixer final {
 public:
  ColorMixer();
  ~ColorMixer();
  ColorMixer(const ColorMixer&);
  ColorMixer& operator=(const ColorMixer&);
  ColorMixer(ColorMixer&&) noexcept;
  ColorMixer& operator=(ColorMixer&&) noexcept;

  // Paint, linear premultiplied; transparent outside the surface.
  [[nodiscard]] core::PaintPixel pixel(int x, int y) const;
  // The paint color at a surface point (sRGB, opaque), or none over bare board.
  [[nodiscard]] std::optional<core::Color> color_at(double x, double y) const;
  // Straight sRGB RGBA bytes, kColorMixerWidth x kColorMixerHeight; the value
  // view shows OKLab lightness as gray.
  void composite_rgba8(std::vector<std::uint8_t>& out, bool value_view) const;

  // A drag. begin_stroke records one history step; time is in seconds.
  void begin_stroke(ColorMixerStroke kind, core::Point at, double pressure, double time, core::Color ink,
                    double radius, std::uint64_t seed = 0);
  void stroke_to(core::Point at, double pressure, double time);
  void end_stroke();
  [[nodiscard]] bool stroking() const noexcept { return stroke_ != nullptr; }
  // A whole stroke at once (generation): one history step and one publication.
  struct Sample final {
    core::Point at;
    double pressure{1}, time{};
  };
  // `spacing` > 0 replaces the brush's dab spacing (a fraction of its diameter).
  void paint_stroke(ColorMixerStroke kind, const std::vector<Sample>& samples, core::Color ink, double radius,
                    std::uint64_t seed = 0, double spacing = 0);
  // One clean round dab of `color` (Add Current Color, dropped samples), undoable.
  void add_dab(core::Point at, core::Color color, double radius);
  // A point for Add Current Color: the least painted area, else a seeded spot.
  [[nodiscard]] core::Point open_spot() const;

  // Mixer-local history. A new change clears the redo steps.
  void checkpoint();
  bool undo();
  bool redo();
  [[nodiscard]] bool can_undo() const noexcept { return !history_.empty(); }
  [[nodiscard]] bool can_redo() const noexcept { return !future_.empty(); }
  void clear();  // removes the paint (pins stay)
  void relight(const ColorMixerRelight& relight);  // pins stay; no history step
  // Replaces the paint with pixels from `fill(x, y)` (straight sRGB colors), no history step.
  template <typename Fill> void fill_pixels(Fill&& fill);
  void set_paint(core::PaintTileMap paint);

  // Grid view: the pigment average of each cell, pins override. Columns follow
  // from square cells. Cells are cached and only changed areas are recomputed.
  [[nodiscard]] static int grid_columns(int rows) noexcept;
  // Inclusive-exclusive surface pixel span of a cell edge index.
  [[nodiscard]] static int cell_edge(int index, int count, int extent) noexcept;
  [[nodiscard]] std::optional<core::Color> cell_color(int rows, int column, int row) const;
  [[nodiscard]] const ColorMixerPin* pin_at(int rows, int column, int row) const noexcept;
  void pin(int rows, int column, int row, core::Color color, core::Uuid swatch = {});
  void unpin(int rows, int column, int row);
  [[nodiscard]] const std::vector<ColorMixerPin>& pins() const noexcept { return pins_; }
  void set_pins(std::vector<ColorMixerPin> pins);

  [[nodiscard]] const core::PaintTileMap& paint() const noexcept { return paint_; }
  // Changes whenever anything visible changes, unique across mixers; the UI keys its caches on it.
  [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }

  std::string name{"Mixer"};
  ColorMixerOrigin origin;
  ColorMixerView view;

 private:
  struct Snapshot {
    core::PaintTileMap paint;
    std::vector<ColorMixerPin> pins;
    ColorMixerOrigin origin;
  };
  struct Stroke;
  struct GridCache {
    int rows{};
    std::vector<std::optional<core::Color>> cells;
    std::array<int, 4> dirty{};  // inclusive x0, y0, x1, y1 surface pixels; x1 < x0 when clean
  };
  void restore(std::deque<Snapshot>& from, std::deque<Snapshot>& to);
  void touched(double x0, double y0, double x1, double y1);
  void touched_all();
  void start_stroke(ColorMixerStroke kind, core::Color ink, double radius, std::uint64_t seed, double spacing = 0);
  void add_sample(core::Point at, double pressure, double time);
  void run_ops();
  void publish();
  [[nodiscard]] const GridCache& grid(int rows) const;
  [[nodiscard]] int pin_index(int rows, int column, int row) const noexcept;

  core::PaintTileMap paint_;
  std::vector<ColorMixerPin> pins_;
  std::deque<Snapshot> history_, future_;
  std::unique_ptr<Stroke> stroke_;
  std::uint64_t revision_{};
  mutable GridCache grid_;
};

// Loads the mixer brush and starts baking its textures (thread-safe), so the
// first mixer stroke does not wait for the brush library.
void prepare_color_mixer();

// Built-in presets (docs/features/color-mixer.md section 6), in menu order.
[[nodiscard]] const std::vector<std::string>& color_mixer_preset_names();
// A preset's key colors (progression, then accents), e.g. as Cel Shading bases.
[[nodiscard]] std::vector<core::Color> color_mixer_preset_colors(const std::string& preset);
// Replaces the paint with a generated preset or palette (one history step;
// pins stay) and records the origin. Unknown presets leave the mixer unchanged.
bool generate_color_mixer(ColorMixer& mixer, const std::string& preset, std::uint64_t seed);
void generate_color_mixer(ColorMixer& mixer, std::vector<ColorMixerSwatch> palette, std::uint64_t seed);
// Remix: reruns the origin with a new seed; a hand-painted mixer is remixed
// from its own colors. False for Cel Shading rows and an empty mixer.
bool remix_color_mixer(ColorMixer& mixer, std::uint64_t seed);
// Up to `maximum` weighted colors (OKLab k-means), ordered by lightness.
[[nodiscard]] std::vector<ColorMixerSwatch> extract_color_mixer_palette(const std::vector<core::Color>& samples,
                                                                        std::size_t maximum = 12);
[[nodiscard]] std::vector<ColorMixerSwatch> color_mixer_palette(const ColorMixer& mixer, std::size_t maximum = 12);
// Cel Shading rows: each column a base (ordered by hue, neutrals last) with
// highlight above and shadow(s) below as flat cells; switches to grid view with at least 3 rows. One history step.
void generate_cel_shading(ColorMixer& mixer, std::vector<core::Color> bases);
[[nodiscard]] core::Color cel_highlight(core::Color base);
[[nodiscard]] core::Color cel_shadow(core::Color base, int depth = 1);

// Persistence (user settings directory). Writing and reading throw
// std::runtime_error on failure; reading validates every size before allocating.
void write_color_mixer(const ColorMixer& mixer, const std::filesystem::path& file);
[[nodiscard]] ColorMixer read_color_mixer(const std::filesystem::path& file);

template <typename Fill> void ColorMixer::fill_pixels(Fill&& fill) {
  // The whole of each tile is painted, the margin with the nearest edge pixel.
  std::vector<core::PaintPixel> surface(std::size_t(kColorMixerWidth) * kColorMixerHeight);
  for (int y = 0; y < kColorMixerHeight; ++y)
    for (int x = 0; x < kColorMixerWidth; ++x) {
      const auto c = core::color_in_space(fill(x, y), core::ColorSpace::linear_srgb);
      const auto a = static_cast<float>(std::clamp(c.alpha, 0.0, 1.0));
      surface[std::size_t(y) * kColorMixerWidth + std::size_t(x)] = {
          static_cast<float>(std::max(c.red, 0.0)) * a, static_cast<float>(std::max(c.green, 0.0)) * a,
          static_cast<float>(std::max(c.blue, 0.0)) * a, a};
    }
  core::PaintTileMap tiles;
  constexpr int M = kColorMixerMargin;
  for (int tx = 0; tx * core::kPaintTileSize < kColorMixerWidth + 2 * M; ++tx)
    for (int ty = 0; ty * core::kPaintTileSize < kColorMixerHeight + 2 * M; ++ty) {
      auto tile = std::make_shared<core::PaintTile>(core::PaintPixelFormat::rgba16f);
      for (int y = 0; y < core::kPaintTileSize; ++y) {
        const int sy = std::clamp(ty * core::kPaintTileSize + y - M, 0, kColorMixerHeight - 1);
        for (int x = 0; x < core::kPaintTileSize; ++x) {
          const int sx = std::clamp(tx * core::kPaintTileSize + x - M, 0, kColorMixerWidth - 1);
          tile->set_pixel(std::size_t(y) * core::kPaintTileSize + std::size_t(x),
                          surface[std::size_t(sy) * kColorMixerWidth + std::size_t(sx)]);
        }
      }
      tiles[{tx, ty}] = std::move(tile);
    }
  set_paint(std::move(tiles));
}

}  // namespace vecto::application
