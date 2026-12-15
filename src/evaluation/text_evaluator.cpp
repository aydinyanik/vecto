#include "vecto/core/evaluator.hpp"
#include "vecto/core/text_typography.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/text/text_bridge.h"

#include "text_effector_evaluator.hpp"
#include "text_effector_prepare.hpp"
#include "text_font_resources.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <limits>
#include <sstream>

namespace vecto::core {
namespace {
#include "text_typography_bridge.inc"

std::shared_ptr<const CanonicalPath> text_clip_path(Rect bounds) {
  auto path = std::make_shared<CanonicalPath>();
  path->bounds = bounds;
  path->elements = {
      {PathVerb::move, {{{bounds.x, bounds.y}, {}, {}}}},
      {PathVerb::line, {{{bounds.x + bounds.width, bounds.y}, {}, {}}}},
      {PathVerb::line,
       {{{bounds.x + bounds.width, bounds.y + bounds.height}, {}, {}}}},
      {PathVerb::line, {{{bounds.x, bounds.y + bounds.height}, {}, {}}}},
      {PathVerb::close, {}}};
  return path;
}

class StableHash final {
public:
  void bytes(const void *data, std::size_t size) noexcept {
    const auto *current = static_cast<const unsigned char *>(data);
    for (std::size_t index = 0; index < size; ++index) {
      value_ ^= current[index];
      value_ *= 1099511628211ULL;
    }
  }
  void text(std::string_view value) noexcept {
    bytes(value.data(), value.size());
  }
  template <class Value> void scalar(const Value &value) noexcept {
    bytes(&value, sizeof(value));
  }
  [[nodiscard]] std::uint64_t value() const noexcept { return value_; }

private:
  std::uint64_t value_{1469598103934665603ULL};
};

class ShapeResultOwner final {
public:
  explicit ShapeResultOwner(VectoTextShapeResult &result) noexcept
      : result_(&result) {}
  ~ShapeResultOwner() { vecto_text_shape_result_free(result_); }
  ShapeResultOwner(const ShapeResultOwner &) = delete;
  ShapeResultOwner &operator=(const ShapeResultOwner &) = delete;

private:
  VectoTextShapeResult *result_{};
};

std::uint64_t shape_fingerprint(const TextIntent &text,
                                std::uint64_t fonts) noexcept {
  StableHash hash;
  hash.text(text.content);
  hash.text(text.font.family);
  hash.text(text.font.style);
  for (const auto& link : text.linked_fonts) {
    hash.text(link.family); hash.text(link.style); hash.text(link.resolved_family); hash.text(link.digest);
    hash.scalar(bool(link.resource));
  }
  hash.scalar(text.font.weight);
  hash.scalar(text.font.stretch);
  hash.scalar(text.size);
  hash.scalar(text.tracking);
  hash.scalar(text.leading);
  hash.scalar(text.alignment);
  hash.scalar(text.layout_mode);
  hash.scalar(text.frame_width);
  hash.scalar(text.frame_height);
  const auto typography_hash = [&](const auto& values) {
    for (const auto& [id, value] : values) {
      hash.text(id);
      std::visit([&](const auto& v) {
        if constexpr (std::is_same_v<std::remove_cvref_t<decltype(v)>, std::string>) hash.text(v);
        else hash.scalar(v);
      }, value);
    }
  };
  typography_hash(text.typography);
  for (const auto &span : text.spans) {
    if (!span.style.font && !span.style.size && !span.style.glyph_transform && span.style.typography.empty())
      continue;
    hash.scalar(span.start);
    hash.scalar(span.end);
    typography_hash(span.style.typography);
    if (span.style.font) {
      const auto& font = *span.style.font;
      hash.text(font.family ? *font.family : text.font.family);
      hash.text(font.style ? *font.style : text.font.style);
      hash.scalar(font.weight.value_or(text.font.weight));
      hash.scalar(font.stretch.value_or(text.font.stretch));
    }
    if (span.style.size)
      hash.scalar(*span.style.size);
    if (span.style.glyph_transform)
      hash.bytes(span.style.glyph_transform->data(), sizeof(double) * 6U);
  }
  hash.scalar(fonts);
  return hash.value();
}

const TextStyleOverride *style_at(const TextIntent &text,
                                  std::size_t byte) noexcept {
  const auto found =
      std::ranges::find_if(text.spans, [&](const TextSpan &span) {
        return span.start <= byte && byte < span.end;
      });
  return found == text.spans.end() ? nullptr : &found->style;
}

std::shared_ptr<const CanonicalPath>
joined_path(const std::vector<EvaluatedGlyph> &glyphs, std::size_t start,
            std::size_t end) {
  auto result = std::make_shared<CanonicalPath>();
  bool has_bounds = false;
  for (std::size_t index = start; index < end; ++index) {
    if (!glyphs[index].outline)
      continue;
    result->elements.insert(result->elements.end(),
                            glyphs[index].outline->elements.begin(),
                            glyphs[index].outline->elements.end());
    if (!glyphs[index].outline->bounds.empty()) {
      result->bounds =
          has_bounds ? united(result->bounds, glyphs[index].outline->bounds)
                     : glyphs[index].outline->bounds;
      has_bounds = true;
    }
  }
  return result;
}

std::shared_ptr<const TextPaintPlan>
make_paint_plan(const TextIntent &text, Color base_color,
                const std::shared_ptr<const EvaluatedTextLayout> &layout,
                const std::shared_ptr<const CanonicalPath> &aggregate) {
  auto plan = std::make_shared<TextPaintPlan>();
  if (layout->glyphs.empty())
    return plan;
  struct Appearance final {
    Color color;
    bool isolated{};
  };
  std::vector<Appearance> appearances;
  for (const auto &glyph : layout->glyphs) {
    const auto *style = style_at(text, glyph.byte_start);
    appearances.push_back(
        {style && style->color ? *style->color : base_color,
         style && style->glyph_transform.has_value()});
  }
  const bool aggregate_compatible =
      std::ranges::all_of(appearances, [&](const auto &value) {
        return !value.isolated && value.color == appearances.front().color;
      });
  if (aggregate_compatible) {
    plan->batches.push_back({TextBatchKind::aggregate, 0, layout->glyphs.size(),
                             layout->glyphs.front().byte_start,
                             layout->glyphs.back().byte_end,
                             appearances.front().color, aggregate});
    return plan;
  }
  for (std::size_t start = 0; start < appearances.size();) {
    std::size_t end = start + 1;
    const auto kind = appearances[start].isolated
                          ? TextBatchKind::isolated_glyph
                          : TextBatchKind::compatible_run;
    if (kind == TextBatchKind::compatible_run) {
      while (end < appearances.size() && !appearances[end].isolated &&
             appearances[end].color == appearances[start].color)
        ++end;
    }
    plan->batches.push_back({kind, start, end, layout->glyphs[start].byte_start,
                             layout->glyphs[end - 1].byte_end,
                             appearances[start].color,
                             joined_path(layout->glyphs, start, end)});
    start = end;
  }
  return plan;
}

CanonicalPath converted_path(const VectoTextPathCommand *commands,
                             std::size_t start, std::size_t end,
                             Rect bounds = {}) {
  CanonicalPath path;
  path.bounds = bounds;
  for (std::size_t index = start; index < end; ++index) {
    const auto &source = commands[index];
    PathElement target;
    target.verb = source.verb == VECTO_TEXT_PATH_MOVE    ? PathVerb::move
                  : source.verb == VECTO_TEXT_PATH_LINE  ? PathVerb::line
                  : source.verb == VECTO_TEXT_PATH_CUBIC ? PathVerb::cubic
                                                         : PathVerb::close;
    target.points = {{{source.x1, source.y1},
                      {source.x2, source.y2},
                      {source.x3, source.y3}}};
    path.elements.push_back(target);
  }
  return path;
}

} // namespace

std::optional<DrawItem> RectangleEvaluator::make_text_item(
    const Document &document, const TextIntent &authored_text,
    const ArtboardIntent &artboard, const Uuid &owner,
    AffineTransform world_matrix, EvaluationMetrics &update,
    std::optional<EvaluationWarning> &warning) {
  ++update.intent_items_examined;
  std::optional<TextEffectorPreparation> prepared;
  std::shared_ptr<const EvaluatedTextLayout> reference;
  if (std::ranges::any_of(authored_text.effectors, [&](const auto& assignment) {
        const auto* e = document.find_effector(assignment.effector_id);
        return e && e->kind == EffectorKind::text && e->enabled && assignment.strength != 0;
      })) {
    auto source = authored_text; source.effectors.clear(); source.path_binding.reset();
    if (auto original = make_text_item(document, source, artboard, owner, world_matrix, update, warning);
        original && original->text_layout) {
      reference = original->text_layout;
      if (const auto inv = inverse(world_matrix)) prepared = prepare_text_effectors(eval_context(), document, authored_text,
          *reference, *inv, trim_frame_ / document.timeline(artboard.id).fps);
    }
  }
  const auto& text = prepared ? prepared->text : authored_text;
  if (!text.enabled)
    return std::nullopt;
  auto font_identity = font_environment_generation_;
  if (output_fonts_) {
    StableHash resources;
    if (const auto found=output_fonts_->find(text.id.text()); found!=output_fonts_->end()) {
      for (const auto& font : found->second.blobs) resources.scalar(font->fingerprint);
      for (const auto& alias : found->second.family_aliases) {
        resources.scalar(alias.requested.size()); resources.text(alias.requested);
        resources.scalar(alias.resolved.size()); resources.text(alias.resolved);
      }
    }
    font_identity = resources.value();
  }
  const auto fingerprint = shape_fingerprint(text, font_identity);
  auto cached = text_cache_.find(fingerprint);
  TextCacheEntry resolved;
  bool has_resolved = false;
  if (cached != text_cache_.end()) {
    cached->second.sequence = ++text_cache_sequence_;
    resolved = cached->second;
    has_resolved = true;
    ++update.text_cache_hits;
    if (active_text_shapes_[text_shape_slot(text.id)] == fingerprint)
      ++update.text_transform_reuses;
  } else if (active_text_shapes_[text_shape_slot(text.id)] == fingerprint) {
    const auto active_item = item_indices_.find(text.id);
    if (active_item != item_indices_.end() &&
        active_item->second < scene_.items.size()) {
      const auto &item = scene_.items[active_item->second];
      if (item.text_layout && item.path && item.modifiers.empty() &&
          text.effectors.empty() && text.draw_order == GeneratedDrawOrder::automatic) {
        resolved = {fingerprint,
                    item.text_layout,
                    item.path,
                    item.local_clip_path,
                    item.text_layout->byte_size,
                    ++text_cache_sequence_};
        has_resolved = true;
        ++update.text_cache_hits;
        ++update.text_transform_reuses;
      }
    }
  }
  if (!has_resolved) {
    const auto bound_font = [&](FontRequest font) {
      for (const auto& link : text.linked_fonts) if ((link.resource || output_fonts_) &&
          link.family == font.family && link.style == font.style) { font.family = link.resolved_family; break; }
      return font;
    };
    const auto base_font = bound_font(text.font);
    std::vector<VectoTextStyleSpan> span_inputs;
    std::vector<FontRequest> span_fonts;
    span_fonts.reserve(text.spans.size());
    std::vector<std::vector<float>> span_tabs(text.spans.size());
    std::vector<float> base_tabs;
    span_inputs.reserve(text.spans.size());
    for (const auto &span : text.spans) {
      if (!span.style.font && !span.style.size && span.style.typography.empty())
        continue;
      VectoTextStyleSpan input_span{};
      input_span.start = span.start;
      input_span.end = span.end;
      if (span.style.font) {
        const auto& font = span_fonts.emplace_back(bound_font(span.style.font->resolve(text.font)));
        input_span.family_utf8 = reinterpret_cast<const std::uint8_t *>(
            font.family.data());
        input_span.family_length = font.family.size();
        input_span.style_utf8 = reinterpret_cast<const std::uint8_t *>(
            font.style.data());
        input_span.style_length = font.style.size();
        input_span.weight = static_cast<float>(font.weight);
        input_span.stretch = font.stretch;
        input_span.has_font = 1;
      }
      if (span.style.size) {
        input_span.size = static_cast<float>(*span.style.size);
        input_span.has_size = 1;
      }
      input_span.has_typography = !span.style.typography.empty();
      input_span.typography = bridge_typography(text, span.start, span_tabs[span_inputs.size()]);
      span_inputs.push_back(input_span);
    }
    VectoTextShapeInput input{};
    input.abi_version = VECTO_TEXT_ABI_VERSION;
    input.utf8 = reinterpret_cast<const std::uint8_t *>(text.content.data());
    input.utf8_length = text.content.size();
    input.family_utf8 =
        reinterpret_cast<const std::uint8_t *>(base_font.family.data());
    input.family_length = base_font.family.size();
    input.style_utf8 =
        reinterpret_cast<const std::uint8_t *>(text.font.style.data());
    input.style_length = text.font.style.size();
    input.weight = static_cast<float>(text.font.weight);
    input.stretch = text.font.stretch;
    input.size = static_cast<float>(text.size);
    input.tracking = static_cast<float>(text.tracking);
    input.leading = static_cast<float>(text.leading);
    input.frame_width = static_cast<float>(text.frame_width);
    input.frame_height = static_cast<float>(text.frame_height);
    input.alignment = static_cast<std::uint8_t>(text.alignment);
    input.layout_mode = static_cast<std::uint8_t>(text.layout_mode);
    input.typography = bridge_typography(text, {}, base_tabs);
    input.spans = span_inputs.data();
    input.span_count = span_inputs.size();
    text_resources::Capture fonts;
    input.font_sink = &text_resources::Capture::receive;
    input.font_sink_context = &fonts;
    input.font_family_sink = &text_resources::Capture::receive_family;
    std::vector<VectoTextFontBytes> frozen;
    std::vector<VectoTextFontFamilyAlias> frozen_families;
    VectoTextFontBytes empty{};
    if (output_fonts_) {
      if (const auto found=output_fonts_->find(text.id.text()); found!=output_fonts_->end()) {
        for (const auto& font : found->second.blobs) frozen.push_back({font->bytes.data(),font->bytes.size()});
        for (const auto& alias : found->second.family_aliases)
          frozen_families.push_back({reinterpret_cast<const std::uint8_t*>(alias.requested.data()),alias.requested.size(),
              reinterpret_cast<const std::uint8_t*>(alias.resolved.data()),alias.resolved.size()});
      }
      input.frozen_fonts = frozen.empty() ? &empty : frozen.data();
      input.frozen_font_count = frozen.size();
      input.frozen_families = frozen_families.data();
      input.frozen_family_count = frozen_families.size();
    }
    if (!output_fonts_ && !text.linked_fonts.empty()) {
      for (const auto& link : text.linked_fonts) if (link.resource) {
        frozen.push_back({link.resource->bytes.data(), link.resource->bytes.size()});
      }
      if (!frozen.empty()) {
        input.frozen_fonts = frozen.data(); input.frozen_font_count = frozen.size();
        input.font_collection_mode = 1;
      }
    }
    VectoTextShapeResult result{};
    const auto status = vecto_text_shape(&input, &result);
    if (status != 0 || result.status != 0) {
      const std::string detail =
          result.error_utf8
              ? std::string(reinterpret_cast<char *>(result.error_utf8),
                            result.error_length)
              : "text shaping failed";
      vecto_text_shape_result_free(&result);
      warning = EvaluationWarning{text.id, detail,
                                  active_text_shapes_.contains(text_shape_slot(text.id))};
      return std::nullopt;
    }
    ShapeResultOwner result_owner(result);
    auto layout = std::make_shared<EvaluatedTextLayout>();
    layout->fonts = std::move(fonts.fonts);
    layout->fingerprint = fingerprint;
    layout->fallback_used = result.fallback_used != 0;
    layout->geometry_bounds =
        result.max_x > result.min_x && result.max_y > result.min_y
            ? Rect{result.min_x, result.min_y, result.max_x - result.min_x,
                   result.max_y - result.min_y}
            : Rect{};
    layout->logical_carets.reserve(result.logical_caret_count);
    for (std::size_t index = 0; index < result.logical_caret_count; ++index)
      layout->logical_carets.push_back(result.logical_carets[index]);
    layout->visual_carets.reserve(result.visual_caret_count);
    for (std::size_t index = 0; index < result.visual_caret_count; ++index)
      layout->visual_carets.push_back(result.visual_carets[index]);
    double layout_width{};
    double layout_height{};
    for (std::size_t index = 0; index < result.line_count; ++index) {
      const auto &line = result.lines[index];
      layout->lines.push_back({line.byte_start, line.byte_end, line.baseline,
                               line.ascent, line.descent, line.width});
      layout_width = std::max(layout_width, static_cast<double>(line.width));
      layout_height = std::max(
          layout_height, static_cast<double>(line.baseline + line.descent));
    }
    layout->layout_bounds =
        text.layout_mode == TextLayoutMode::area
            ? Rect{0.0, 0.0, text.frame_width, text.frame_height}
            : Rect{0.0, 0.0, layout_width, layout_height};
    layout->glyphs.reserve(result.glyph_count);
    for (std::size_t index = 0; index < result.glyph_count; ++index) {
      const auto &glyph = result.glyphs[index];
      auto outline = std::make_shared<CanonicalPath>(converted_path(
          result.commands, glyph.command_start, glyph.command_end));
      // Fonts may compose a glyph from overlapping contours. Resolve the filled
      // region once, before caching/batching, so strokes do not expose component
      // seams. Never union separate glyphs or mutate authoritative Text intent.
      if (!outline->elements.empty() && robust_boolean_backend_available()) {
        auto normalized = normalize_canonical_fill(*outline);
        if (normalized.path)
          *outline = *normalized.path;
        else if (normalized.warning)
          warning = EvaluationWarning{text.id, *normalized.warning, false};
      }
      if (const auto *style = style_at(text, glyph.byte_start);
          style && style->glyph_transform) {
        const auto &transform = *style->glyph_transform;
        for (auto &element : outline->elements)
          for (auto &point : element.points) {
            if (element.verb == PathVerb::close)
              continue;
            const double local_x = point.x - glyph.x;
            const double local_y = point.y - glyph.y;
            point = {glyph.x + transform[0] * local_x + transform[2] * local_y +
                         transform[4],
                     glyph.y + transform[1] * local_x + transform[3] * local_y +
                         transform[5]};
          }
      }
      if (!outline->elements.empty()) {
        bool first = true;
        Rect glyph_bounds{};
        for (const auto &element : outline->elements) {
          const std::size_t point_count = element.verb == PathVerb::close ? 0U
              : element.verb == PathVerb::cubic ? 3U
              : element.verb == PathVerb::quadratic ? 2U : 1U;
          for (std::size_t point_index = 0; point_index < point_count; ++point_index) {
            const auto &point = element.points[point_index];
            if (first) {
              glyph_bounds = {point.x, point.y, 0.0, 0.0};
              first = false;
            } else {
              const auto left = std::min(glyph_bounds.x, point.x);
              const auto top = std::min(glyph_bounds.y, point.y);
              const auto right =
                  std::max(glyph_bounds.x + glyph_bounds.width, point.x);
              const auto bottom =
                  std::max(glyph_bounds.y + glyph_bounds.height, point.y);
              glyph_bounds = {left, top, right - left, bottom - top};
            }
          }
        }
        outline->bounds = glyph_bounds;
      }
      layout->glyphs.push_back({glyph.glyph_id,
                                glyph.byte_start,
                                glyph.byte_end,
                                {glyph.x, glyph.y},
                                glyph.advance,
                                glyph.face_fingerprint,
                                glyph.word_index,
                                glyph.rtl != 0,
                                std::move(outline)});
    }
    auto path = joined_path(layout->glyphs, 0, layout->glyphs.size());
    layout->geometry_bounds = path->bounds;
    std::size_t glyph_outline_bytes{};
    for (const auto &glyph : layout->glyphs)
      if (glyph.outline) {
        glyph_outline_bytes +=
            sizeof(CanonicalPath) +
            glyph.outline->elements.size() * sizeof(PathElement);
      }
    layout->byte_size =
        sizeof(EvaluatedTextLayout) + text.content.size() + fonts.bytes +
        layout->glyphs.size() * sizeof(EvaluatedGlyph) +
        layout->lines.size() * sizeof(EvaluatedTextLine) +
        sizeof(CanonicalPath) + path->elements.size() * sizeof(PathElement) +
        glyph_outline_bytes +
        (layout->logical_carets.size() + layout->visual_carets.size()) *
            sizeof(std::size_t);
    const auto clip_path =
        text.layout_mode == TextLayoutMode::area
            ? text_clip_path({0.0, 0.0, text.frame_width, text.frame_height})
            : std::shared_ptr<const CanonicalPath>{};
    if (clip_path) {
      layout->byte_size += sizeof(CanonicalPath) +
                           clip_path->elements.size() * sizeof(PathElement);
    }
    TextCacheEntry entry{
        fingerprint,           layout, path, clip_path, layout->byte_size,
        ++text_cache_sequence_};
    text_cache_bytes_ += entry.bytes;
    text_cache_.emplace(fingerprint, entry);
    resolved = std::move(entry);
    has_resolved = true;
    ++update.text_reshapes;
    ++update.text_outline_builds;
    ++update.text_cache_misses;
    enforce_text_cache_budget(&update);
  }
  active_text_shapes_[text_shape_slot(text.id)] = fingerprint;
  auto generated_layout = prepared ? map_text_effector_layout(*prepared, *reference, *resolved.layout) : resolved.layout;
  auto generated_path = prepared ? joined_path(generated_layout->glyphs, 0, generated_layout->glyphs.size()) : resolved.path;
  const auto base_color = base_paint(document, authored_text.id).fill.color;
  const auto paint = make_paint_plan(authored_text, base_color, generated_layout, generated_path);
  auto generated_paint = paint;
  if (text.path_binding) {
    const auto* source_path = document.find_path(text.path_binding->path);
    const auto* source_primitive =
        document.find_primitive(text.path_binding->path);
    const auto source_world = document.world_matrix(text.path_binding->path);
    const auto text_inverse = inverse(world_matrix);
    std::shared_ptr<const CanonicalPath> source_geometry;
    if (source_path)
      source_geometry = std::make_shared<const CanonicalPath>(
          make_editable_path(*source_path));
    else if (source_primitive)
      source_geometry = std::make_shared<const CanonicalPath>(
          make_primitive_path(*source_primitive));
    if (!source_geometry || !source_world || !text_inverse) {
      warning = EvaluationWarning{text.id,
          "Artistic Text curve source is missing or its coordinate space is singular",
          false};
      generated_path = std::make_shared<CanonicalPath>();
      generated_paint = std::make_shared<TextPaintPlan>();
    } else {
      auto local_source = transform_canonical_path(
          source_geometry, compose(*text_inverse, *source_world));
      auto placement_text = text;
      if (source_path) {
        placement_text.path_binding->contour = static_cast<std::size_t>(
            std::ranges::count_if(
                source_path->contours.begin(),
                source_path->contours.begin() + static_cast<std::ptrdiff_t>(
                    text.path_binding->contour),
                [](const PathContourIntent& contour) {
                  return !contour.anchors.empty();
                }));
      }
      auto placed = evaluate_artistic_text(
          placement_text, generated_layout, local_source, paint, quality_);
      generated_layout = std::move(placed.layout);
      generated_path = placed.path ? std::move(placed.path)
                                   : std::make_shared<CanonicalPath>();
      generated_paint = placed.paint_plan ? std::move(placed.paint_plan)
                                          : std::make_shared<TextPaintPlan>();
      if (placed.warning)
        warning = EvaluationWarning{text.id, std::move(*placed.warning), false};
    }
  }
  const bool generated_members_active = std::ranges::any_of(
      text.effectors, [&](const EffectorAssignment& assignment) {
        const auto* effector = document.find_effector(assignment.effector_id);
        return effector && effector->enabled && assignment.strength != 0.0;
      });
  const auto* stroke = base_stroke_entry(document, text.id);
  if (!text.effectors.empty() || text.draw_order != GeneratedDrawOrder::automatic ||
      (stroke && stroke->enabled && stroke->stroke_width > 0.0)) {
    const auto world_inverse = inverse(world_matrix);
    if (!world_inverse) {
      warning = EvaluationWarning{text.id,
          "Text Effector space cannot be inverted", true};
    } else {
      auto generated = evaluate_text_effectors(
          eval_context(), document, authored_text, *generated_layout, generated_path, generated_paint,
          *world_inverse,appearance_probe_resolver(document,text.id),trim_frame_/document.timeline(artboard.id).fps,sound_audio_resolver(), reference.get(), prepared ? &*prepared : nullptr);
      generated_path = std::move(generated.path);
      generated_paint = std::move(generated.paint_plan);
      if (generated.layout) generated_layout = std::move(generated.layout);
      if (generated.warning)
        warning = EvaluationWarning{text.id, std::move(*generated.warning),
                                    true};
    }
  }
  ++update.text_paint_updates;
  DrawItem item;
  item.owner = owner;
  item.source = text.id;
  item.path = std::move(generated_path);
  item.transform = decompose(world_matrix).value_or(TransformIntent{});
  item.color = base_color;
  item.artboard_owner = artboard.id;
  item.text_path_scale = 1.0;
  item.world_matrix = world_matrix;
  item.local_bounds = text.path_binding
                          ? (item.path ? item.path->bounds : Rect{})
                          : text.layout_mode == TextLayoutMode::area
                              ? Rect{0.0, 0.0, text.frame_width, text.frame_height}
                              : item.path->bounds;
  if (!text.path_binding && text.layout_mode == TextLayoutMode::area &&
      !generated_members_active) {
    item.local_clip = item.local_bounds;
    item.local_clip_path = resolved.clip_path;
  }
  const auto rendered_local_bounds = generated_members_active
      ? united(item.local_bounds, item.path->bounds) : item.local_bounds;
  item.transformed_bounds =
      transformed_bounds(rendered_local_bounds, item.world_matrix);
  item.visual_bounds = padded(item.transformed_bounds, 1.0);
  item.text_layout = std::move(generated_layout);
  item.text_paint_plan = std::move(generated_paint);
  if (item.text_paint_plan) for (const auto& batch : item.text_paint_plan->batches)
    if (batch.stroke && batch.stroke->width > 0 && batch.path)
      item.visual_bounds = united(item.visual_bounds, transformed_bounds(padded(batch.path->bounds, batch.stroke->width * .5), world_matrix));
  if (resolved.layout->fallback_used && !warning) {
    std::vector<std::string> requested{text.font.family + " " +
                                       text.font.style};
    for (const auto &span : text.spans)
      if (span.style.font) {
        const auto font = span.style.font->resolve(text.font);
        const auto name = font.family + " " + font.style;
        if (std::ranges::find(requested, name) == requested.end())
          requested.push_back(name);
      }
    std::ostringstream names;
    for (std::size_t index = 0; index < requested.size(); ++index) {
      if (index)
        names << ", ";
      names << requested[index];
    }
    warning = EvaluationWarning{
        text.id,
        "One or more requested fonts (" + names.str() +
            ") required deterministic fallback without rewriting intent",
        false};
  }
  update.text_cache_bytes = text_cache_bytes_;
  return item;
}

RectangleEvaluator::TextShapeSlot RectangleEvaluator::text_shape_slot(const Uuid& text) const noexcept {
  const auto* chain = eval_context().clone_space;
  return {text, chain ? clone_space_ordinal(*chain, true) + 1 : 0};
}

TextFontResources RectangleEvaluator::accepted_text_fonts(const Uuid& text) const {
  if (const auto active=active_text_shapes_.find(TextShapeSlot{text}); active!=active_text_shapes_.end()) {
    for (const auto& item : scene_.items)
      if (item.source==text && item.text_layout && item.text_layout->fingerprint==active->second)
        return item.text_layout->fonts;
    if (const auto entry=text_cache_.find(active->second); entry!=text_cache_.end()) return entry->second.layout->fonts;
  }
  return {};
}
void RectangleEvaluator::set_output_fonts(std::unordered_map<std::string, TextFontResources> resources) {
  clear_text_cache(); active_text_shapes_.clear();
  ++font_environment_generation_;
  document_revision_=0; structural_revision_=0; subtree_cache_.clear(); clone_member_cache_.clear(); instance_overlays_.clear();
  output_fonts_ = std::move(resources);
}

void RectangleEvaluator::clear_text_cache() noexcept {
  text_cache_.clear();
  text_cache_bytes_ = 0;
  totals_.text_cache_bytes = 0;
}

void RectangleEvaluator::enforce_text_cache_budget(
    EvaluationMetrics *update) noexcept {
  while (text_cache_bytes_ > text_cache_budget_ && !text_cache_.empty()) {
    const auto victim =
        std::ranges::min_element(text_cache_, {}, [](const auto &item) {
          return std::pair{item.second.sequence, item.first};
        });
    text_cache_bytes_ -= victim->second.bytes;
    text_cache_.erase(victim);
    if (update)
      ++update->text_cache_evictions;
  }
  totals_.text_cache_bytes = text_cache_bytes_;
  if (update)
    update->text_cache_bytes = text_cache_bytes_;
}

bool RectangleEvaluator::accept_text_publication(
    std::uint64_t document_generation, std::uint64_t fingerprint) noexcept {
  const bool current =
      document_generation == document_revision_ &&
      std::ranges::any_of(active_text_shapes_, [&](const auto &item) {
        return item.second == fingerprint;
      });
  if (!current)
    ++totals_.stale_text_publications_rejected;
  return current;
}

void RectangleEvaluator::refresh_fonts(
    std::uint64_t environment_generation,
    std::vector<std::string> available_families,
    std::vector<Uuid> affected_texts) {
  if (environment_generation == font_environment_generation_)
    return;
  font_environment_generation_ = environment_generation;
  if (!available_families.empty())
    available_font_families_ = std::move(available_families);
  pending_text_invalidations_ = std::move(affected_texts);
  for (const auto &id : pending_text_invalidations_)
    std::erase_if(active_text_shapes_, [&](const auto& item) { return item.first.text == id; });
}

void RectangleEvaluator::set_text_cache_budget(std::size_t bytes) noexcept {
  text_cache_budget_ = std::max<std::size_t>(bytes, 1U);
  enforce_text_cache_budget();
}

} // namespace vecto::core
