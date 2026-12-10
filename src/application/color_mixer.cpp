#include "vecto/application/color_mixer.hpp"

#include "../raster/paint_pigment.hpp"
#include "vecto/core/brush_library.hpp"
#include "vecto/core/color_animation.hpp"
#include "vecto/core/paint_brush_dabs.hpp"
#include "vecto/core/paint_layer_stroke.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numbers>

namespace vecto::application {
namespace {
using core::PaintPixel;
using core::PaintTile;
using core::PaintTileMap;
constexpr int kTile = core::kPaintTileSize;
constexpr int M = kColorMixerMargin;
// Paint thinner than this is bare board for picking.
constexpr float kPickAlpha = .02F;
// A grid cell needs this much coverage to show a color.
constexpr float kCellAlpha = .25F;

// Revisions are unique across all mixers, so a copy that is changed again
// (Relight previews start from the same original each time) never repeats one.
std::uint64_t next_revision() noexcept {
  static std::atomic<std::uint64_t> counter{0};
  return ++counter;
}

int floor_div(int value) noexcept { return value >= 0 ? value / kTile : -((-value + kTile - 1) / kTile); }

PaintPixel read(const PaintTileMap& tiles, int x, int y) {
  const int tx = floor_div(x), ty = floor_div(y);
  const auto found = tiles.find({tx, ty});
  if (found == tiles.end() || !found->second) return {};
  return found->second->pixel(std::size_t(y - ty * kTile) * kTile + std::size_t(x - tx * kTile));
}

std::optional<core::Color> straight_color(const PaintPixel& p, float minimum_alpha) {
  if (p[3] < minimum_alpha) return std::nullopt;
  const core::Color linear{p[0] / p[3], p[1] / p[3], p[2] / p[3], 1.0, core::ColorSpace::linear_srgb};
  return core::color_in_space(linear, core::ColorSpace::srgb);
}

// The Wet Paint Mixer brush preset, or none (the round brush) if it is missing.
const std::optional<core::AppearanceEntry>& mixer_brush() {
  static const std::optional<core::AppearanceEntry> brush = [] {
    std::optional<core::AppearanceEntry> found;
    for (auto& preset : core::builtin_brush_presets())
      if (preset.name == "Wet Paint Mixer") found = std::move(preset.stroke);
    if (found) core::prepare_paint_brush(*found);
    return found;
  }();
  return brush;
}

// OKLab lightness of a straight linear color, as linear gray.
float lightness_gray(float r, float g, float b) noexcept {
  const double l = std::cbrt(.4122214708 * r + .5363325363 * g + .0514459929 * b);
  const double m = std::cbrt(.2119034982 * r + .6806995451 * g + .1073969566 * b);
  const double s = std::cbrt(.0883024619 * r + .2817188376 * g + .6299787005 * b);
  const double lightness = .2104542553 * l + .7936177850 * m - .0040720468 * s;
  return static_cast<float>(lightness * lightness * lightness);
}

template <typename Transform> PaintTileMap map_pixels(const PaintTileMap& tiles, Transform&& transform) {
  PaintTileMap result;
  for (const auto& [key, tile] : tiles) {
    if (!tile) continue;
    auto next = std::make_shared<PaintTile>(core::PaintPixelFormat::rgba16f);
    for (std::size_t i = 0; i < core::kPaintTilePixels; ++i)
      if (const auto p = tile->pixel(i); p[3] > 0) next->set_pixel(i, transform(p));
    result[key] = std::move(next);
  }
  return result;
}
}  // namespace

void prepare_color_mixer() { (void)mixer_brush(); }

struct ColorMixer::Stroke {
  std::unique_ptr<core::PaintBrushDabber> dabber;
  std::unique_ptr<core::PaintLayerStroke> paint;
  std::vector<core::PaintStrokeOp> ops;
};

ColorMixer::ColorMixer() : revision_(next_revision()) {
  grid_.dirty = {0, 0, kColorMixerWidth - 1, kColorMixerHeight - 1};
}
ColorMixer::~ColorMixer() = default;
ColorMixer::ColorMixer(const ColorMixer& other)
    : name(other.name), origin(other.origin), view(other.view), paint_(other.paint_),
      pins_(other.pins_), history_(other.history_), future_(other.future_), revision_(other.revision_),
      grid_(other.grid_) {}
ColorMixer& ColorMixer::operator=(const ColorMixer& other) {
  if (this != &other) {
    auto copy = other;
    *this = std::move(copy);
  }
  return *this;
}
ColorMixer::ColorMixer(ColorMixer&&) noexcept = default;
ColorMixer& ColorMixer::operator=(ColorMixer&&) noexcept = default;

PaintPixel ColorMixer::pixel(int x, int y) const {
  if (x < 0 || y < 0 || x >= kColorMixerWidth || y >= kColorMixerHeight) return {};
  return read(paint_, x + M, y + M);
}

std::optional<core::Color> ColorMixer::color_at(double x, double y) const {
  return straight_color(pixel(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y))), kPickAlpha);
}

void ColorMixer::composite_rgba8(std::vector<std::uint8_t>& out, bool value_view) const {
  out.assign(std::size_t(kColorMixerWidth) * kColorMixerHeight * 4, 0);
  const auto tile_at = [](const PaintTileMap& tiles, int tx, int ty) -> const PaintTile* {
    const auto found = tiles.find({tx, ty});
    return found == tiles.end() ? nullptr : found->second.get();
  };
  for (int y = 0; y < kColorMixerHeight; ++y) {
    const int ly = y + M, ty = ly / kTile;
    for (int x = 0; x < kColorMixerWidth;) {
      const int lx = x + M, tx = lx / kTile, end = std::min(kColorMixerWidth, (tx + 1) * kTile - M);
      const auto* tile = tile_at(paint_, tx, ty);
      if (!tile) { x = end; continue; }
      for (; x < end; ++x) {
        const std::size_t index = std::size_t(ly - ty * kTile) * kTile + std::size_t(x + M - tx * kTile);
        auto p = tile->pixel(index);
        if (p[3] <= 0) continue;
        if (value_view) {
          const float gray = lightness_gray(p[0] / p[3], p[1] / p[3], p[2] / p[3]) * p[3];
          p = {gray, gray, gray, p[3]};
        }
        const auto bytes = PaintTile::encode_rgba8(p, .5F);
        std::copy(bytes.begin(), bytes.end(), out.begin() + std::ptrdiff_t((std::size_t(y) * kColorMixerWidth + std::size_t(x)) * 4));
      }
    }
  }
}

void ColorMixer::start_stroke(ColorMixerStroke kind, core::Color ink, double radius, std::uint64_t seed,
                              double spacing) {
  if (stroke_) end_stroke();
  checkpoint();
  std::optional<core::AppearanceEntry> preset;
  if (kind == ColorMixerStroke::mix || kind == ColorMixerStroke::smear) preset = mixer_brush();
  if (preset && spacing > 0) preset->brush_spacing = spacing;
  if (preset) {
    auto& wet = preset->brush_behavior.write().wet;
    // Pressure changes only the brush size here: a light pen touch still mixes
    // instead of laying fresh ink (the preset's Pressure Mix).
    wet.pressure_mix = 0;
    if (kind == ColorMixerStroke::mix) {
      // Little fresh ink that soon runs out, so the brush carries and blends
      // the paint it passes over, as on a real palette.
      wet.load = .1;
      wet.dry_out = .35;
    } else {
      // Smear: the brush lays only paint it picked up, blended in pigment space.
      wet.load = 0;
      wet.wet = 1;
      wet.dry_out = 0;
    }
  }
  core::PaintBrushSession session;
  session.radius = std::max(radius, .5);
  session.hardness = kind == ColorMixerStroke::clean ? .8 : kind == ColorMixerStroke::soft ? .2 : 1;
  session.pressure_size = kind != ColorMixerStroke::clean;
  const auto linear = core::color_in_space(ink, core::ColorSpace::linear_srgb);
  session.color = {static_cast<float>(std::max(linear.red, 0.0)), static_cast<float>(std::max(linear.green, 0.0)),
                   static_cast<float>(std::max(linear.blue, 0.0)), 1};
  session.feedback = preset && core::paint_brush_mixes(preset);
  stroke_ = std::make_unique<Stroke>();
  stroke_->dabber = std::make_unique<core::PaintBrushDabber>(
      session, std::move(preset), seed ? seed : revision_ * 0x9E3779B97F4A7C15ULL + 1);
  stroke_->paint = std::make_unique<core::PaintLayerStroke>(paint_, core::PaintPixelFormat::rgba16f,
                                                            stroke_->dabber->stroke_settings(core::PaintStrokeMode::paint, 1));
}

void ColorMixer::add_sample(core::Point at, double pressure, double time) {
  stroke_->dabber->add({{at.x + M, at.y + M}, pressure, {}, time, 0}, stroke_->ops);
  run_ops();
}

void ColorMixer::run_ops() {
  for (const auto& op : stroke_->ops) {
    const auto& dab = op.dab;
    stroke_->paint->apply(op);
    const double margin = 3 + 2.0 * dab.mix_blur;
    const double ex = std::abs(dab.axes[0]) + std::abs(dab.axes[2]) + margin;
    const double ey = std::abs(dab.axes[1]) + std::abs(dab.axes[3]) + margin;
    touched(dab.x - M - ex, dab.y - M - ey, dab.x - M + ex, dab.y - M + ey);
  }
  stroke_->ops.clear();
}

void ColorMixer::publish() {
  paint_ = stroke_->paint->publish();
  revision_ = next_revision();
}

void ColorMixer::begin_stroke(ColorMixerStroke kind, core::Point at, double pressure, double time, core::Color ink,
                              double radius, std::uint64_t seed) {
  start_stroke(kind, ink, radius, seed);
  add_sample(at, pressure, time);
  publish();
}

void ColorMixer::stroke_to(core::Point at, double pressure, double time) {
  if (!stroke_) return;
  add_sample(at, pressure, time);
  publish();
}

void ColorMixer::end_stroke() {
  if (!stroke_) return;
  stroke_->dabber->finish(stroke_->ops);
  run_ops();
  paint_ = stroke_->paint->finish();
  stroke_.reset();
  revision_ = next_revision();
}

void ColorMixer::paint_stroke(ColorMixerStroke kind, const std::vector<Sample>& samples, core::Color ink, double radius,
                              std::uint64_t seed, double spacing) {
  if (samples.empty()) return;
  start_stroke(kind, ink, radius, seed, spacing);
  for (const auto& sample : samples) add_sample(sample.at, sample.pressure, sample.time);
  end_stroke();
}

void ColorMixer::add_dab(core::Point at, core::Color color, double radius) {
  begin_stroke(ColorMixerStroke::clean, at, 1, 0, color, radius);
  stroke_to({at.x + .5, at.y}, 1, .01);
  end_stroke();
}

core::Point ColorMixer::open_spot() const {
  // The least covered of 24 x 3 coarse cells; a fully painted mixer cycles
  // through golden-ratio positions so repeated adds do not stack.
  constexpr int kColumns = 24, kRows = 3;
  double best = 2;
  core::Point spot;
  for (int row = 0; row < kRows; ++row)
    for (int column = 0; column < kColumns; ++column) {
      const int x0 = cell_edge(column, kColumns, kColorMixerWidth), x1 = cell_edge(column + 1, kColumns, kColorMixerWidth);
      const int y0 = cell_edge(row, kRows, kColorMixerHeight), y1 = cell_edge(row + 1, kRows, kColorMixerHeight);
      double coverage = 0;
      int count = 0;
      for (int y = y0; y < y1; y += 4)
        for (int x = x0; x < x1; x += 4) { coverage += pixel(x, y)[3]; ++count; }
      coverage /= std::max(count, 1);
      if (coverage < best - 1e-6) { best = coverage; spot = {(x0 + x1) / 2.0, (y0 + y1) / 2.0}; }
    }
  if (best < .9) return spot;
  const double phase = std::fmod(double(revision_) * .6180339887, 1.0);
  return {kColorMixerWidth * (.05 + .9 * phase), kColorMixerHeight * (.3 + .4 * std::fmod(phase * 7, 1.0))};
}

void ColorMixer::checkpoint() {
  history_.push_back({paint_, pins_, origin});
  while (history_.size() > kColorMixerHistory) history_.pop_front();
  future_.clear();
}

void ColorMixer::restore(std::deque<Snapshot>& from, std::deque<Snapshot>& to) {
  to.push_back({paint_, pins_, origin});
  while (to.size() > kColorMixerHistory) to.pop_front();
  auto& last = from.back();
  paint_ = std::move(last.paint);
  pins_ = std::move(last.pins);
  origin = std::move(last.origin);
  from.pop_back();
  touched_all();
}

bool ColorMixer::undo() {
  if (stroke_ || history_.empty()) return false;
  restore(history_, future_);
  return true;
}

bool ColorMixer::redo() {
  if (stroke_ || future_.empty()) return false;
  restore(future_, history_);
  return true;
}

void ColorMixer::clear() {
  checkpoint();
  paint_.clear();
  origin = {};
  touched_all();
}

void ColorMixer::relight(const ColorMixerRelight& relight) {
  const double gain = std::exp2(relight.exposure);
  const auto light = core::color_in_space(relight.light, core::ColorSpace::linear_srgb);
  const double peak = std::max({light.red, light.green, light.blue, 1e-6});
  const double strength = std::clamp(relight.light_strength, 0.0, 1.0);
  const std::array<double, 3> tint{std::lerp(1.0, std::max(light.red, 0.0) / peak, strength),
                                   std::lerp(1.0, std::max(light.green, 0.0) / peak, strength),
                                   std::lerp(1.0, std::max(light.blue, 0.0) / peak, strength)};
  const double temperature = std::clamp(relight.temperature, -1.0, 1.0);
  const double chroma = std::max(0.0, 1 + std::clamp(relight.saturation, -1.0, 1.0));
  const auto transform = [&](const PaintPixel& p) -> PaintPixel {
    core::Color c{p[0] / p[3] * gain * tint[0], p[1] / p[3] * gain * tint[1], p[2] / p[3] * gain * tint[2], 1,
                  core::ColorSpace::linear_srgb};
    auto lch = core::animation_oklch(c);
    // Warm light pushes toward yellow-orange, cool toward blue, in OKLab a/b.
    const double radians = lch.hue * std::numbers::pi / 180;
    double a = lch.chroma * std::cos(radians) * chroma + .012 * temperature;
    double b = lch.chroma * std::sin(radians) * chroma + .045 * temperature;
    lch.chroma = std::hypot(a, b);
    lch.hue = core::wrap_color_hue(std::atan2(b, a) * 180 / std::numbers::pi);
    const auto out = core::animation_rgb(lch);
    return {static_cast<float>(std::clamp(out.red, 0.0, 64.0)) * p[3],
            static_cast<float>(std::clamp(out.green, 0.0, 64.0)) * p[3],
            static_cast<float>(std::clamp(out.blue, 0.0, 64.0)) * p[3], p[3]};
  };
  paint_ = map_pixels(paint_, transform);
  touched_all();
}

void ColorMixer::set_paint(PaintTileMap paint) {
  paint_ = std::move(paint);
  touched_all();
}

int ColorMixer::grid_columns(int rows) noexcept {
  rows = std::clamp(rows, kColorMixerMinimumRows, kColorMixerMaximumRows);
  return std::max(1, static_cast<int>(std::lround(double(kColorMixerWidth) * rows / kColorMixerHeight)));
}

int ColorMixer::cell_edge(int index, int count, int extent) noexcept {
  return static_cast<int>(std::int64_t(index) * extent / std::max(count, 1));
}

const ColorMixer::GridCache& ColorMixer::grid(int rows) const {
  rows = std::clamp(rows, kColorMixerMinimumRows, kColorMixerMaximumRows);
  const int columns = grid_columns(rows);
  if (grid_.rows != rows) {
    grid_.rows = rows;
    grid_.cells.assign(std::size_t(rows) * std::size_t(columns), std::nullopt);
    grid_.dirty = {0, 0, kColorMixerWidth - 1, kColorMixerHeight - 1};
  }
  const auto& dirty = grid_.dirty;
  if (dirty[2] < dirty[0]) return grid_;
  for (int row = 0; row < rows; ++row) {
    const int y0 = cell_edge(row, rows, kColorMixerHeight), y1 = cell_edge(row + 1, rows, kColorMixerHeight);
    if (y1 <= dirty[1] || y0 > dirty[3]) continue;
    for (int column = 0; column < columns; ++column) {
      const int x0 = cell_edge(column, columns, kColorMixerWidth), x1 = cell_edge(column + 1, columns, kColorMixerWidth);
      if (x1 <= dirty[0] || x0 > dirty[2]) continue;
      // Every other pixel each way: cells are at least 24 surface pixels wide.
      core::paint_pigment::Average average;
      for (int y = y0; y < y1; y += 2)
        for (int x = x0; x < x1; x += 2) {
          const auto p = pixel(x, y);
          average.add(p.data(), 1.0);
        }
      grid_.cells[std::size_t(row) * std::size_t(columns) + std::size_t(column)] =
          straight_color(average.color(), kCellAlpha);
    }
  }
  grid_.dirty = {kColorMixerWidth, kColorMixerHeight, -1, -1};
  return grid_;
}

std::optional<core::Color> ColorMixer::cell_color(int rows, int column, int row) const {
  if (const auto* pinned = pin_at(rows, column, row)) return pinned->color;
  const auto& cache = grid(rows);
  const int columns = grid_columns(cache.rows);
  if (column < 0 || row < 0 || column >= columns || row >= cache.rows) return std::nullopt;
  return cache.cells[std::size_t(row) * std::size_t(columns) + std::size_t(column)];
}

int ColorMixer::pin_index(int rows, int column, int row) const noexcept {
  rows = std::clamp(rows, kColorMixerMinimumRows, kColorMixerMaximumRows);
  const int columns = grid_columns(rows);
  for (std::size_t i = pins_.size(); i-- > 0;) {
    const int c = std::clamp(static_cast<int>(pins_[i].x * columns), 0, columns - 1);
    const int r = std::clamp(static_cast<int>(pins_[i].y * rows), 0, rows - 1);
    if (c == column && r == row) return static_cast<int>(i);
  }
  return -1;
}

const ColorMixerPin* ColorMixer::pin_at(int rows, int column, int row) const noexcept {
  const int index = pin_index(rows, column, row);
  return index < 0 ? nullptr : &pins_[std::size_t(index)];
}

void ColorMixer::pin(int rows, int column, int row, core::Color color, core::Uuid swatch) {
  rows = std::clamp(rows, kColorMixerMinimumRows, kColorMixerMaximumRows);
  const int columns = grid_columns(rows);
  if (column < 0 || row < 0 || column >= columns || row >= rows) return;
  checkpoint();
  if (const int index = pin_index(rows, column, row); index >= 0) pins_.erase(pins_.begin() + index);
  pins_.push_back({(column + .5) / columns, (row + .5) / rows, color, swatch});
  revision_ = next_revision();
}

void ColorMixer::unpin(int rows, int column, int row) {
  const int index = pin_index(rows, column, row);
  if (index < 0) return;
  checkpoint();
  pins_.erase(pins_.begin() + index);
  revision_ = next_revision();
}

void ColorMixer::set_pins(std::vector<ColorMixerPin> pins) {
  pins_ = std::move(pins);
  revision_ = next_revision();
}

void ColorMixer::touched(double x0, double y0, double x1, double y1) {
  auto& dirty = grid_.dirty;
  const int ix0 = std::max(0, static_cast<int>(std::floor(x0))), iy0 = std::max(0, static_cast<int>(std::floor(y0)));
  const int ix1 = std::min(kColorMixerWidth - 1, static_cast<int>(std::ceil(x1)));
  const int iy1 = std::min(kColorMixerHeight - 1, static_cast<int>(std::ceil(y1)));
  if (ix1 < ix0 || iy1 < iy0) return;
  if (dirty[2] < dirty[0]) { dirty = {ix0, iy0, ix1, iy1}; return; }
  dirty = {std::min(dirty[0], ix0), std::min(dirty[1], iy0), std::max(dirty[2], ix1), std::max(dirty[3], iy1)};
}

void ColorMixer::touched_all() {
  grid_.dirty = {0, 0, kColorMixerWidth - 1, kColorMixerHeight - 1};
  revision_ = next_revision();
}

}  // namespace vecto::application
