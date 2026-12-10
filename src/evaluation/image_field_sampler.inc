// Prepared once per evaluation; no codec, disk or GPU work in the sampler.
struct PreparedImageField final {
  std::shared_ptr<const ImagePixels> pixels;
  std::shared_ptr<const PaintRaster> paint;
  AffineTransform owner_to_image;
  Rect bounds;
  bool depth{};  // Pixels hold a Depth (AI) value directly, not a color.
};
PreparedImageField prepare_image_field(const EvalContext& eval, const Document& document,
    AffineTransform owner_inverse, const FieldIntent& field, double frame) {
  PreparedImageField result;
  if (!field.image_reference) return result;
  const auto& source = *field.image_reference;
  const auto world = document.world_matrix(source);
  const auto owner_world = inverse(owner_inverse);
  const auto image_inverse = world ? inverse(*world) : std::nullopt;
  if (!image_inverse || !owner_world) return result;
  result.owner_to_image = compose(*image_inverse, *owner_world);
  if (field.kind == FieldKind::depth_ai) {
    const auto* image = document.raster.find_image(source);
    if (!image || !eval.depth_ai) return result;
    result.bounds = {-image->width / 2, -image->height / 2, image->width, image->height};
    result.depth = true;
    double seconds{};
    if (image->video) {
      const auto* board = document.owning_artboard(image->id);
      const double fps = board ? board->timeline.fps : document.timeline().fps;
      const auto sample = fps > 0 ? video_time_sample(document, *image, frame / fps) : std::nullopt;
      if (!sample) return result;
      seconds = sample->source;
    }
    result.pixels = eval.depth_ai(*image, depth_ai_analysis_key(*image, field.depth_ai_model), seconds);
    return result;
  }
  if (const auto* image = document.raster.find_image(source); image && eval.images) {
    result.pixels = eval.images(*image);
    result.bounds = {-image->width / 2, -image->height / 2, image->width, image->height};
  } else if (const auto* paint = document.raster.find_paint_layer(source)) {
    result.paint = std::make_shared<const PaintRaster>(PaintRaster{paint->density, paint->format, paint->tiles, paint->resampling, {}});
  } else if (const auto* group = document.find_group(source); group && group->drawing_sheet && eval.drawings) {
    result.pixels = eval.drawings(document, source, frame, result.bounds);
    result.owner_to_image = *owner_world;  // Captures use document-space bounds.
  }
  return result;
}
std::array<double, 4> sample_image_field_paint(const PaintRaster& paint, Point local) noexcept {
  const double x = local.x * paint.density - .5, y = local.y * paint.density - .5;
  constexpr double limit = double(kPaintTileCoordinateLimit) * kPaintTileSize;
  if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) >= limit || std::abs(y) >= limit) return {};
  const auto x0 = static_cast<std::int64_t>(std::floor(x)), y0 = static_cast<std::int64_t>(std::floor(y));
  const auto at = [&](std::int64_t px, std::int64_t py) -> PaintPixel {
    const auto tx = static_cast<std::int32_t>(std::floor(double(px) / kPaintTileSize));
    const auto ty = static_cast<std::int32_t>(std::floor(double(py) / kPaintTileSize));
    const auto found = paint.tiles.find({tx, ty});
    if (found == paint.tiles.end() || !found->second) return {};
    return found->second->pixel(std::size_t(py - std::int64_t(ty) * kPaintTileSize) * kPaintTileSize +
        std::size_t(px - std::int64_t(tx) * kPaintTileSize));
  };
  const auto a = at(x0, y0), b = at(x0 + 1, y0), c = at(x0, y0 + 1), d = at(x0 + 1, y0 + 1);
  std::array<double, 4> rgba{};
  for (unsigned channel = 0; channel < 4; ++channel)
    rgba[channel] = std::lerp(std::lerp(double(a[channel]), double(b[channel]), x - double(x0)),
        std::lerp(double(c[channel]), double(d[channel]), x - double(x0)), y - double(y0));
  return rgba;
}
double sample_image_field(const PreparedImageField& image, ImageFieldChannel channel,
                          Point position, const ColorRangeFieldSettings* range = nullptr) noexcept {
  // Negative is the shared Field sentinel: no influence even after remapping.
  const auto local = transform_point(image.owner_to_image, position);
  std::array<double, 4> rgba{};
  if (image.paint) rgba = sample_image_field_paint(*image.paint, local);
  else {
    if (!image.pixels || image.bounds.width <= 0 || image.bounds.height <= 0) return -1.0;
    const auto& pixels = *image.pixels;
    if (!has_cpu_pixels(pixels)) return -1.0;
    const auto* compact = compact_pixels(pixels);  // A render pass held at its own channel count.
    const double u = (local.x - image.bounds.x) / image.bounds.width, v = (local.y - image.bounds.y) / image.bounds.height;
    if (!std::isfinite(u) || !std::isfinite(v) || u < 0 || u > 1 || v < 0 || v > 1)
      return -1.0;
    const double x = std::clamp(u * pixels.width - 0.5, 0.0, double(pixels.width - 1));
    const double y = std::clamp(v * pixels.height - 0.5, 0.0, double(pixels.height - 1));
    const auto x0 = static_cast<std::uint32_t>(x), y0 = static_cast<std::uint32_t>(y);
    const auto x1 = std::min(x0 + 1, pixels.width - 1), y1 = std::min(y0 + 1, pixels.height - 1);
    const auto texel = [&](unsigned px, unsigned py) {
      const auto index = static_cast<std::size_t>(py) * pixels.width + px;
      return compact ? compact->pixel(index) : pixels.half_rgba[index];
    };
    const std::array<HalfPixel, 4> corners{texel(x0, y0), texel(x1, y0), texel(x0, y1), texel(x1, y1)};
    for (unsigned c = 0; c < 4; ++c) {
      const auto at = [&](std::size_t corner) {
        const double value = half_to_float(corners[corner][c]);
        return std::isfinite(value) ? value : 0.0;
      };
      rgba[c] = std::lerp(std::lerp(at(0), at(1), x - x0), std::lerp(at(2), at(3), x - x0), y - y0);
    }
  }
  const double alpha = clamp01(rgba[3]);
  if (alpha <= 1e-8) return -1.0;
  if (image.depth) return clamp01(rgba[0]);
  if (range) return sample_color_range_field(*range, {rgba[0] / alpha, rgba[1] / alpha, rgba[2] / alpha}, alpha);
  if (channel == ImageFieldChannel::alpha) return alpha;
  const auto encoded = [&](double premultiplied) {
    const double linear = clamp01(premultiplied / alpha);
    return linear <= 0.0031308 ? 12.92 * linear : 1.055 * std::pow(linear, 1.0 / 2.4) - 0.055;
  };
  const double r = encoded(rgba[0]), g = encoded(rgba[1]), b = encoded(rgba[2]);
  return image_channel_value(channel,r,g,b,alpha);
}
