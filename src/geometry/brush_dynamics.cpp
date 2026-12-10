#include "brush_dynamics.hpp"
#include "vecto/core/brush_grain.hpp"
#include "vecto/core/document_intents.hpp"
#include <limits>
#include <numeric>
#include <numbers>

namespace vecto::geometry {
namespace {
struct Box { double left{}, top{}, right{}, bottom{}; };
Box bounds(const BrushMark& mark) {
  Box box{INFINITY, INFINITY, -INFINITY, -INFINITY};
  for (const auto& contour : mark.contours) for (auto p : contour) {
    box.left = std::min(box.left, p.x); box.right = std::max(box.right, p.x);
    box.top = std::min(box.top, p.y); box.bottom = std::max(box.bottom, p.y);
  }
  return box;
}
// A bounded owner-local mask index. No raster cache or renderer readback enters
// the document/evaluator; the resulting polygons also drive hit testing.
class MaskIndex {
 public:
  explicit MaskIndex(const BrushCoverage* coverage) : coverage_(coverage) {
    if (!coverage || coverage->marks.empty()) return;
    box_ = bounds(coverage->marks.front());
    for (const auto& mark : coverage->marks) {
      const auto b = bounds(mark);
      box_ = {std::min(box_.left, b.left), std::min(box_.top, b.top),
          std::max(box_.right, b.right), std::max(box_.bottom, b.bottom)};
    }
    for (std::size_t i = 0; i < coverage->marks.size(); ++i) {
      const auto b = bounds(coverage->marks[i]);
      for (int y = row(b.top); y <= row(b.bottom); ++y)
        for (int x = column(b.left); x <= column(b.right); ++x) bins_[y * 32 + x].push_back(i);
    }
  }
  double sample(core::Point point) const {
    if (!coverage_ || point.x < box_.left || point.x > box_.right || point.y < box_.top || point.y > box_.bottom) return 0;
    double alpha = 0;
    for (const auto index : bins_[row(point.y) * 32 + column(point.x)]) {
      const auto& mark = coverage_->marks[index];
      int winding = 0;
      for (const auto& contour : mark.contours) for (std::size_t i = 0; i < contour.size(); ++i) {
        const auto a = contour[i], b = contour[(i + 1) % contour.size()];
        const double cross = (b.x - a.x) * (point.y - a.y) - (point.x - a.x) * (b.y - a.y);
        if (a.y <= point.y && b.y > point.y && cross > 0) ++winding;
        if (a.y > point.y && b.y <= point.y && cross < 0) --winding;
      }
      if (mark.even_odd ? winding % 2 != 0 : winding != 0)
        alpha = 1 - (1 - alpha) * (1 - mark.opacity * image_tip(mark, point));
      if (alpha > .999) { alpha = 1; break; }
    }
    // The secondary tip's own grain masks the stream (CPU reference of the shader).
    return alpha > 0 && coverage_->texture ? alpha * brush_texture_alpha(*coverage_->texture, point) : alpha;
  }
 private:
  int column(double x) const { return std::clamp(int((x - box_.left) / std::max(.0001, box_.right - box_.left) * 32), 0, 31); }
  int row(double y) const { return std::clamp(int((y - box_.top) / std::max(.0001, box_.bottom - box_.top) * 32), 0, 31); }
  // Image tips: the tip image's value under the point, through the mark's
  // unit-square frame (1 for marks without a frame).
  double image_tip(const BrushMark& mark, core::Point point) const {
    const auto& image = coverage_->tip_image;
    if (!mark.tip_frame) return 1;
    const auto& f = *mark.tip_frame;
    const double det = f.a * f.d - f.b * f.c;
    if (std::abs(det) < 1e-12) return 0;
    const double px = point.x - f.tx, py = point.y - f.ty;
    const double u = (f.d * px - f.c * py) / det, v = (f.a * py - f.b * px) / det;
    double grain = 1;
    if (coverage_->tip_texture) {
      const auto origin = brush_tip_texture_origin(*coverage_->tip_texture, mark.tip_texture_index);
      grain = brush_texture_alpha(*coverage_->tip_texture, {origin.x+u, origin.y+v});
    }
    if (image.pixels.empty()) return grain;
    const auto x = std::size_t(std::clamp(u * image.width, 0., double(image.width) - 1));
    const auto y = std::size_t(std::clamp(v * image.height, 0., double(image.height) - 1));
    return image.pixels[y * image.width + x] / 255. * grain;
  }
  const BrushCoverage* coverage_{};
  Box box_;
  std::array<std::vector<std::size_t>, 1024> bins_;
};
const StrokeCoverageContour& clip_cell(const StrokeCoverageContour& source, Box box,
    std::array<StrokeCoverageContour, 2>& buffers) {
  auto& contour = buffers[0];
  auto& clipped = buffers[1];
  contour.assign(source.begin(), source.end());
  for (int edge = 0; edge < 4 && !contour.empty(); ++edge) {
    clipped.clear();
    const double boundary = edge == 0 ? box.left : edge == 1 ? box.right : edge == 2 ? box.top : box.bottom;
    const auto axis = [&](core::Point p) { return edge < 2 ? p.x : p.y; };
    const auto inside = [&](core::Point p) { return edge % 2 == 0 ? axis(p) >= boundary : axis(p) <= boundary; };
    auto previous = contour.back(); bool before = inside(previous);
    for (auto point : contour) {
      const bool current = inside(point);
      if (current != before) {
        const double t = (boundary - axis(previous)) / (axis(point) - axis(previous));
        clipped.push_back({std::lerp(previous.x, point.x, t), std::lerp(previous.y, point.y, t)});
      }
      if (current) clipped.push_back(point);
      previous = point; before = current;
    }
    contour.swap(clipped);
  }
  return contour;
}
struct Frame { core::Point point, tangent; double u{}, distance{}, pressure{1}; std::size_t contour{}; };
std::vector<Frame> frames(const core::EvaluatedAppearanceEntry& entry, const ArcLengthTable& table) {
  std::vector<Frame> result;
  const std::size_t per_contour = std::max<std::size_t>(2, 512 / std::max<std::size_t>(1, table.contours.size()));
  double offset = 0;
  for (std::size_t ci = 0; ci < table.contours.size() && result.size() < 1024; ++ci) {
    for (std::size_t j = 0; j < per_contour && result.size() < 1024; ++j) {
      const double u = double(j) / (per_contour - 1);
      const auto coordinate = path_coordinate_at(table, ci, u);
      double p = 1;
      if (!entry.source_pressure_profile.empty()) {
        const auto& profile = entry.source_pressure_profile;
        auto next = std::lower_bound(profile.begin(), profile.end(), u, [](const auto& a, double at) { return a.position < at; });
        if (next == profile.begin()) p = next->pressure;
        else if (next == profile.end()) p = profile.back().pressure;
        else p = std::lerp((next - 1)->pressure, next->pressure, (u - (next - 1)->position) / std::max(.0001, next->position - (next - 1)->position));
      }
      result.push_back({coordinate.point, path_tangent_at(table, coordinate), u,
          offset + u * table.contours[ci].length, std::lerp(1., p, entry.stroke_pressure_influence),ci});
    }
    offset += table.contours[ci].length;
  }
  return result;
}
// Samples remain in contour/position order for color-only strokes. Textured
// strokes also get a balanced spatial index, bounded by the 1024-frame budget.
class FrameIndex {
 public:
  FrameIndex(const std::vector<Frame>& samples, bool spatial) : samples_(samples) {
    if (spatial) {
      order_.resize(samples.size());
      std::iota(order_.begin(), order_.end(), std::size_t{0});
      build(0, order_.size(), false);
    }
  }
  std::size_t at(std::size_t contour, double u) const {
    const auto next = std::lower_bound(samples_.begin(), samples_.end(), std::pair{contour, u},
        [](const Frame& sample, const auto& key) {
          return sample.contour < key.first || (sample.contour == key.first && sample.u < key.second);
        });
    auto best = next != samples_.end() && next->contour == contour ? next : samples_.end();
    if (next != samples_.begin() && (next - 1)->contour == contour &&
        (best == samples_.end() || std::abs((next - 1)->u - u) <= std::abs(best->u - u))) best = next - 1;
    return best == samples_.end() ? 0 : static_cast<std::size_t>(best - samples_.begin());
  }
  // A hint (e.g. the previous texel's answer) only tightens pruning; equidistant
  // samples still resolve to the lowest index, as with the default start.
  std::size_t nearest(core::Point point, std::size_t hint = 0) const {
    std::size_t best = hint < samples_.size() ? hint : 0;
    double distance = squared_distance(point, samples_[best].point);
    search(point, 0, order_.size(), false, best, distance);
    return best;
  }
 private:
  static double squared_distance(core::Point a, core::Point b) {
    return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y);
  }
  double axis(std::size_t index, bool y) const { return y ? samples_[index].point.y : samples_[index].point.x; }
  // Subtree bounds, stored at each node's middle slot. Far texels prune whole
  // subtrees by box distance instead of only by the splitting plane.
  struct Bounds { double left, top, right, bottom; };
  Bounds build(std::size_t begin, std::size_t end, bool y) {
    if (begin == end) return {1, 1, -1, -1};
    if (bounds_.empty()) bounds_.resize(order_.size());
    const auto middle = begin + (end - begin) / 2;
    std::nth_element(order_.begin() + begin, order_.begin() + middle, order_.begin() + end,
        [&](std::size_t a, std::size_t b) { return axis(a, y) != axis(b, y) ? axis(a, y) < axis(b, y) : a < b; });
    const auto p = samples_[order_[middle]].point;
    Bounds box{p.x, p.y, p.x, p.y};
    for (const auto& child : {build(begin, middle, !y), build(middle + 1, end, !y)})
      if (child.left <= child.right)
        box = {std::min(box.left, child.left), std::min(box.top, child.top),
               std::max(box.right, child.right), std::max(box.bottom, child.bottom)};
    return bounds_[middle] = box;
  }
  void search(core::Point point, std::size_t begin, std::size_t end, bool y,
      std::size_t& best, double& distance) const {
    if (begin == end) return;
    const auto middle = begin + (end - begin) / 2, index = order_[middle];
    const auto& box = bounds_[middle];
    const double outside_x = std::max({box.left - point.x, 0.0, point.x - box.right});
    const double outside_y = std::max({box.top - point.y, 0.0, point.y - box.bottom});
    // Strictly farther subtrees cannot hold a closer or equidistant sample.
    if (outside_x * outside_x + outside_y * outside_y > distance) return;
    const double candidate = squared_distance(point, samples_[index].point);
    // Match the original ordered scan at crossings and equidistant samples.
    if (candidate < distance || (candidate == distance && index < best)) { best = index; distance = candidate; }
    const double delta = (y ? point.y : point.x) - axis(index, y);
    if (delta < 0) {
      search(point, begin, middle, !y, best, distance);
      if (delta * delta <= distance) search(point, middle + 1, end, !y, best, distance);
    } else {
      search(point, middle + 1, end, !y, best, distance);
      if (delta * delta <= distance) search(point, begin, middle, !y, best, distance);
    }
  }
  const std::vector<Frame>& samples_;
  std::vector<std::size_t> order_;
  std::vector<Bounds> bounds_;
};
struct TextureParameters { double tile{}, cosine{}, sine{}, strength{}; };
TextureParameters texture_parameters(const core::BrushTextureLayer& layer,
    const core::EvaluatedAppearanceEntry& entry, const Frame& frame, std::size_t lane, double contact_width = 0) {
  const auto sample = [&](const core::BrushParameter& parameter) {
    if (!parameter.mapping.active()) return parameter.value;
    const auto input=brush_input(entry,frame.pressure,frame.u,frame.tangent,frame.contour,parameter.mapping.control);
    const double random=!parameter.mapping.varies() ? .5:core::sample_brush_variation(parameter.mapping,frame.u,
        std::uint64_t(entry.brush_seed),lane,entry.brush_variation_sampling==core::BrushVariationSampling::per_stroke);
    return core::sample_brush_mapping(parameter.mapping, parameter.value, input, random);
  };
  const double scale = std::clamp(sample(layer.scale), .01, 100.);
  const double angle = sample(layer.rotation) * std::numbers::pi / 180;
  // Canvas texture is paper: its grain keeps an absolute size (scale 1 = 64 document
  // units) whatever the brush width. Stroke and tip textures follow the brush by Zoom.
  const double tile = core::brush_grain_tile(layer, scale, contact_width > 0 ? contact_width : entry.stroke_width);
  return {std::max(.01, tile), std::cos(angle), std::sin(angle),
      std::clamp(sample(layer.strength), 0., 1.)};
}
struct Hsv { double h{}, s{}, v{}; };
Hsv hsv(core::Color color) {
  color=core::color_in_space(color,core::ColorSpace::srgb);
  const double r = color.red, g = color.green, b = color.blue;
  const double hi = std::max({r, g, b}), lo = std::min({r, g, b}), d = hi - lo;
  double hue = d < 1e-10 ? 0 : hi == r ? (g - b) / d : hi == g ? (b - r) / d + 2 : (r - g) / d + 4;
  return {std::fmod(hue * 60 + 360, 360), hi > 0 ? d / hi : 0, hi};
}
core::Color rgb(Hsv color, double alpha) {
  const double h = std::fmod(color.h + 720, 360) / 60, c = color.v * color.s;
  const double x = c * (1 - std::abs(std::fmod(h, 2) - 1)), m = color.v - c;
  const std::array<core::Point, 6> rg{{{c,x},{x,c},{0,c},{0,x},{x,0},{c,0}}};
  const std::array<double, 6> b{0,0,x,c,c,x};
  const auto i = std::clamp(int(h), 0, 5);
  return {rg[i].x + m, rg[i].y + m, b[i] + m, alpha, core::ColorSpace::srgb};
}
struct ColorParameters { double hue{}, saturation{}, brightness{}, opacity{}, ceiling{1}, mix{}; };
ColorParameters color_parameters(const core::EvaluatedAppearanceEntry& entry, const Frame& frame) {
  const auto channel=[&](std::size_t index,double base){return brush_channel(entry,index,base,frame.pressure,frame.u,frame.tangent,false,frame.contour);};
  const double opacity=!entry.brush_behavior.get().mappings[core::kBrushOpacityChannel].active() ? 1 :
      std::clamp(channel(core::kBrushOpacityChannel, entry.opacity), 0., 1.);
  return {channel(core::kBrushHueChannel, entry.brush_hue),
      std::clamp(channel(core::kBrushSaturationChannel, entry.brush_saturation), 0., 1.),
      std::clamp(channel(core::kBrushBrightnessChannel, entry.brush_brightness), 0., 1.),
      opacity * std::clamp(channel(core::kBrushFlowChannel, entry.brush_flow), 0., 1.), opacity,
      std::clamp(channel(core::kBrushSecondaryMixChannel, entry.brush_secondary_mix), 0., 1.)};
}
Hsv vary_color(core::Color original, Hsv stroke, core::BrushColorization mode, double hue, double saturation,
    double brightness) {
  auto color = hsv(original);
  if (mode == core::BrushColorization::stroke_color) color=stroke;
  else if (mode == core::BrushColorization::tints) {
    const auto srgb=core::color_in_space(original,core::ColorSpace::srgb);
    const double luminance = srgb.red * .2126 + srgb.green * .7152 + srgb.blue * .0722;
    color = stroke; color.s *= 1 - luminance; color.v = std::lerp(stroke.v, 1., luminance);
  } else if (mode == core::BrushColorization::tints_and_shades) {
    color = {stroke.h, stroke.s, color.v * stroke.v};
  } else if (mode == core::BrushColorization::hue_shift) color.h += stroke.h;
  color.h += hue;
  color.s *= saturation;
  color.v *= brightness;
  return color;
}
void colorize(BrushMark& mark, const core::EvaluatedAppearanceEntry& entry, Hsv stroke, const ColorParameters& parameters) {
  // The secondary mix replaces the Stroke color; captured artwork keeps its own
  // colors under Original colorization.
  const bool mixed = parameters.mix > 0;
  const auto primary = mixed ? brush_secondary_blend(entry.color, entry.brush_secondary_color, parameters.mix) : entry.color;
  if (mixed) stroke = hsv(primary);
  const auto original = mark.color.value_or(primary);
  const auto color = vary_color(original, stroke, entry.brush_colorization, parameters.hue, parameters.saturation,
      parameters.brightness);
  if (mark.color || mixed || entry.brush_colorization != core::BrushColorization::original || entry.brush_hue != 0 ||
      entry.brush_saturation != 1 || entry.brush_brightness != 1 ||
      entry.brush_behavior.get().mappings[core::kBrushHueChannel].active() ||
      entry.brush_behavior.get().mappings[core::kBrushSaturationChannel].active() ||
      entry.brush_behavior.get().mappings[core::kBrushBrightnessChannel].active())
    mark.color = rgb(color, entry.brush_colorization==core::BrushColorization::stroke_color && mark.color ? original.alpha*primary.alpha:original.alpha);
  mark.opacity *= parameters.opacity;
  mark.cap *= parameters.ceiling;
}
// Flags the field texels brush marks can read. A covered point blends the texels
// around it, and one more texel covers the antialiased edge of a mark. The rest
// of the bounding box, most of it for a long thin stroke, is never sampled.
std::vector<std::uint8_t> sampled_texels(const BrushCoverage& coverage, const Box& box,
    double cell, int width, int height) {
  const auto first = [cell](double low, double origin, int count) {
    return std::clamp(int(std::floor((low - origin) / cell - .5)) - 1, 0, count - 1);
  };
  const auto last = [cell](double high, double origin, int count) {
    return std::clamp(int(std::floor((high - origin) / cell - .5)) + 2, 0, count - 1);
  };
  // Mark boxes overlap heavily, so they accumulate as corner changes and one
  // pass over the field sums them: the cost is bounded by marks plus texels.
  const std::size_t stride = std::size_t(width) + 1;
  std::vector<int> changes(stride * (std::size_t(height) + 1));
  for (const auto& mark : coverage.marks) {
    const auto b = bounds(mark);
    if (!(b.left <= b.right && b.top <= b.bottom)) continue;
    const auto left = std::size_t(first(b.left, box.left, width));
    const auto right = std::size_t(last(b.right, box.left, width)) + 1;
    const auto top = std::size_t(first(b.top, box.top, height));
    const auto bottom = std::size_t(last(b.bottom, box.top, height)) + 1;
    ++changes[top * stride + left];
    --changes[top * stride + right];
    --changes[bottom * stride + left];
    ++changes[bottom * stride + right];
  }
  const auto column_count = std::size_t(width), row_count = std::size_t(height);
  std::vector<std::uint8_t> sampled(column_count * row_count);
  std::vector<int> columns(column_count, 0);
  for (std::size_t y = 0; y < row_count; ++y) {
    int covering = 0;
    for (std::size_t x = 0; x < column_count; ++x) {
      columns[x] += changes[y * stride + x];
      covering += columns[x];
      sampled[y * column_count + x] = covering > 0;
    }
  }
  return sampled;
}
}  // namespace

core::Color brush_vary_color(core::Color original, core::Color stroke, core::BrushColorization mode,
    double hue, double saturation, double brightness) {
  return rgb(vary_color(original, hsv(stroke), mode, hue, saturation, brightness), original.alpha);
}

// Resolves, per texel of a coarse field over the coverage, where the point lies
// along the stroke (nearest frame), and samples each layer's dynamics per frame.
std::shared_ptr<const BrushTextureMask> texture_mask(const BrushCoverage& coverage,
    const core::EvaluatedAppearanceEntry& entry, const std::vector<Frame>& samples,
    const FrameIndex& index, bool final, const core::AffineTransform& to_field, const ArcLengthTable& table) {
  auto mask = std::make_shared<BrushTextureMask>();
  mask->seed = entry.brush_seed; mask->to_field = to_field; mask->frames = int(samples.size());
  std::vector<std::size_t> lanes;
  for (std::size_t i = 0; i < entry.brush_behavior.get().textures.size(); ++i) {
    const auto& layer = entry.brush_behavior.get().textures[i];
    if (layer.enabled && layer.opacity > 0 && layer.space != core::BrushMappingSpace::tip) {
      mask->layers.push_back(layer); lanes.push_back(i);
    }
  }
  if (mask->layers.empty()) return {};
  // The local half-width lets dry media break up toward the stroke edge,
  // following pressure and taper.
  for (const auto& frame : samples) {
    const bool closed = frame.contour < table.contours.size() && table.contours[frame.contour].closed;
    mask->half_widths.push_back(float(.5 * entry.stroke_width *
        brush_pressure(entry, frame.pressure, frame.u, closed, frame.tangent, frame.contour)));
    // Paths drawn without a tablet read as medium pressure, not full pressure.
    mask->pressures.push_back(entry.source_pressure_profile.empty() ? .55f : float(frame.pressure));
  }
  for (const auto& layer : mask->layers) {
    const auto offset = core::brush_grain_offset(layer, std::uint64_t(entry.brush_seed), core::brush_grain_period(layer));
    mask->offsets.insert(mask->offsets.end(), {float(offset[0]), float(offset[1])});
  }
  mask->parameters.reserve(mask->layers.size() * samples.size() * 4);
  for (std::size_t l = 0; l < mask->layers.size(); ++l) for (const auto& frame : samples) {
    const auto p = texture_parameters(mask->layers[l], entry, frame, lanes[l]);
    mask->parameters.insert(mask->parameters.end(), {float(p.tile), float(p.cosine), float(p.sine), float(p.strength)});
  }
  Box box{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(),
          -std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()};
  for (const auto& mark : coverage.marks) {
    const auto b = bounds(mark);
    box = {std::min(box.left, b.left), std::min(box.top, b.top), std::max(box.right, b.right), std::max(box.bottom, b.bottom)};
  }
  const double pad = 1 + entry.stroke_width * .05;
  box = {box.left - pad, box.top - pad, box.right + pad, box.bottom + pad};
  const double w = box.right - box.left, h = box.bottom - box.top;
  // The field only carries smooth stroke coordinates; texture detail is evaluated
  // per pixel, so a few texels per brush width suffice.
  const double cell = std::max({entry.stroke_width / (final ? 16 : 10),
    std::sqrt(w * h / 65536), w / 1024.0, h / 1024.0, .05});
  mask->field_width = std::clamp(int(std::ceil(w / cell)), 1, 1024);
  mask->field_height = std::clamp(int(std::ceil(h / cell)), 1, 1024);
  mask->field_bounds = {box.left, box.top, mask->field_width * cell, mask->field_height * cell};
  const auto columns = std::size_t(mask->field_width);
  mask->field.resize(columns * std::size_t(mask->field_height) * 4);
  const auto sampled = sampled_texels(coverage, box, cell, mask->field_width, mask->field_height);
  // Marks without an outline flag nothing; every texel is resolved then.
  const auto first_sampled = std::size_t(std::ranges::find(sampled, std::uint8_t{1}) - sampled.begin());
  const bool sparse = first_sampled < sampled.size();
  std::size_t k{};
  for (int y = 0; y < mask->field_height; ++y) for (int x = 0; x < mask->field_width; ++x) {
    const auto texel = std::size_t(y) * columns + std::size_t(x);
    if (sparse && !sampled[texel]) continue;
    const core::Point point{box.left + (x + .5) * cell, box.top + (y + .5) * cell};
    k = index.nearest(point, k);
    const auto& frame = samples[k];
    const double dx = point.x - frame.point.x, dy = point.y - frame.point.y;
    const double along = dx * frame.tangent.x + dy * frame.tangent.y;
    const bool next = k + 1 < samples.size() && samples[k + 1].contour == frame.contour;
    const double spacing = next ? samples[k + 1].distance - frame.distance :
        k > 0 && samples[k - 1].contour == frame.contour ? frame.distance - samples[k - 1].distance : 1;
    const double position = std::clamp(double(k) + std::clamp(along / std::max(1e-6, spacing), -.5, .5), 0., double(samples.size() - 1));
    float* value = &mask->field[texel * 4];
    value[0] = float(frame.distance + along);
    value[1] = float(-dx * frame.tangent.y + dy * frame.tangent.x);
    value[2] = float(position);
    value[3] = 1.f;
  }
  if (!sparse) return mask;
  // Unread texels repeat a resolved one, so the renderer's coordinate ranges
  // come from the stroke itself and not from the empty corners of its box.
  std::size_t source = first_sampled;
  for (std::size_t texel = 0; texel < sampled.size(); ++texel) {
    if (sampled[texel]) {
      source = texel;
      continue;
    }
    std::copy_n(&mask->field[source * 4], 4, &mask->field[texel * 4]);
  }
  return mask;
}

// One shared field/parameter atlas, not a shader or bitmap allocation per stamp.
// Atlas coordinates become tip coordinates through the mark's actual nib frame.
std::shared_ptr<const BrushTextureMask> contact_texture(BrushCoverage& coverage,
    const core::EvaluatedAppearanceEntry& entry, const std::vector<Frame>& samples, const FrameIndex& index) {
  auto mask = std::make_shared<BrushTextureMask>();
  std::vector<std::size_t> lanes;
  for (std::size_t i = 0; i < entry.brush_behavior.get().textures.size(); ++i) {
    const auto& layer = entry.brush_behavior.get().textures[i];
    if (layer.enabled && layer.opacity > 0 && layer.space == core::BrushMappingSpace::tip) {
      mask->layers.push_back(layer); lanes.push_back(i);
    }
  }
  if (mask->layers.empty() && !(entry.brush_tilt_shading > 0)) return {};
  mask->seed = entry.brush_seed; mask->frames = int(coverage.marks.size());
  const int columns = int(std::ceil(std::sqrt(double(mask->frames))));
  mask->field_width = columns * 4;
  mask->field_height = ((mask->frames + columns - 1) / columns) * 4;
  mask->field_bounds = {0, 0, double(mask->field_width), double(mask->field_height)};
  mask->field.resize(std::size_t(mask->field_width) * mask->field_height * 4);
  mask->parameters.resize(mask->layers.size() * std::size_t(mask->frames) * 4);
  for (const auto& layer : mask->layers) {
    const auto offset = core::brush_grain_offset(layer, std::uint64_t(entry.brush_seed), core::brush_grain_period(layer));
    mask->offsets.insert(mask->offsets.end(), {float(offset[0]), float(offset[1])});
  }
  for (std::size_t i = 0; i < coverage.marks.size(); ++i) {
    auto& mark = coverage.marks[i]; mark.tip_texture_index = i;
    const auto& frame = samples[index.at(mark.contour, mark.position)];
    const auto& m = mark.tip_frame.value_or(core::AffineTransform{});
    const double width = std::max(1e-6, std::max(std::hypot(m.a, m.b), std::hypot(m.c, m.d)));
    mask->half_widths.push_back(.5F); mask->pressures.push_back(float(frame.pressure));
    const auto tilt = brush_input(entry, frame.pressure, frame.u, frame.tangent, frame.contour, core::BrushControl::tilt_direction);
    const double angle = (tilt.tilt_direction * 2 - 1) * std::numbers::pi;
    const double c = std::cos(angle), s = std::sin(angle);
    mask->shading.push_back({float(core::brush_tilt_shading_amount(tilt.tilt, entry.brush_tilt_shading, entry.brush_tilt_cutoff)),
        float((m.a*c+m.b*s)/width), float((m.c*c+m.d*s)/width)});
    for (std::size_t l = 0; l < mask->layers.size(); ++l) {
      // Zoom blends between paper-sized and contact-sized grain, just as raster dabs do.
      const auto p = texture_parameters(mask->layers[l], entry, frame, lanes[l], width);
      const std::size_t at = (l * std::size_t(mask->frames) + i) * 4;
      mask->parameters[at] = float(p.tile / width); mask->parameters[at+1] = float(p.cosine);
      mask->parameters[at+2] = float(p.sine); mask->parameters[at+3] = float(p.strength);
    }
    for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) {
      const auto at = ((i / columns * 4 + y) * std::size_t(mask->field_width) + i % columns * 4 + x) * 4;
      mask->field[at] = float(x) - 1.5F; mask->field[at+1] = float(y) - 1.5F;
      mask->field[at+2] = float(i); mask->field[at+3] = 1;
    }
  }
  return mask;
}

void finish_brush_coverage(BrushCoverage& coverage, const core::EvaluatedAppearanceEntry& entry,
    const ArcLengthTable& table, const BrushCoverage* secondary, const core::AffineTransform& to_field) {
  const bool textured = std::ranges::any_of(entry.brush_behavior.get().textures,
      [](const auto& layer) { return layer.enabled && layer.opacity > 0; });
  const bool colored=entry.brush_colorization!=core::BrushColorization::original || entry.brush_hue!=0 ||
      entry.brush_saturation!=1 || entry.brush_brightness!=1 || entry.brush_flow!=1 ||
      entry.brush_secondary_mix!=0 ||
      std::ranges::any_of(entry.brush_behavior.get().mappings.begin()+core::kBrushHueChannel,entry.brush_behavior.get().mappings.end(),
          [](const auto& mapping){return mapping.active();});
  if(coverage.marks.empty() || (!textured && !secondary && !colored && !(entry.brush_tilt_shading > 0)))return;
  const auto samples = frames(entry, table);
  if (samples.empty()) return;
  const FrameIndex frames_index(samples, textured || secondary);
  const auto stroke_color = hsv(entry.color);
  std::vector<std::optional<ColorParameters>> color_cache(samples.size());
  const auto apply_color = [&](BrushMark& mark, std::size_t index) {
    auto& parameters = color_cache[index];
    if (!parameters) parameters = color_parameters(entry, samples[index]);
    colorize(mark, entry, stroke_color, *parameters);
  };
  const bool final = table.quality == core::EvaluationQuality::final;
  if (textured) coverage.texture = texture_mask(coverage, entry, samples, frames_index, final, to_field, table);
  if (textured || entry.brush_tilt_shading > 0) coverage.tip_texture = contact_texture(coverage, entry, samples, frames_index);
  if (!secondary) {
    for (auto& mark : coverage.marks) {
      apply_color(mark, frames_index.at(mark.contour, mark.position));
    }
    return;
  }
  // Dual Brush still masks by clipping into cells against the secondary coverage.
  const MaskIndex mask(secondary);
  const std::size_t budget = final ? 32768 : 8192, vertex_budget = final ? 1048576 : 262144;
  double area = 0;
  for (const auto& mark : coverage.marks) { const auto b = bounds(mark); area += (b.right - b.left) * (b.bottom - b.top); }
  const double cell = std::max({.15, entry.stroke_width / (final ? 96 : 48), std::sqrt(area / (budget * .5))});
  std::vector<BrushMark> output;
  output.reserve(std::min(budget, coverage.marks.size()));
  // Reuse both clipping buffers across cells; allocate an output outline only
  // when it survives, instead of allocating another vector at every clip edge.
  std::array<StrokeCoverageContour, 2> clip_buffers;
  std::size_t vertices = 0, work = 0;
  for (const auto& mark : coverage.marks) {
    const auto b = bounds(mark);
    const int nx = std::max(1, int(std::ceil((b.right - b.left) / cell)));
    const int ny = std::max(1, int(std::ceil((b.bottom - b.top) / cell)));
    std::size_t source_vertices = 0;
    for (const auto& contour : mark.contours) source_vertices += contour.size();
    // Share a finite clipping budget across the entire appearance. Coarser cells
    // preserve the rest of the stroke rather than dropping its tail.
    const bool coarse = work + source_vertices * nx * ny > (final ? 64000000U : 16000000U) ||
        output.size() + std::size_t(nx * ny) + coverage.marks.size() > budget;
    const int columns = coarse ? 1 : nx, rows = coarse ? 1 : ny;
    coverage.approximate |= coarse;
    for (int y = 0; y < rows; ++y) for (int x = 0; x < columns; ++x) {
      const Box tile{std::lerp(b.left, b.right, double(x) / columns), std::lerp(b.top, b.bottom, double(y) / rows),
          std::lerp(b.left, b.right, double(x + 1) / columns), std::lerp(b.top, b.bottom, double(y + 1) / rows)};
      const core::Point point{(tile.left + tile.right) * .5, (tile.top + tile.bottom) * .5};
      const auto frame_index = frames_index.nearest(point);
      const auto& frame = samples[frame_index];
      // The mark's own coverage is the primary operand, so lightening modes
      // (screen, overlay, maximum) raise partial coverage instead of doing nothing.
      const double primary = std::clamp(mark.opacity, 0., 1.);
      const double alpha = std::lerp(primary, core::brush_mask_blend(primary, mask.sample(point), entry.brush_dual_blend), entry.brush_dual_strength);
      if (alpha <= .005) continue;
      BrushMark fragment{{}, mark.color, alpha, frame.u, mark.even_odd};
      fragment.tip_frame = mark.tip_frame;
      fragment.tip_texture_index = mark.tip_texture_index;
      fragment.cap = mark.cap;
      for (const auto& contour : mark.contours) {
        const auto& clipped = coarse ? contour : clip_cell(contour, tile, clip_buffers);
        if (clipped.size() >= 3) fragment.contours.push_back(clipped);
      }
      work += source_vertices;
      if (fragment.contours.empty()) continue;
      apply_color(fragment, frame_index);
      for (const auto& contour : fragment.contours) vertices += contour.size();
      if (vertices > vertex_budget || output.size() >= budget) { coverage.approximate = true; continue; }
      output.push_back(std::move(fragment));
    }
  }
  coverage.marks = std::move(output);
}
}  // namespace vecto::geometry
