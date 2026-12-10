#include "pdf_export_internal.hpp"
#include "vecto/core/compact_image_pixels.hpp"
#include "vecto/core/particle_output.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

// PDF page compiler (docs/features/pdf-export.md section 4.3): classifies each
// evaluated item and compositing scope as native PDF vector paint, image or a
// bounded Final-quality raster fallback, and records preflight findings.
namespace vecto::application::pdf_detail {

std::shared_ptr<const CanonicalPath> rect_path(Rect r) {
  auto path = std::make_shared<CanonicalPath>();
  const auto add = [&](PathVerb verb, Point p) {
    PathElement e;
    e.verb = verb;
    e.points[0] = p;
    path->elements.push_back(e);
  };
  add(PathVerb::move, {r.x, r.y});
  add(PathVerb::line, {r.x + r.width, r.y});
  add(PathVerb::line, {r.x + r.width, r.y + r.height});
  add(PathVerb::line, {r.x, r.y + r.height});
  add(PathVerb::close, {});
  path->bounds = r;
  return path;
}

bool pdf_blend(BlendMode value) noexcept {
  return value == BlendMode::pass_through || !svg_detail::blend(value).empty();
}

PageCompiler::PageCompiler(const EvaluatedScene& scene, const PdfPageSettings& page,
                           const PdfColorSetup& setup, const PdfRasterizer& rasterizer,
                           const PdfFillRasterizer& fill, std::vector<PdfFinding>& findings,
                           PdfPageStats& stats, std::stop_token stop)
    : scene_(scene), page_(page), setup_(setup), rasterizer_(rasterizer), fill_rasterizer_(fill),
      findings_(findings), stats_(stats), stop_(stop) {}

void PageCompiler::check() const {
  if (stop_.stop_requested()) throw std::runtime_error("PDF export cancelled");
}

void PageCompiler::finding(PdfFinding::Severity severity, std::string message) {
  findings_.push_back({severity, std::move(message), page_.name});
}

ScopePlan PageCompiler::plan(std::size_t begin, std::size_t end, std::size_t& cursor,
                             std::optional<std::size_t> scope, bool root) {
  ScopePlan p;
  p.begin = begin; p.end = end; p.scope = scope; p.scope_begin = cursor; p.root = root;
  for (auto index = begin; index < end;) {
    while (cursor < scene_.paint_scopes.size() && scene_.paint_scopes[cursor].begin < index) ++cursor;
    if (cursor < scene_.paint_scopes.size() && scene_.paint_scopes[cursor].begin == index &&
        scene_.paint_scopes[cursor].end <= end) {
      const auto current = cursor++;
      const auto& s = scene_.paint_scopes[current];
      p.children.push_back(plan(index, s.end, cursor, current, false));
      index = s.end;
    } else {
      const auto& item = scene_.items[index];
      ScopePlan child;
      child.begin = index; child.end = index + 1; child.scope_begin = child.scope_end = cursor;
      // Content without a native PDF form (Paint Layers, warped or retimed
      // images, particles, spatial cards) is never dropped: it rasterizes.
      child.raster = !svg_detail::supported(item) || item.particle_batch || item.paint_raster ||
          item.raster_warp || item.video_retime || item.data_field || item.spatial_card || item.particle_pose ||
          (item.paint_visible && !item.path && !item.image_pixels);
      child.backdrop = std::ranges::any_of(item.appearance_program, [](const auto& e) {
        return !pdf_blend(e.blend_mode);
      });
      if (item.continuous_blend_owner) {
        while (child.end < end && scene_.items[child.end].continuous_blend_owner == item.continuous_blend_owner)
          ++child.end;
        child.raster = true;
      }
      index = child.end;
      p.children.push_back(std::move(child));
    }
  }
  p.scope_end = cursor;
  const bool child_backdrop = std::ranges::any_of(p.children, [](const auto& c) { return c.backdrop; });
  const auto* s = scope ? &scene_.paint_scopes[*scope] : nullptr;
  const bool isolated = root || (s && (s->filter_layer || s->opacity != 1 ||
                                       s->blend_mode != BlendMode::pass_through));
  // Filter layers and repeated Pattern output are embedded as rasters.
  p.raster = (s && (s->filter_layer || s->pattern)) || (child_backdrop && isolated);
  p.backdrop = (s && !pdf_blend(s->blend_mode)) || (child_backdrop && !isolated);
  return p;
}

bool PageCompiler::range_protected(std::size_t begin, std::size_t end, const Rect* within) const {
  if (!pdf_print_policy(setup_.settings)) return false;
  const auto protects = [&](Color c) { return protected_color(c, setup_); };
  for (auto i = begin; i < end; ++i) {
    const auto& item = scene_.items[i];
    if (within) {
      const auto b = item.visual_bounds;
      if (b.x >= within->x + within->width || b.x + b.width <= within->x ||
          b.y >= within->y + within->height || b.y + b.height <= within->y) continue;
    }
    if (protects(item.color)) return true;
    for (const auto& e : item.appearance_program) {
      if (protects(e.color)) return true;
      for (const auto& stop : e.material.stops)
        if (protects(stop.color)) return true;
    }
  }
  return false;
}

void PageCompiler::place_raster(pdf::Image image, Rect bounds) {
  pdf::ImageOp op;
  op.image = std::move(image);
  op.destination = bounds;
  op.to_page = page_from_world_;
  plan_.ops.push_back(std::move(op));
}

void PageCompiler::raster(const ScopePlan& p) {
  if (!rasterizer_) throw std::runtime_error("This PDF requires the production raster renderer");
  const auto page = scene_.artboard_bounds;
  Rect bounds = page;
  if (!p.root) {
    bounds = p.scope ? scene_.paint_scopes[*p.scope].visual_bounds : scene_.items[p.begin].visual_bounds;
    for (auto i = p.begin; i < p.end; ++i) {
      const auto b = scene_.items[i].visual_bounds;
      const double right = std::max(bounds.x + bounds.width, b.x + b.width);
      const double bottom = std::max(bounds.y + bounds.height, b.y + b.height);
      bounds.x = std::min(bounds.x, b.x); bounds.y = std::min(bounds.y, b.y);
      bounds.width = right - bounds.x; bounds.height = bottom - bounds.y;
    }
  }
  const double s = raster_scale_;
  const double x = std::max(page.x, std::floor(bounds.x * s - 2) / s);
  const double y = std::max(page.y, std::floor(bounds.y * s - 2) / s);
  const double right = std::min(page.x + page.width, std::ceil((bounds.x + bounds.width) * s + 2) / s);
  const double bottom = std::min(page.y + page.height, std::ceil((bounds.y + bounds.height) * s + 2) / s);
  bounds = {x, y, right - x, bottom - y};
  if (bounds.width <= 0 || bounds.height <= 0) return;
  if (range_protected(p.begin, p.end)) {
    if (!setup_.settings.allow_process_conversion) {
      finding(PdfFinding::Severity::blocker,
              "A rasterized effect scope contains named inks or preserved CMYK. Its effect cannot "
              "keep those plates; enable Allow process conversion or remove the effect.");
    } else {
      ++stats_.process_conversions;
      finding(PdfFinding::Severity::warning,
              "A rasterized effect scope converts its named inks/preserved CMYK to process color.");
    }
  }
  // Vecto composites Normal coverage in linear light; PDF viewers blend in the
  // page group's encoded space and many ignore a linear group color space. A
  // raster drawn directly on the page therefore carries its own composite over
  // the content beneath it and white paper, with a hard coverage mask, so every
  // viewer shows Vecto's pixels. Inside a transparency group the group still
  // composites, so the scope keeps its soft alpha.
  const bool flatten = open_groups_ == 0;
  if (flatten && !p.root && range_protected(0, p.begin, &bounds)) {
    if (!setup_.settings.allow_process_conversion) {
      finding(PdfFinding::Severity::blocker,
              "A rasterized effect lies over named inks or preserved CMYK. Flattening its transparency "
              "cannot keep those plates; enable Allow process conversion or move the effect.");
    } else {
      ++stats_.process_conversions;
      finding(PdfFinding::Severity::warning,
              "Named inks/preserved CMYK beneath a rasterized effect become process color where it covers them.");
    }
  }
  const auto first = p.scope && (scene_.paint_scopes[*p.scope].filter_layer || scene_.paint_scopes[*p.scope].pattern)
      ? *p.scope : p.scope_begin;
  // Print policies never paint the artboard background (paper is the substrate).
  const auto isolated = range_scene(p.begin, p.end, first, p.scope_end, p.root && page_.board_background);
  std::optional<EvaluatedScene> beneath;
  if (flatten && !p.root) beneath = range_scene(0, p.end, 0, p.scope_end, page_.board_background);
  // Bounded tiles keep each Final raster within the renderer's surface budget.
  constexpr double kTile = 4096;
  const double width_px = std::round(bounds.width * s), height_px = std::round(bounds.height * s);
  if (width_px * height_px > 256.0 * 1024 * 1024)
    throw std::runtime_error("PDF raster fallback exceeds 256 Mi pixels; lower Raster PPI");
  for (double ty = 0; ty < height_px; ty += kTile)
    for (double tx = 0; tx < width_px; tx += kTile) {
      check();
      const Rect tile{bounds.x + tx / s, bounds.y + ty / s, std::min(kTile, width_px - tx) / s,
                      std::min(kTile, height_px - ty) / s};
      auto pixels = rasterizer_(isolated, tile, s, stop_);
      check();
      if (!flatten) {
        place_raster(rgb_image(pixels.width, pixels.height, pixels.rgba, setup_), tile);
        continue;
      }
      const auto composite = beneath ? rasterizer_(*beneath, tile, s, stop_) : PdfRaster{};
      check();
      if (beneath && composite.rgba.size() != pixels.rgba.size())
        throw std::runtime_error("PDF raster backdrop does not match its scope tile");
      auto mask = std::make_shared<std::vector<std::uint8_t>>(pixels.rgba.size());
      bool masked = false;
      for (std::size_t i = 0; i < pixels.rgba.size(); ++i) {
        auto& px = pixels.rgba[i];
        // Coverage that rounds to zero in 8 bits leaves the vector backdrop visible.
        (*mask)[i] = px[3] * 255.0F < .5F ? 0 : 255;
        masked |= !(*mask)[i];
        // Every pixel keeps the composite color, so viewer filtering at the
        // mask edge never mixes in a hidden color.
        const auto c = beneath ? composite.rgba[i] : px;
        const float paper = 1.0F - std::clamp(c[3], 0.0F, 1.0F);
        px = {c[0] + paper, c[1] + paper, c[2] + paper, 1.0F};
      }
      auto image = rgb_image(pixels.width, pixels.height, pixels.rgba, setup_);
      if (masked) image.alpha = std::move(mask);
      place_raster(std::move(image), tile);
    }
  ++stats_.raster_scopes;
}

EvaluatedScene PageCompiler::range_scene(std::size_t begin, std::size_t end, std::size_t first_scope,
                                         std::size_t scope_end, bool board) const {
  auto isolated = scene_;
  isolated.paint_identity = std::make_shared<const std::uint8_t>(0);
  isolated.items = std::vector<DrawItem>(scene_.items.begin() + begin, scene_.items.begin() + end);
  for (auto& item : isolated.items) item.composite_scopes.clear();
  isolated.paint_scopes.clear();
  for (auto i = first_scope; i < scene_.paint_scopes.size(); ++i) {
    auto scope = scene_.paint_scopes[i];
    if (scope.begin >= end) break;
    if (scope.begin < begin) continue;
    // Within a backdrop prefix, an enclosing wrapper (clip) applies to the part painted so far.
    if (scope.end > end) {
      if (begin != 0 || i >= scope_end || scope.filter_layer || scope.pattern) continue;
      scope.end = end;
    }
    scope.begin -= begin; scope.end -= begin;
    isolated.paint_scopes.push_back(std::move(scope));
  }
  if (!board) {
    isolated.artboards.front().color.alpha = 0;
    isolated.artboard_color.alpha = 0;
  }
  isolated.full_redraw = true;
  return isolated;
}

void PageCompiler::emit(const ScopePlan& p) {
  check();
  const auto* scope = p.scope ? &scene_.paint_scopes[*p.scope] : nullptr;
  const bool wrapper = scope && !scope->filter_layer;
  bool clip = false, group = false;
  if (wrapper) {
    pdf::BeginClipOp clips;
    if (scope->shape_clip) {
      for (const auto& c : scope->shape_clip->paths)
        if (c.path) clips.paths.push_back({c.path, compose(page_from_world_, compose(scope->clip_to_world, c.to_clip))});
    } else if (scope->clip) {
      clips.paths.push_back({rect_path(*scope->clip), compose(page_from_world_, scope->clip_to_world)});
    }
    if (!clips.paths.empty()) {
      plan_.ops.push_back(std::move(clips));
      clip = true;
    }
    if (scope->opacity != 1 || scope->blend_mode != BlendMode::pass_through) {
      pdf::BeginGroupOp g;
      g.opacity = scope->opacity;
      g.blend = scope->blend_mode == BlendMode::pass_through ? BlendMode::normal : scope->blend_mode;
      plan_.ops.push_back(g);
      group = true;
      ++open_groups_;
    }
  }
  if (p.raster) raster(p);
  else if (p.scope || p.root) for (const auto& child : p.children) emit(child);
  else item(scene_.items[p.begin]);
  if (group) {
    plan_.ops.push_back(pdf::EndGroupOp{});
    --open_groups_;
  }
  if (clip) plan_.ops.push_back(pdf::EndClipOp{});
}

void PageCompiler::item(const DrawItem& item) {
  if (!item.paint_visible) return;
  const auto to_page = compose(page_from_world_, svg_detail::item_transform(item));
  const bool clip = item.local_clip || item.local_clip_path;
  if (clip) {
    pdf::BeginClipOp clips;
    clips.paths.push_back({item.local_clip_path ? item.local_clip_path : rect_path(*item.local_clip), to_page});
    plan_.ops.push_back(std::move(clips));
  }
  if (item.image_pixels) {
    image_item(item);
  } else if (item.path) {
    if (item.appearance_resolved) {
      for (const auto& entry : item.appearance_program) {
        if (entry.kind == AppearanceEntryKind::fill && !entry.tag && entry.material.type == FillMaterialType::solid &&
            item.text_paint_plan && !item.text_paint_plan->batches.empty()) {
          for (const auto& batch : item.text_paint_plan->batches) if (batch.path) {
            auto colored = entry; colored.color = batch.color;
            painted_path(item, *batch.path, colored, batch.path);
            ++stats_.outlined_text_runs;
          }
        } else if (svg_detail::supported(entry)) {
          painted_path(item, *item.path, entry, item.path);
        } else {
          raster_fill(item, item.path, entry);
        }
      }
    } else {
      EvaluatedAppearanceEntry entry;
      entry.color = item.color;
      if (item.role == DrawRole::stroke && item.stroke) {
        entry.kind = AppearanceEntryKind::stroke;
        entry.stroke_width = item.stroke->width;
        entry.stroke_cap = item.stroke->cap;
      }
      painted_path(item, *item.path, entry, item.path);
    }
  }
  if (clip) plan_.ops.push_back(pdf::EndClipOp{});
}

void PageCompiler::image_item(const DrawItem& item) {
  const auto& pixels = *item.image_pixels;
  if (!has_cpu_pixels(pixels)) {
    finding(PdfFinding::Severity::blocker, "An image has no decoded pixels; it cannot be embedded.");
    return;
  }
  auto rgba = float_pixels(pixels);
  std::uint32_t width = pixels.width, height = pixels.height;
  const auto to_page = compose(page_from_world_, svg_detail::item_transform(item));
  // Effective resolution on the page (pixels per inch along the image's x axis).
  const double page_width = std::hypot(to_page.a, to_page.b) * item.local_bounds.width;
  const double ppi = page_width > 0 ? width / (page_width / 72.0) : 0;
  const double limit = setup_.settings.max_image_ppi;
  if (limit > 0 && ppi > limit) {
    // Box-filter RGB images above the limit (ICC RGB only; never a protected ink image).
    const double factor = limit / ppi;
    const auto w = std::max<std::uint32_t>(1, static_cast<std::uint32_t>(std::lround(width * factor)));
    const auto h = std::max<std::uint32_t>(1, static_cast<std::uint32_t>(std::lround(height * factor)));
    std::vector<std::array<float, 4>> reduced(static_cast<std::size_t>(w) * h);
    for (std::uint32_t y = 0; y < h; ++y) {
      check();
      const auto y0 = static_cast<std::size_t>(y) * height / h, y1 = std::max(y0 + 1, static_cast<std::size_t>(y + 1) * height / h);
      for (std::uint32_t x = 0; x < w; ++x) {
        const auto x0 = static_cast<std::size_t>(x) * width / w, x1 = std::max(x0 + 1, static_cast<std::size_t>(x + 1) * width / w);
        std::array<double, 4> sum{};
        for (auto sy = y0; sy < y1; ++sy)
          for (auto sx = x0; sx < x1; ++sx)
            for (int c = 0; c < 4; ++c) sum[c] += rgba[sy * width + sx][c];
        const double n = static_cast<double>((y1 - y0) * (x1 - x0));
        for (int c = 0; c < 4; ++c) reduced[static_cast<std::size_t>(y) * w + x][c] = static_cast<float>(sum[c] / n);
      }
    }
    finding(PdfFinding::Severity::notice, "An image was downsampled from " + std::to_string(static_cast<int>(ppi)) +
            " to " + std::to_string(static_cast<int>(limit)) + " ppi on the page.");
    rgba = std::move(reduced);
    width = w;
    height = h;
  }
  pdf::ImageOp op;
  op.image = rgb_image(width, height, rgba, setup_);
  op.image.interpolate = true;
  op.destination = item.local_bounds;
  op.to_page = to_page;
  plan_.ops.push_back(std::move(op));
  ++stats_.images;
}

void PageCompiler::raster_fill(const DrawItem& item, std::shared_ptr<const CanonicalPath> path,
                               const EvaluatedAppearanceEntry& entry) {
  if (!fill_rasterizer_) throw std::runtime_error("This PDF fill requires the production paint renderer");
  if (!path || path->bounds.empty()) return;
  if (protected_color(entry.color, setup_) || std::ranges::any_of(entry.material.stops,
          [&](const auto& s) { return protected_color(s.color, setup_); })) {
    if (!setup_.settings.allow_process_conversion)
      finding(PdfFinding::Severity::blocker, "A procedural fill uses named inks or preserved CMYK and can only be "
              "embedded as process color; enable Allow process conversion.");
    else ++stats_.process_conversions;
  }
  const auto t = svg_detail::item_transform(item);
  const double x = t.a * t.a + t.b * t.b, y = t.c * t.c + t.d * t.d, z = t.a * t.c + t.b * t.d;
  const double scale = raster_scale_ * std::sqrt((x + y + std::hypot(x - y, 2 * z)) * .5);
  if (!std::isfinite(scale) || scale <= 0) throw std::runtime_error("Invalid PDF fill raster scale");
  const auto b = path->bounds;
  const double left = std::floor(b.x * scale) - 2, top = std::floor(b.y * scale) - 2;
  const double width = std::ceil((b.x + b.width) * scale) + 2 - left;
  const double height = std::ceil((b.y + b.height) * scale) + 2 - top;
  if (!std::isfinite(width * height) || width < 1 || height < 1 || width * height > 16. * 1024 * 1024)
    throw std::runtime_error("PDF fill exceeds the 16 Mi-pixel limit; lower Raster PPI");
  const Rect region{left / scale, top / scale, width / scale, height / scale};
  const auto pixels = fill_rasterizer_(item, entry, region, scale, stop_);
  check();
  const auto to_page = compose(page_from_world_, t);
  pdf::BeginClipOp clips;
  clips.paths.push_back({path, to_page});
  plan_.ops.push_back(std::move(clips));
  pdf::ImageOp op;
  op.image = rgb_image(pixels.width, pixels.height, pixels.rgba, setup_);
  op.destination = region;
  op.to_page = to_page;
  op.alpha = entry.opacity * particle_paint_opacity(item);
  op.blend = entry.blend_mode;
  plan_.ops.push_back(std::move(op));
  plan_.ops.push_back(pdf::EndClipOp{});
  ++stats_.raster_fills;
}

pdf::PagePlan PageCompiler::run() {
  const auto& board = scene_.artboards.front();
  const double q = page_.points_per_unit;
  const auto media = scene_.artboard_bounds;
  page_from_world_ = {q, 0, 0, q, -media.x * q, -media.y * q};
  raster_scale_ = setup_.settings.raster_ppi / 72.0 * q;
  plan_.media_width_pt = media.width * q;
  plan_.media_height_pt = media.height * q;
  // Bottom-up boxes: TrimBox [Lq, Bq, (L+W)q, (B+H)q].
  const auto trim = page_.trim_world;
  const double left = trim.x - media.x, top = trim.y - media.y;
  const double bottom = media.y + media.height - (trim.y + trim.height);
  plan_.trim_box_pt = {left * q, bottom * q, trim.width * q, trim.height * q};
  if (left > 0 || top > 0 || bottom > 0 || media.x + media.width > trim.x + trim.width)
    plan_.bleed_box_pt = {0, 0, plan_.media_width_pt, plan_.media_height_pt};
  std::size_t cursor{};
  const auto root = plan(0, scene_.items.size(), cursor, {}, true);
  if (board.color.alpha > 0) {
    if (page_.board_background && !root.raster) {
      pdf::PathOp background;
      background.path = rect_path(media);
      background.to_page = page_from_world_;
      const auto resolved = resolve_color(board.color, setup_);
      background.paint.space = resolved.space;
      background.paint.components = resolved.components;
      background.paint.alpha = board.color.alpha;
      plan_.ops.push_back(std::move(background));
    } else if (pdf_print_policy(setup_.settings)) {
      finding(PdfFinding::Severity::notice,
              "The artboard background is not printed: print PDFs use the paper as substrate.");
    }
  }
  emit(root);
  // Named inks: one definition per exported colorant name, none reserved.
  std::vector<pdf::Colorant> colorants;
  const auto inspect = [&](const pdf::InkSpace& space) {
    for (const auto& c : space.colorants) {
      if (reserved_pdf_colorant_name(c.name)) {
        finding(PdfFinding::Severity::blocker, "The ink name \"" + c.name + "\" is reserved for process or "
                "registration plates in PDF; rename the Spot swatch.");
      } else if (const auto other = std::ranges::find(colorants, c.name, &pdf::Colorant::name); other == colorants.end()) {
        colorants.push_back(c);
      } else if (!(*other == c)) {
        finding(PdfFinding::Severity::blocker, "Two Spot swatches named \"" + c.name + "\" have different alternate "
                "colors; one exported ink cannot carry both. Rename one or make them identical.");
      }
    }
  };
  for (const auto& op : plan_.ops) {
    if (const auto* path = std::get_if<pdf::PathOp>(&op)) inspect(path->paint.space);
    else if (const auto* masked = std::get_if<pdf::MaskedPaintOp>(&op)) inspect(masked->paint.space);
  }
  stats_.ink_paints = colorants.size();
  if (thin_strokes_)
    finding(PdfFinding::Severity::warning, std::to_string(thin_strokes_) + " stroke(s) are thinner than " +
            std::to_string(setup_.settings.minimum_stroke_pt).substr(0, 4) + " pt on the page.");
  return std::move(plan_);
}

}  // namespace vecto::application::pdf_detail

namespace vecto::application {

bool reserved_pdf_colorant_name(std::string_view name) noexcept {
  return name.empty() || name == "Cyan" || name == "Magenta" || name == "Yellow" || name == "Black" ||
         name == "All" || name == "None";
}

pdf::PagePlan compile_pdf_page(const core::EvaluatedScene& scene, const PdfPageSettings& page,
                               const PdfColorSetup& setup, const PdfRasterizer& rasterizer,
                               const PdfFillRasterizer& fill, std::vector<PdfFinding>& findings,
                               PdfPageStats& stats, std::stop_token stop) {
  const core::CmykConversionScope cmyk_scope(scene.cmyk_converter, scene.ink_table);
  std::optional<core::BlendModeSpaceScope> blend_space_scope;
  if (scene.blend_mode_space) blend_space_scope.emplace(*scene.blend_mode_space);
  if (scene.artboards.size() != 1 || scene.quality != core::EvaluationQuality::final ||
      !std::isfinite(page.points_per_unit) || page.points_per_unit <= 0)
    throw std::runtime_error("PDF export requires one Final-quality artboard per page");
  if (scene.paint_scopes.empty()) {
    auto normalized = scene;
    svg_detail::expand_composite_scopes(normalized);
    return pdf_detail::PageCompiler(normalized, page, setup, rasterizer, fill, findings, stats, stop).run();
  }
  return pdf_detail::PageCompiler(scene, page, setup, rasterizer, fill, findings, stats, stop).run();
}

}  // namespace vecto::application
