#include "vecto/application/pdf_separations.hpp"
#include "pdf_separations_color.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <variant>

// Plate compositor of the Separations Preview (docs/features/pdf-export.md section 5).
// Each layer keeps a premultiplied ink amount and an alpha per colorant, so a colorant
// an op does not paint (overprint) keeps the backdrop, including through groups.
// Blending happens on additive complements, as PDF defines for subtractive spaces.
namespace vecto::application {
namespace {

using core::AffineTransform;
using core::BlendMode;
using core::Point;
using separation_detail::RgbTable;

constexpr std::size_t kProcess = 4;
constexpr std::array<const char*, kProcess> kProcessNames{"Cyan", "Magenta", "Yellow", "Black"};

float unit(double value) {
  return static_cast<float>(std::clamp(value, 0.0, 1.0));
}

struct PixelRect final {
  int x0{}, y0{}, x1{}, y1{};
  [[nodiscard]] bool empty() const noexcept { return x1 <= x0 || y1 <= y0; }
  [[nodiscard]] std::size_t width() const noexcept { return empty() ? 0 : static_cast<std::size_t>(x1 - x0); }
  [[nodiscard]] std::size_t height() const noexcept { return empty() ? 0 : static_cast<std::size_t>(y1 - y0); }
  [[nodiscard]] std::size_t area() const noexcept { return width() * height(); }
  [[nodiscard]] bool contains(int x, int y) const noexcept { return x >= x0 && y >= y0 && x < x1 && y < y1; }
};

PixelRect intersect(PixelRect a, PixelRect b) {
  return {std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)};
}

PixelRect unite(PixelRect a, PixelRect b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  return {std::min(a.x0, b.x0), std::min(a.y0, b.y0), std::max(a.x1, b.x1), std::max(a.y1, b.y1)};
}

int pixel_edge(double value) {
  return static_cast<int>(std::clamp(value, -1.0e8, 1.0e8));
}

// Pixel bounds of local rectangle `r` under `t`, grown by `margin` pixels.
PixelRect bounds_of(core::Rect r, const AffineTransform& t, double margin) {
  const std::array corners{Point{r.x, r.y}, Point{r.x + r.width, r.y}, Point{r.x, r.y + r.height},
                           Point{r.x + r.width, r.y + r.height}};
  double x0 = std::numeric_limits<double>::infinity(), y0 = x0;
  double x1 = -x0, y1 = -x0;
  for (const auto corner : corners) {
    const auto p = core::transform_point(t, corner);
    x0 = std::min(x0, p.x);
    y0 = std::min(y0, p.y);
    x1 = std::max(x1, p.x);
    y1 = std::max(y1, p.y);
  }
  if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1)) return {};
  return {pixel_edge(std::floor(x0 - margin)), pixel_edge(std::floor(y0 - margin)),
          pixel_edge(std::ceil(x1 + margin)), pixel_edge(std::ceil(y1 + margin))};
}

// Control-point hull of a path: a conservative bound of its geometry.
core::Rect path_bounds(const core::CanonicalPath& path) {
  double x0 = std::numeric_limits<double>::infinity(), y0 = x0;
  double x1 = -x0, y1 = -x0;
  for (const auto& element : path.elements) {
    const std::size_t count = element.verb == core::PathVerb::cubic ? 3
        : element.verb == core::PathVerb::quadratic ? 2
        : element.verb == core::PathVerb::close ? 0 : 1;
    for (std::size_t i = 0; i < count; ++i) {
      x0 = std::min(x0, element.points[i].x);
      y0 = std::min(y0, element.points[i].y);
      x1 = std::max(x1, element.points[i].x);
      y1 = std::max(y1, element.points[i].y);
    }
  }
  if (x1 < x0 || y1 < y0) return {};
  return {x0, y0, x1 - x0, y1 - y0};
}

// Largest length scale of `t`, for stroke margins.
double scale_of(const AffineTransform& t) {
  return std::max(std::hypot(t.a, t.b), std::hypot(t.c, t.d));
}

bool separable(BlendMode mode) {
  switch (mode) {
    case BlendMode::multiply: case BlendMode::screen: case BlendMode::overlay: case BlendMode::darken:
    case BlendMode::lighten: case BlendMode::color_dodge: case BlendMode::color_burn:
    case BlendMode::hard_light: case BlendMode::soft_light: case BlendMode::difference:
    case BlendMode::exclusion:
      return true;
    default:
      return false;
  }
}

float multiply(float b, float s) { return b * s; }
float screen(float b, float s) { return b + s - b * s; }
float hard_light(float b, float s) { return s <= 0.5f ? multiply(b, 2 * s) : screen(b, 2 * s - 1); }

// Separable PDF blend functions on additive values.
float blend_channel(BlendMode mode, float b, float s) {
  switch (mode) {
    case BlendMode::multiply: return multiply(b, s);
    case BlendMode::screen: return screen(b, s);
    case BlendMode::overlay: return hard_light(s, b);
    case BlendMode::darken: return std::min(b, s);
    case BlendMode::lighten: return std::max(b, s);
    case BlendMode::color_dodge:
      if (b <= 0) return 0;
      return s >= 1 ? 1 : std::min(1.0f, b / (1 - s));
    case BlendMode::color_burn:
      if (b >= 1) return 1;
      return s <= 0 ? 0 : 1 - std::min(1.0f, (1 - b) / s);
    case BlendMode::hard_light: return hard_light(b, s);
    case BlendMode::soft_light: {
      if (s <= 0.5f) return b - (1 - 2 * s) * b * (1 - b);
      const float d = b <= 0.25f ? ((16 * b - 12) * b + 4) * b : std::sqrt(b);
      return b + (2 * s - 1) * (d - b);
    }
    case BlendMode::difference: return std::abs(b - s);
    case BlendMode::exclusion: return b + s - 2 * b * s;
    default: return s;
  }
}

std::array<float, 4> source_to_output(std::array<float, 4> c, const SeparationColor& color) {
  if (!color.source) return c;
  const auto linear = color.source->to_linear_srgb(core::cmyk_color(c[0], c[1], c[2], c[3]));
  const auto out = color.output ? color.output->to_cmyk(linear)
                                : core::color_math::uncalibrated_linear_srgb_to_cmyk(linear);
  return {unit(out.red), unit(out.green), unit(out.blue), unit(out.black)};
}

// Maps the components of one ink space onto the plates.
class InkMapping final {
 public:
  InkMapping(const pdf::InkSpace& space, const std::vector<SeparationPlate>& plates,
             const SeparationColor& color)
      : space_(space), color_(color), planes_(plates.size()) {
    if (space.kind == pdf::InkSpace::Kind::rgb) {
      const auto profile = space.profile == pdf::Profile::rgb ? color.rgb_profile : core::ColorProfile::srgb;
      rgb_ = separation_detail::rgb_table(profile, color.output.get());
    }
    for (const auto& colorant : space.colorants) {
      std::size_t plate = 0;
      for (std::size_t i = kProcess; i < plates.size(); ++i)
        if (plates[i].name == colorant.name) plate = i;
      colorant_plates_.push_back(plate);
    }
  }

  [[nodiscard]] std::size_t components() const noexcept { return space_.components(); }

  // Plate amounts and participation of one color. Overprint leaves the colorants a
  // color does not specify unpainted; DeviceCMYK also leaves its zero components (OPM 1).
  void resolve(const float* c, bool overprint, float* amounts, std::uint8_t* painted) const {
    std::fill(amounts, amounts + planes_, 0.0f);
    std::fill(painted, painted + planes_, static_cast<std::uint8_t>(overprint ? 0 : 1));
    switch (space_.kind) {
      case pdf::InkSpace::Kind::gray:
        amounts[3] = 1 - unit(c[0]);
        painted[3] = 1;
        break;
      case pdf::InkSpace::Kind::rgb: {
        const auto cmyk = (*rgb_)(c[0], c[1], c[2]);
        for (std::size_t i = 0; i < kProcess; ++i) {
          amounts[i] = cmyk[i];
          painted[i] = 1;
        }
        break;
      }
      case pdf::InkSpace::Kind::cmyk: {
        std::array<float, 4> cmyk{unit(c[0]), unit(c[1]), unit(c[2]), unit(c[3])};
        const bool device = space_.profile != pdf::Profile::cmyk_source || !color_.source;
        if (!device) cmyk = source_to_output(cmyk, color_);
        for (std::size_t i = 0; i < kProcess; ++i) {
          amounts[i] = cmyk[i];
          if (!overprint || !device || cmyk[i] > 0) painted[i] = 1;
        }
        break;
      }
      case pdf::InkSpace::Kind::colorants:
        for (std::size_t j = 0; j < colorant_plates_.size(); ++j) {
          const auto plate = colorant_plates_[j];
          if (plate < kProcess) continue;
          amounts[plate] = unit(c[j]);
          painted[plate] = 1;
        }
        break;
    }
  }

 private:
  const pdf::InkSpace& space_;
  const SeparationColor& color_;
  std::size_t planes_;
  std::shared_ptr<const RgbTable> rgb_;
  std::vector<std::size_t> colorant_plates_;
};

// A solid paint or a gradient sampled into 256 steps, resolved onto the plates.
class PaintSampler final {
 public:
  PaintSampler(const pdf::Paint& paint, const InkMapping& mapping, std::size_t planes,
               const AffineTransform& pixel_to_local)
      : planes_(planes), pixel_to_local_(pixel_to_local), gradient_(paint.gradient.get()) {
    const std::size_t n = mapping.components();
    const std::size_t entries = gradient_ ? 256 : 1;
    amounts_.resize(entries * planes);
    painted_.resize(entries * planes);
    alphas_.resize(entries);
    std::vector<float> components(std::max<std::size_t>(n, 1));
    if (gradient_) {
      if (const auto inverse = core::inverse(gradient_->gradient_to_local)) local_to_gradient_ = *inverse;
      else gradient_ = nullptr;
    }
    if (!gradient_) {
      std::copy_n(paint.components.begin(), std::min(n, paint.components.size()), components.begin());
      mapping.resolve(components.data(), paint.overprint, amounts_.data(), painted_.data());
      alphas_[0] = static_cast<float>(paint.alpha);
      return;
    }
    const auto& g = *gradient_;
    for (std::size_t e = 0; e < entries; ++e) {
      const float t = static_cast<float>(e) / 255.0f;
      const float alpha = interpolate(g, t, n, components);
      mapping.resolve(components.data(), paint.overprint, &amounts_[e * planes], &painted_[e * planes]);
      alphas_[e] = alpha * static_cast<float>(paint.alpha);
    }
  }

  // The paint at pixel center (x, y): its alpha and plate values.
  float sample(double x, double y, const float*& amounts, const std::uint8_t*& painted) const {
    std::size_t entry = 0;
    if (gradient_) {
      const auto local = core::transform_point(pixel_to_local_, {x, y});
      const auto g = core::transform_point(local_to_gradient_, local);
      double t = gradient_->type == pdf::Gradient::Type::axial ? g.x : std::hypot(g.x, g.y);
      if (gradient_->tile == pdf::Gradient::Tile::repeat) {
        t -= std::floor(t);
      } else if (gradient_->tile == pdf::Gradient::Tile::reflect) {
        const double m = std::fmod(std::abs(t), 2.0);
        t = m > 1 ? 2 - m : m;
      }
      entry = static_cast<std::size_t>(std::lround(std::clamp(t, 0.0, 1.0) * 255.0));
    }
    amounts = &amounts_[entry * planes_];
    painted = &painted_[entry * planes_];
    return alphas_[entry];
  }

 private:
  // Components (and the returned alpha) of the gradient at `t`.
  static float interpolate(const pdf::Gradient& g, float t, std::size_t n, std::vector<float>& out) {
    const std::size_t stops = g.offsets.size();
    if (!stops || g.components.size() < stops * n) {
      std::fill(out.begin(), out.end(), 0.0f);
      return 1;
    }
    std::size_t hi = 0;
    while (hi < stops && g.offsets[hi] < t) ++hi;
    const std::size_t lo = hi == 0 ? 0 : hi - 1;
    hi = std::min(hi, stops - 1);
    const float span = g.offsets[hi] - g.offsets[lo];
    const float f = span > 0 ? std::clamp((t - g.offsets[lo]) / span, 0.0f, 1.0f) : 0.0f;
    for (std::size_t c = 0; c < n; ++c)
      out[c] = g.components[lo * n + c] + f * (g.components[hi * n + c] - g.components[lo * n + c]);
    if (g.alphas.size() < stops) return 1;
    return g.alphas[lo] + f * (g.alphas[hi] - g.alphas[lo]);
  }

  std::size_t planes_;
  AffineTransform pixel_to_local_;
  AffineTransform local_to_gradient_;
  const pdf::Gradient* gradient_;
  std::vector<float> amounts_;
  std::vector<std::uint8_t> painted_;
  std::vector<float> alphas_;
};

struct Layer final {
  PixelRect rect;
  bool root{}, knockout{};
  double opacity{1};
  BlendMode blend{BlendMode::normal};
  std::vector<float> value, alpha;  // planes * area; the root's alpha is 1 and not stored.

  [[nodiscard]] std::size_t index(std::size_t plane, int x, int y) const noexcept {
    return plane * rect.area() + static_cast<std::size_t>(y - rect.y0) * rect.width() +
           static_cast<std::size_t>(x - rect.x0);
  }
};

struct Clip final {
  PixelRect rect;
  std::vector<std::uint8_t> alpha;  // rect.area()
};

// Composites one colorant of a source over `layer` at index `k`.
void composite(Layer& layer, std::size_t k, float coverage, float alpha, float source, BlendMode mode) {
  float& p = layer.value[k];
  if (layer.knockout) {
    // Knockout: the source replaces earlier group content by its shape.
    float& a = layer.alpha[k];
    p = (1 - coverage) * p + coverage * alpha * source;
    a = (1 - coverage) * a + coverage * alpha;
    return;
  }
  const float as = coverage * alpha;
  if (as <= 0) return;
  const float ab = layer.root ? 1.0f : layer.alpha[k];
  const float ar = as + ab - as * ab;
  float result = as * source + (1 - as) * p;
  if (mode != BlendMode::normal && ab > 0) {
    const float backdrop = 1 - p / ab, color = 1 - source;
    const float additive = as * color * (1 - ab) + (ab - p) * (1 - as) +
                           as * ab * blend_channel(mode, backdrop, color);
    result = ar - additive;
  }
  p = std::clamp(result, 0.0f, ar);
  if (!layer.root) layer.alpha[k] = ar;
}

class PlateRenderer final {
 public:
  PlateRenderer(const pdf::PagePlan& page, const SeparationColor& color, double ppp,
                const PdfCoverageRasterizer& coverage, std::stop_token stop)
      : page_(page), color_(color), coverage_(coverage), stop_(std::move(stop)),
        scale_{ppp, 0, 0, ppp, 0, 0} {
    const double w = std::ceil(page.media_width_pt * ppp - 1e-6), h = std::ceil(page.media_height_pt * ppp - 1e-6);
    if (!(ppp > 0) || !(w >= 1) || !(h >= 1) || w * h > static_cast<double>(kSeparationPixelLimit))
      throw std::runtime_error("The separation preview resolution is out of range");
    result_.width = static_cast<std::uint32_t>(w);
    result_.height = static_cast<std::uint32_t>(h);
    result_.pixels_per_point = ppp;
  }

  SeparationPlates run() {
    collect_plates();
    planes_ = result_.plates.size();
    amounts_.resize(planes_);
    painted_.resize(planes_);
    collect_group_bounds();
    Layer root;
    root.rect = full();
    root.root = true;
    root.value.assign(planes_ * root.rect.area(), 0.0f);
    layers_.push_back(std::move(root));
    for (std::size_t i = 0; i < page_.ops.size(); ++i) {
      if ((i & 31) == 0 && stop_.stop_requested()) throw std::runtime_error("Separation preview cancelled");
      std::visit([&](const auto& op) {
        using T = std::decay_t<decltype(op)>;
        if constexpr (std::is_same_v<T, pdf::PathOp>) path(op);
        else if constexpr (std::is_same_v<T, pdf::ImageOp>) image(op);
        else if constexpr (std::is_same_v<T, pdf::MaskedPaintOp>) masked(op);
        else if constexpr (std::is_same_v<T, pdf::BeginClipOp>) begin_clip(op);
        else if constexpr (std::is_same_v<T, pdf::EndClipOp>) end_clip();
        else if constexpr (std::is_same_v<T, pdf::BeginGroupOp>) begin_group(i, op);
        else end_group();
      }, page_.ops[i]);
    }
    while (layers_.size() > 1) end_group();
    const auto& base = layers_.front();
    const std::size_t area = base.rect.area();
    for (std::size_t plane = 0; plane < planes_; ++plane) {
      auto& tint = result_.plates[plane].tint;
      tint.resize(area);
      for (std::size_t i = 0; i < area; ++i)
        tint[i] = static_cast<std::uint8_t>(std::lround(std::clamp(base.value[plane * area + i], 0.0f, 1.0f) * 255.0f));
    }
    return std::move(result_);
  }

 private:
  [[nodiscard]] PixelRect full() const {
    return {0, 0, static_cast<int>(result_.width), static_cast<int>(result_.height)};
  }
  [[nodiscard]] AffineTransform to_pixels(const AffineTransform& to_page) const {
    return core::compose(scale_, to_page);
  }

  void note(std::string text) {
    if (std::ranges::find(result_.approximations, text) == result_.approximations.end())
      result_.approximations.push_back(std::move(text));
  }

  [[nodiscard]] BlendMode blend_of(BlendMode mode) {
    if (mode == BlendMode::normal || mode == BlendMode::pass_through) return BlendMode::normal;
    if (!separable(mode)) {
      note("Hue, Saturation, Color and Luminosity blending is previewed as Normal.");
      return BlendMode::normal;
    }
    if (layers_.size() > 1) note("Blending inside transparency groups is previewed against an isolated group.");
    return mode;
  }

  void collect_plates() {
    for (std::size_t i = 0; i < kProcess; ++i) {
      SeparationPlate plate;
      plate.name = kProcessNames[i];
      plate.process = true;
      plate.appearance_cmyk[i] = 1;
      result_.plates.push_back(std::move(plate));
    }
    const auto add = [&](const pdf::InkSpace& space) {
      if (space.kind != pdf::InkSpace::Kind::colorants) return;
      for (const auto& colorant : space.colorants) {
        const bool known = std::ranges::any_of(result_.plates, [&](const auto& p) { return p.name == colorant.name; });
        if (known) continue;
        SeparationPlate plate;
        plate.name = colorant.name;
        plate.appearance_cmyk = colorant.alternate_cmyk;
        result_.plates.push_back(std::move(plate));
      }
    };
    for (const auto& op : page_.ops) {
      if (const auto* p = std::get_if<pdf::PathOp>(&op)) add(p->paint.space);
      else if (const auto* m = std::get_if<pdf::MaskedPaintOp>(&op)) add(m->paint.space);
      else if (const auto* im = std::get_if<pdf::ImageOp>(&op)) add(im->image.space);
    }
  }

  // Pixel bounds of every group's content, so group layers hold only that area.
  void collect_group_bounds() {
    group_bounds_.assign(page_.ops.size(), {});
    std::vector<std::size_t> open;
    const auto add = [&](PixelRect bounds) {
      if (!open.empty()) group_bounds_[open.back()] = unite(group_bounds_[open.back()], bounds);
    };
    for (std::size_t i = 0; i < page_.ops.size(); ++i) {
      const auto& op = page_.ops[i];
      if (const auto* p = std::get_if<pdf::PathOp>(&op)) {
        if (!p->path) continue;
        const auto t = to_pixels(p->to_page);
        double margin = 2;
        if (p->stroke) margin += p->stroke->width * std::max(1.0, p->stroke->miter_limit) * scale_of(t);
        add(bounds_of(path_bounds(*p->path), t, margin));
      } else if (const auto* im = std::get_if<pdf::ImageOp>(&op)) {
        add(bounds_of(im->destination, to_pixels(im->to_page), 2));
      } else if (const auto* m = std::get_if<pdf::MaskedPaintOp>(&op)) {
        add(bounds_of(m->destination, to_pixels(m->to_page), 2));
      } else if (std::holds_alternative<pdf::BeginGroupOp>(op)) {
        open.push_back(i);
      } else if (std::holds_alternative<pdf::EndGroupOp>(op) && !open.empty()) {
        const auto bounds = group_bounds_[open.back()];
        open.pop_back();
        add(bounds);
      }
    }
  }

  // Composites a source over `area` of the top layer. `sample(x, y, coverage, alpha,
  // amounts, painted)` describes the source at one pixel; false skips the pixel.
  template <class Sample>
  void fill(PixelRect area, BlendMode mode, Sample&& sample) {
    auto& layer = layers_.back();
    const Clip* clip = clips_.empty() ? nullptr : &clips_.back();
    area = intersect(area, layer.rect);
    if (clip) area = intersect(area, clip->rect);
    for (int y = area.y0; y < area.y1; ++y) {
      for (int x = area.x0; x < area.x1; ++x) {
        float coverage = 1, alpha = 1;
        const float* amounts = nullptr;
        const std::uint8_t* painted = nullptr;
        if (!sample(x, y, coverage, alpha, amounts, painted)) continue;
        if (clip) {
          const auto c = clip->alpha[static_cast<std::size_t>(y - clip->rect.y0) * clip->rect.width() +
                                     static_cast<std::size_t>(x - clip->rect.x0)];
          coverage *= static_cast<float>(c) / 255.0f;
        }
        if (coverage <= 0) continue;
        for (std::size_t plane = 0; plane < planes_; ++plane)
          if (painted[plane]) composite(layer, layer.index(plane, x, y), coverage, alpha, amounts[plane], mode);
      }
    }
  }

  void path(const pdf::PathOp& op) {
    if (!op.path) return;
    const auto t = to_pixels(op.to_page);
    const auto inverse = core::inverse(t);
    if (!inverse) return;
    const auto mask = coverage_(*op.path, op.stroke ? &*op.stroke : nullptr, t, result_.width, result_.height);
    if (mask.alpha.empty()) return;
    const InkMapping mapping(op.paint.space, result_.plates, color_);
    const PaintSampler paint(op.paint, mapping, planes_, *inverse);
    const PixelRect area{mask.x, mask.y, mask.x + static_cast<int>(mask.width), mask.y + static_cast<int>(mask.height)};
    fill(area, blend_of(op.paint.blend), [&](int x, int y, float& coverage, float& alpha, const float*& amounts,
                                              const std::uint8_t*& painted) {
      const auto c = mask.alpha[static_cast<std::size_t>(y - mask.y) * mask.width + static_cast<std::size_t>(x - mask.x)];
      if (!c) return false;
      coverage = static_cast<float>(c) / 255.0f;
      alpha = paint.sample(x + 0.5, y + 0.5, amounts, painted);
      return true;
    });
  }

  // Image-space sample under pixel (x, y), or nullopt outside the destination.
  static std::optional<std::size_t> image_pixel(const AffineTransform& inverse, core::Rect destination,
                                                std::uint32_t width, std::uint32_t height, int x, int y) {
    const auto local = core::transform_point(inverse, {x + 0.5, y + 0.5});
    const double u = (local.x - destination.x) / destination.width * width;
    const double v = (local.y - destination.y) / destination.height * height;
    if (!(u >= 0) || !(v >= 0) || u >= width || v >= height) return std::nullopt;
    return static_cast<std::size_t>(v) * width + static_cast<std::size_t>(u);
  }

  void image(const pdf::ImageOp& op) {
    const auto& im = op.image;
    const std::size_t n = im.space.components();
    const std::size_t depth = im.bits == 16 ? 2 : 1;
    const std::size_t pixels = static_cast<std::size_t>(im.width) * im.height;
    if (!im.samples || !pixels || !n || op.destination.empty() || im.samples->size() < pixels * n * depth) return;
    if (im.alpha && im.alpha->size() < pixels) return;
    const auto t = to_pixels(op.to_page);
    const auto inverse = core::inverse(t);
    if (!inverse) return;
    const InkMapping mapping(im.space, result_.plates, color_);
    std::vector<float> components(n);
    const auto& samples = *im.samples;
    const float alpha_scale = static_cast<float>(std::clamp(op.alpha, 0.0, 1.0));
    fill(bounds_of(op.destination, t, 1), blend_of(op.blend),
         [&](int x, int y, float& coverage, float& alpha, const float*& amounts, const std::uint8_t*& painted) {
           const auto pixel = image_pixel(*inverse, op.destination, im.width, im.height, x, y);
           if (!pixel) return false;
           for (std::size_t c = 0; c < n; ++c) {
             const std::size_t at = (*pixel * n + c) * depth;
             components[c] = depth == 2
                 ? static_cast<float>((samples[at] << 8) | samples[at + 1]) / 65535.0f
                 : static_cast<float>(samples[at]) / 255.0f;
           }
           mapping.resolve(components.data(), false, amounts_.data(), painted_.data());
           coverage = 1;
           alpha = alpha_scale * (im.alpha ? static_cast<float>((*im.alpha)[*pixel]) / 255.0f : 1.0f);
           amounts = amounts_.data();
           painted = painted_.data();
           return alpha > 0;
         });
  }

  void masked(const pdf::MaskedPaintOp& op) {
    const std::size_t pixels = static_cast<std::size_t>(op.width) * op.height;
    if (!op.coverage || !pixels || op.coverage->size() < pixels || op.destination.empty()) return;
    const auto t = to_pixels(op.to_page);
    const auto inverse = core::inverse(t);
    if (!inverse) return;
    const InkMapping mapping(op.paint.space, result_.plates, color_);
    const PaintSampler paint(op.paint, mapping, planes_, *inverse);
    const auto& mask = *op.coverage;
    fill(bounds_of(op.destination, t, 1), blend_of(op.paint.blend),
         [&](int x, int y, float& coverage, float& alpha, const float*& amounts, const std::uint8_t*& painted) {
           const auto pixel = image_pixel(*inverse, op.destination, op.width, op.height, x, y);
           if (!pixel || !mask[*pixel]) return false;
           coverage = static_cast<float>(mask[*pixel]) / 255.0f;
           alpha = paint.sample(x + 0.5, y + 0.5, amounts, painted);
           return true;
         });
  }

  void begin_clip(const pdf::BeginClipOp& op) {
    Clip clip;
    if (clips_.empty()) {
      clip.rect = full();
      clip.alpha.assign(clip.rect.area(), 255);
    } else {
      clip = clips_.back();
    }
    for (const auto& clip_path : op.paths) {
      if (!clip_path.path || clip.rect.empty()) continue;
      const auto mask = coverage_(*clip_path.path, nullptr, to_pixels(clip_path.to_page), result_.width,
                                  result_.height);
      const PixelRect area{mask.x, mask.y, mask.x + static_cast<int>(mask.width), mask.y + static_cast<int>(mask.height)};
      const auto rect = intersect(clip.rect, area);
      Clip next;
      next.rect = rect;
      next.alpha.resize(rect.area());
      for (int y = rect.y0; y < rect.y1; ++y)
        for (int x = rect.x0; x < rect.x1; ++x) {
          const auto previous = clip.alpha[static_cast<std::size_t>(y - clip.rect.y0) * clip.rect.width() +
                                           static_cast<std::size_t>(x - clip.rect.x0)];
          const auto own = mask.alpha[static_cast<std::size_t>(y - mask.y) * mask.width +
                                      static_cast<std::size_t>(x - mask.x)];
          next.alpha[static_cast<std::size_t>(y - rect.y0) * rect.width() + static_cast<std::size_t>(x - rect.x0)] =
              static_cast<std::uint8_t>((previous * own + 127) / 255);
        }
      clip = std::move(next);
    }
    clips_.push_back(std::move(clip));
  }

  void end_clip() {
    if (!clips_.empty()) clips_.pop_back();
  }

  void begin_group(std::size_t index, const pdf::BeginGroupOp& op) {
    Layer layer;
    layer.rect = intersect(group_bounds_[index], layers_.back().rect);
    if (!clips_.empty()) layer.rect = intersect(layer.rect, clips_.back().rect);
    if (layer.rect.empty()) layer.rect = {};
    layer.knockout = op.knockout;
    layer.opacity = std::clamp(op.opacity, 0.0, 1.0);
    layer.blend = blend_of(op.blend);
    layer.value.assign(planes_ * layer.rect.area(), 0.0f);
    layer.alpha.assign(planes_ * layer.rect.area(), 0.0f);
    layers_.push_back(std::move(layer));
  }

  void end_group() {
    if (layers_.size() < 2) return;
    const Layer group = std::move(layers_.back());
    layers_.pop_back();
    auto& parent = layers_.back();
    const auto area = intersect(group.rect, parent.rect);
    const auto opacity = static_cast<float>(group.opacity);
    for (std::size_t plane = 0; plane < planes_; ++plane)
      for (int y = area.y0; y < area.y1; ++y)
        for (int x = area.x0; x < area.x1; ++x) {
          const auto k = group.index(plane, x, y);
          const float a = group.alpha[k];
          if (a <= 0) continue;
          composite(parent, parent.index(plane, x, y), 1.0f, opacity * a, group.value[k] / a, group.blend);
        }
  }

  const pdf::PagePlan& page_;
  const SeparationColor& color_;
  const PdfCoverageRasterizer& coverage_;
  std::stop_token stop_;
  AffineTransform scale_;
  SeparationPlates result_;
  std::size_t planes_{};
  std::vector<float> amounts_;
  std::vector<std::uint8_t> painted_;
  std::vector<PixelRect> group_bounds_;
  std::vector<Layer> layers_;
  std::vector<Clip> clips_;
};

}  // namespace

SeparationPlates render_pdf_separations(const pdf::PagePlan& page, const SeparationColor& color,
                                        double pixels_per_point, const PdfCoverageRasterizer& coverage,
                                        std::stop_token stop) {
  if (!coverage) throw std::runtime_error("The separation preview needs a coverage rasterizer");
  return PlateRenderer(page, color, pixels_per_point, coverage, std::move(stop)).run();
}

std::vector<float> separation_inks_at(const SeparationPlates& plates, core::Point page_pt) {
  const double x = std::floor(page_pt.x * plates.pixels_per_point);
  const double y = std::floor(page_pt.y * plates.pixels_per_point);
  if (!(x >= 0) || !(y >= 0) || x >= plates.width || y >= plates.height) return {};
  const auto pixel = static_cast<std::size_t>(y) * plates.width + static_cast<std::size_t>(x);
  std::vector<float> inks;
  inks.reserve(plates.plates.size());
  for (const auto& plate : plates.plates)
    inks.push_back(pixel < plate.tint.size() ? static_cast<float>(plate.tint[pixel]) / 255.0f : 0.0f);
  return inks;
}

}  // namespace vecto::application
