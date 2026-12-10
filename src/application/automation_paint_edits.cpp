#include "vecto/core/automation_paint.hpp"
#include "vecto/application/refine_edge.hpp"
#include "vecto/application/smart_pixel_selection.hpp"
#include "pixel_selection_field.hpp"
#include "vecto/core/paint_layer_stroke.hpp"
#include "vecto/core/paint_items_below.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/live_paint.hpp"
#include "vecto/core/paint_brush_dabs.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/pattern_paint_wrap.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>

// API-021: raster strokes, the Fill tool, pixel selections, Fill Reference, layer storage commands and Live Fill
// over explicit IDs (docs/slices/API-021-paint-fill.md). Every edit is the desktop's own command and one undo step.
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
LifecycleRefusal invalid(std::string message) { return {"invalid_request", std::move(message)}; }
LifecycleRefusal inapplicable(std::string message) { return {"not_applicable", std::move(message)}; }
bool within(double value, double low, double high) { return std::isfinite(value) && value >= low && value <= high; }
bool unit_color(const Color& c) {
  return within(c.red, 0, 1) && within(c.green, 0, 1) && within(c.blue, 0, 1) && within(c.alpha, 0, 1);
}
// API-012's sample rules: 2-128 finite samples, pressure 0-1, tilt/roll -1..1, time on all or none, nondecreasing.
Refusal sample_refusal(const std::vector<StrokeSample>& samples) {
  if (samples.size() < 2 || samples.size() > kPaintSamples) return LifecycleRefusal{"limit_exceeded", "A stroke has 2 to 128 samples"};
  const bool timed = samples.front().time.has_value();
  double last = 0.0;
  for (const auto& sample : samples) {
    if (!std::isfinite(sample.position.x) || !std::isfinite(sample.position.y)) return invalid("Positions must be finite");
    if (sample.pressure && !within(*sample.pressure, 0.0, 1.0)) return invalid("pressure must be between 0 and 1");
    if (!within(sample.tilt_x, -1.0, 1.0) || !within(sample.tilt_y, -1.0, 1.0) || !within(sample.roll, -1.0, 1.0))
      return invalid("tilt and roll are normalized between -1 and 1");
    if (sample.time.has_value() != timed) return invalid("Give time on every sample or on none");
    if (sample.time) {
      if (!within(*sample.time, last, 1e9)) return invalid("time must be finite, nonnegative and nondecreasing");
      last = *sample.time;
    }
  }
  return std::nullopt;
}
PaintPixel linear(const Color& color, double opacity, bool premultiply) {
  const auto c = color_in_space(color, ColorSpace::linear_srgb);
  const auto alpha = static_cast<float>(c.alpha * opacity);
  const float scale = premultiply ? alpha : 1.F;
  return {static_cast<float>(c.red) * scale, static_cast<float>(c.green) * scale, static_cast<float>(c.blue) * scale, alpha};
}
}  // namespace

PaintEditReceipt AutomationCommands::edit_paint(const AutomationState& expected, const PaintEditRequest& request,
                                                const PaintSampler* sampler) {
  auto& session = editor_.session_;
  PaintEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto& document = session.document;
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  std::vector<Uuid> ids;
  const auto resolve = [&](const std::string& text) -> std::optional<Uuid> {
    const auto found = nodes.find(text);
    if (found == nodes.end()) { receipt.refused.push_back({text, {}, "not_found"}); return std::nullopt; }
    if (std::ranges::find(ids, found->second) != ids.end()) { receipt.refused.push_back({text, {}, "duplicate"}); return std::nullopt; }
    ids.push_back(found->second);
    return found->second;
  };
  const auto refuse = [&](const Uuid& id, const char* code) { receipt.refused.push_back({std::string(id.text()), {}, code}); };
  const auto refused = [&] {
    return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot be edited; nothing changed"});
  };
  const auto targets = [&]() -> bool {
    if (request.targets.empty() || request.targets.size() > kPaintTargets) return false;
    for (const auto& text : request.targets) (void)resolve(text);
    return true;
  };
  const auto kind = request.kind;
  // The layer of a stroke, fill or pixel-selection edit: a Paint Layer or a Drawing Layer showing one, unlocked.
  std::optional<Uuid> layer;
  if (kind == PaintEditKind::stroke || kind == PaintEditKind::fill || kind == PaintEditKind::select ||
      kind == PaintEditKind::delete_pixels || kind == PaintEditKind::copy_pixels || kind == PaintEditKind::cut_pixels) {
    layer = resolve(request.layer);
    const auto* group = layer ? document.find_group(*layer) : nullptr;
    if (layer && !document.raster.find_paint_layer(*layer) && !(group && group->drawing_sheet)) refuse(*layer, "not_applicable");
    // Copying reads the pixels only, so a locked layer still copies.
    else if (layer && kind != PaintEditKind::copy_pixels && document.effective_lock(*layer, LockScope::full_branch))
      refuse(*layer, "locked");
    if (!receipt.refused.empty()) return refused();
  }
  AffineTransform to_world{};  // artboard space: the active artboard's coordinates
  if (request.space == StrokeSpace::artboard) {
    const auto* board = document.find_artboard(session.active_artboard_id);
    if (!board) return finish(LifecycleRefusal{"operation_failed", "There is no active artboard"});
    to_world = affine_from(board->transform);
  }
  const auto world_of = [&](Point point) { return transform_point(to_world, point); };
  const auto selection = session.selection;
  const auto history = session.history_revision;
  std::unordered_set<Uuid> before;
  for (const auto& id : document.visible_order()) before.insert(id);
  // The desktop commands act on the selected layer: the targets become the selection context (API-008's pattern).
  const auto context = [&](const std::vector<Uuid>& selected) {
    session.selection.ordered = selected;
    session.selection.primary = selected.empty() ? std::nullopt : std::optional{selected.back()};
    session.selection.range_anchor = session.selection.primary;
    session.selection.view_nodes.clear();
  };
  const auto restore = [&](LifecycleRefusal refusal) {
    session.selection = selection;
    return finish(std::move(refusal));
  };
  // A layer's world -> pixel mapping (the canvas's `to_pixel`).
  const auto to_pixel = [&](const Uuid& id, double density) -> std::optional<AffineTransform> {
    const auto world = editor_.session.displayed_document().world_matrix(id);
    const auto inv = world ? inverse(*world) : std::nullopt;
    return inv ? std::optional{compose({density, 0, 0, density, 0, 0}, *inv)} : std::nullopt;
  };
  ActionResult result{true, {}};
  switch (kind) {
    case PaintEditKind::stroke: {
      if (auto refusal = sample_refusal(request.samples)) return finish(std::move(refusal));
      const bool cloning = request.mode == PaintStrokeMode::clone;
      const bool liquifying = request.mode == PaintStrokeMode::liquify;
      const bool healing = request.mode == PaintStrokeMode::heal;
      if (request.mode != PaintStrokeMode::paint && request.mode != PaintStrokeMode::erase && !cloning && !liquifying && !healing)
        return finish(invalid("mode is paint, erase, clone, liquify or heal"));
      if (liquifying && request.brush.preset) return finish(invalid("preset does not apply to mode liquify"));
      if (healing && request.brush.preset) return finish(invalid("preset does not apply to mode heal"));
      if (liquifying && (!sampler || !sampler->mix_gpu)) return finish(inapplicable("Liquify needs the GPU, which is unavailable here"));
      if (cloning != request.clone_source.has_value())
        return finish(invalid("clone_source is required with mode clone, and only with it"));
      if (request.sample_all_layers && !cloning && !healing) return finish(invalid("sample_all_layers applies to modes clone and heal"));
      if (cloning && (!std::isfinite(request.clone_source->x) || !std::isfinite(request.clone_source->y)))
        return finish(invalid("clone_source must be finite"));
      const auto& brush = request.brush;
      if (!within(brush.radius, 0.1, kPaintBrushRadius) || !within(brush.hardness, 0, 1) || !within(brush.flow, 0, 1) ||
          !within(brush.opacity, 0, 1) || !unit_color(brush.color))
        return finish(invalid("radius is 0.1-512; hardness, flow, opacity and color components are 0-1"));
      std::optional<AppearanceEntry> preset;
      if (brush.preset) {
        preset.emplace();
        if (auto refusal = stroke_brush(*brush.preset, *preset)) return finish(std::move(refusal));
      }
      context({*layer});
      result = editor_.paint_layers.begin_paint_layer_stroke(healing ? "Spot Healing" : liquifying ? "Liquify" : cloning ? "Clone Stamp" : request.mode == PaintStrokeMode::erase ? "Erase Paint" : "Paint");
      if (!result.ok) return restore(LifecycleRefusal{"operation_failed", result.message});
      const auto target = editor_.drawing_layers.exposed_paint_target(*layer);
      const auto* authored = target ? session.document.raster.find_paint_layer(*target) : nullptr;
      const auto world = target ? editor_.session.displayed_document().world_matrix(*target) : std::nullopt;
      const auto inverse_world = world ? inverse(*world) : std::nullopt;
      const auto cancel = [&](LifecycleRefusal refusal) {
        (void)editor_.session.cancel_transaction();
        return restore(std::move(refusal));
      };
      if (!authored || !inverse_world || !editor_.session.evaluated_document().effective_visibility(*target))
        return cancel(inapplicable("The layer shows no visible Paint Layer to paint"));
      // Indexed Color layers take fills and the eraser on the canvas; their streamed tiles map onto entries there.
      if (authored->indexed) return cancel(inapplicable("This layer uses Indexed Color: use fill, or Flatten Indexed Color"));
      const bool protect_alpha = session.document.paint_alpha_protected(*target);
      if (protect_alpha && request.mode == PaintStrokeMode::erase)
        return cancel(inapplicable("Protect Alpha is on: the eraser cannot change this layer's transparency"));
      receipt.layer = *target;
      std::shared_ptr<const PaintTileMap> restore_tiles;
      if (liquifying && request.liquify_tool == PaintLiquifyTool::reconstruct) {
        auto reconstruct = editor_.paint_layers.liquify_reconstruct(*target, authored->tiles);
        if (!reconstruct.snapshot && !reconstruct.unwinds)
          return cancel(inapplicable("Nothing to restore: Liquify started over after another edit. Take a snapshot to keep a state to return to"));
        restore_tiles = std::move(reconstruct.snapshot);
      }
      constexpr double kRestoreFlow = .3;  // as on the canvas
      PaintBrushSession dabs;
      dabs.radius = brush.radius;
      dabs.hardness = brush.hardness;
      // Strength (opacity) alone sets how far Liquify moves paint; brushing a snapshot back builds up.
      dabs.flow = restore_tiles ? kRestoreFlow : liquifying || healing ? 1.0 : brush.flow;
      dabs.contact_steps = liquifying && paint_liquify_follows_travel(request.liquify_tool);
      dabs.pressure_size = brush.pressure_size;
      dabs.pressure_strength = brush.pressure_strength;
      dabs.aliased = brush.aliased && !liquifying && !healing;
      dabs.feedback = cloning || liquifying || (request.mode == PaintStrokeMode::paint && paint_brush_mixes(preset));
      dabs.color = linear(brush.color, 1.0, false);
      dabs.density = authored->density;
      dabs.inverse_world = *inverse_world;
      dabs.world_per_screen_pixel = 1.0;
      // A fresh seed per stroke serves presets that randomize every stroke, as on the canvas.
      const auto seed = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
      PaintBrushDabber dabber(dabs, preset, seed);
      auto settings = dabber.stroke_settings(restore_tiles ? PaintStrokeMode::clone : request.mode, brush.opacity);
      settings.restore_tiles = restore_tiles;
      settings.protect_alpha = protect_alpha;
      if (const auto* mask = editor_.paint_layers.pixel_selection_for(*target)) settings.selection = *mask;
      settings.wrap = paint_layer_pattern_wrap(editor_.session.displayed_document(), *target);  // seamless Pattern paint
      if (liquifying && settings.wrap) return cancel(inapplicable("Liquify does not work inside a Pattern"));
      if (healing && settings.wrap) return cancel(inapplicable("Spot Healing does not work inside a Pattern"));
      settings.heal = request.heal;
      if (liquifying && !restore_tiles) {
        settings.mix_gpu = sampler->mix_gpu;
        settings.liquify = editor_.paint_layers.liquify_session(*target, authored->tiles);
        settings.liquify_tool = request.liquify_tool;
        settings.liquify_reverse = request.liquify_reverse;
      } else {
        editor_.paint_layers.clear_liquify_sessions();
      }
      if (cloning) {
        const auto first = world_of(request.samples.front().position);
        const auto source = world_of(*request.clone_source);
        const auto& inv = *inverse_world;
        const double dx = source.x - first.x, dy = source.y - first.y;
        settings.clone_offset = {std::llround((inv.a * dx + inv.c * dy) * authored->density),
                                 std::llround((inv.b * dx + inv.d * dy) * authored->density)};
      }
      if (request.sample_all_layers) {
        const auto pixel = to_pixel(*target, authored->density);
        if (!sampler || !sampler->render || !pixel) return cancel(inapplicable("Rendered sampling is unavailable here"));
        const auto& displayed = editor_.session.displayed_document();
        auto scene = std::make_shared<const EvaluatedScene>(editor_.evaluation_.evaluator().scene());
        const auto count = paint_items_below(displayed, scene->items.view(), *target, *layer);
        if (count > 0) settings.backdrop = std::make_shared<const PaintBackdrop>(sampler->render(std::move(scene), count, *pixel, {}));
        if (const auto* object = displayed.object_of(*target)) {
          settings.layer_opacity = static_cast<float>(object->opacity);
          settings.layer_blend = object->blend_mode;
        }
        settings.layer_blend_space = displayed.color.blend_mode_space();
      }
      try {
        PaintLayerStroke stroke(authored->tiles, authored->format, settings);
        std::vector<PaintStrokeOp> ops;
        for (const auto& sample : request.samples)
          dabber.add({world_of(sample.position), sample.pressure.value_or(1.0), {sample.tilt_x, sample.tilt_y},
                      sample.time.value_or(0.0), sample.roll}, ops);
        dabber.finish(ops);
        if (liquifying && !paint_liquify_follows_travel(request.liquify_tool))
          for (auto i = ops.size(); i > 0; --i)
            if (ops[i - 1].kind == PaintStrokeOp::Kind::dab) {
              const auto rest = ops[i - 1];
              ops.insert(ops.end(), std::size_t(request.liquify_hold), rest);
              break;
            }
        for (const auto& op : ops) stroke.apply(op);
        const auto& finished = stroke.finish();
        if (healing && stroke.heal_found_no_sources())
          return cancel(inapplicable("Nothing around the stroke to heal from; sample_all_layers heals from what is visible"));
        result = editor_.paint_layers.stream_paint_layer_tiles(*target, finished);
      } catch (const std::exception& error) { result = {false, error.what()}; }
      if (result.ok) result = editor_.session.commit_transaction();
      if (liquifying && !editor_.paint_layers.finish_liquify_sessions(result.ok) && result.ok)
        result = {false, "Liquify could not run on the GPU"};
      if (session.transaction) (void)editor_.session.cancel_transaction();  // nothing stays half-painted
      break;
    }
    case PaintEditKind::fill: {
      const auto& fill = request.fill;
      if (!unit_color(request.color) || !within(request.opacity, 0, 1) || !within(fill.tolerance, 0, 1) ||
          !within(fill.gap, 0, kPaintFillGap) || !within(fill.expand_pixels, 0, 64) ||
          !std::isfinite(request.point.x) || !std::isfinite(request.point.y))
        return finish(invalid("color/opacity/tolerance are 0-1, gap 0-256, expand_pixels 0-64, point finite"));
      context({*layer});
      const auto target = editor_.paint_layers.fill_target();
      const auto* painted = target ? session.document.raster.find_paint_layer(*target) : nullptr;
      const auto pixel = painted ? to_pixel(*target, painted->density) : std::nullopt;
      if (!painted || !pixel) return restore(inapplicable("The layer is hidden or has no Paint Layer to fill"));
      receipt.layer = *target;
      const auto at = transform_point(*pixel, world_of(request.point));
      const auto pixel_x = std::floor(at.x), pixel_y = std::floor(at.y);
      if (!std::isfinite(pixel_x) || !std::isfinite(pixel_y) ||
          pixel_x < std::numeric_limits<int>::min() || pixel_x > std::numeric_limits<int>::max() ||
          pixel_y < std::numeric_limits<int>::min() || pixel_y > std::numeric_limits<int>::max())
        return restore(inapplicable("The point is outside the layer's fill area"));
      const auto x = static_cast<int>(pixel_x), y = static_cast<int>(pixel_y);
      const auto domain = editor_.paint_layers.pixel_selection_domain(*target);
      if (!domain.contains(x, y))
        return restore(inapplicable("The point is outside the layer's fill area"));
      auto sample = request.sample;
      std::vector<Uuid> references;
      if (sample == PaintFillSampleMode::references) {
        references = editor_.paint_layers.fill_references(*target);
        if (references.empty()) sample = PaintFillSampleMode::current;
      }
      std::shared_ptr<const PaintFillSample> pixels;
      bool behind_lines = true;
      if (sample == PaintFillSampleMode::current) {
        pixels = std::make_shared<const PaintFillSample>(
            painted->indexed ? editor_.paint_layers.paint_layer_pixels(*target).value_or(PaintTileMap{}) : painted->tiles);
      } else {
        if (!sampler || !sampler->render) return restore(inapplicable("Rendered fill sampling is unavailable here"));
        std::unordered_set<Uuid> kept;
        const auto collect = [&](const auto& self, const Uuid& node) -> void {
          kept.insert(node);
          if (const auto* children = session.document.children_of(node))
            for (const auto& child : *children) self(self, child);
        };
        for (const auto& root : references) collect(collect, root);
        auto scene = std::make_shared<const EvaluatedScene>(editor_.evaluation_.evaluator().scene());
        const auto count = scene->items.view().size();
        std::function<bool(const DrawItem&)> keep;
        if (sample == PaintFillSampleMode::references)
          keep = [kept](const DrawItem& item) { return kept.contains(item.owner) || kept.contains(item.source); };
        pixels = std::make_shared<const PaintFillSample>(
            std::make_shared<const PaintBackdrop>(sampler->render(std::move(scene), count, *pixel, std::move(keep))));
        behind_lines = sample == PaintFillSampleMode::all || kept.contains(*target);
      }
      try {
        const auto walls = paint_fill_walls(*pixels, domain, pixels->pixel(x, y), fill);
        const auto region = paint_fill_region(*walls, x, y, fill, false);
        if (region.empty()) return restore(inapplicable("Nothing to fill here"));
        result = editor_.paint_layers.fill_paint_layer(*target, region, linear(request.color, request.opacity, true),
                                                       behind_lines, request.fill_target);
      } catch (const std::exception& error) { result = {false, error.what()}; }
      break;
    }
    case PaintEditKind::select:
    case PaintEditKind::delete_pixels:
    case PaintEditKind::copy_pixels:
    case PaintEditKind::cut_pixels: {
      std::vector<Point> points;
      if (kind == PaintEditKind::select && request.select == PaintSelectOp::shape) {
        const auto least = request.shape == PixelSelectionShape::polygon ? 3U : 2U;
        if (request.points.size() < least || request.points.size() > kPaintSelectionPoints ||
            (request.shape != PixelSelectionShape::polygon && request.points.size() != 2))
          return finish(LifecycleRefusal{"limit_exceeded", "rectangle/ellipse take 2 corner points, polygon 3-128"});
        for (const auto& point : request.points)
          if (!std::isfinite(point.x) || !std::isfinite(point.y)) return finish(invalid("Points must be finite"));
      }
      std::optional<Uuid> source;
      if (kind == PaintEditKind::select) {
        const auto op = request.select;
        const bool prompt = request.box.has_value() || !request.points.empty();
        if (op == PaintSelectOp::object && (!prompt || request.exclude.size() > kPaintSelectionPoints))
          return finish(LifecycleRefusal{"limit_exceeded", "object takes 1-128 points or a box, and up to 128 exclude points"});
        if (op == PaintSelectOp::quick && request.points.empty())
          return finish(LifecycleRefusal{"limit_exceeded", "quick takes a stroke of 1-128 points"});
        if (op == PaintSelectOp::magnetic && request.points.size() < 3)
          return finish(LifecycleRefusal{"limit_exceeded", "magnetic takes 3-128 anchor points"});
        if (!std::isfinite(request.diameter) || request.diameter < 1 || request.diameter > 2048 ||
            !std::isfinite(request.width) || request.width < 1 || request.width > 256)
          return finish(invalid("diameter must be 1-2048 and width 1-256 layer pixels"));
        const auto& refine = request.refine;
        const auto within = [](double value, double low, double high) { return std::isfinite(value) && value >= low && value <= high; };
        if (!within(request.radius, 1, kMaximumSelectionRefineRadius))
          return finish(invalid("radius must be 1-500 layer pixels"));
        if (!within(refine.radius, 0, kRefineEdgeMaximumRadius) || !within(refine.smooth, 0, kRefineEdgeMaximumSmooth) ||
            !within(refine.feather, 0, kRefineEdgeMaximumFeather) || !within(refine.contrast, 0, 1) ||
            !within(refine.shift_edge, -1, 1) || !within(refine.decontaminate, 0, 1))
          return finish(invalid("edge_radius 0-500, smooth 0-100, feather 0-250 layer pixels; contrast and decontaminate 0-1; "
                                "shift_edge -1 to 1"));
        const auto& match = request.color_match;
        if (op == PaintSelectOp::color && match.range == PixelColorRange::sampled && request.points.empty())
          return finish(LifecycleRefusal{"limit_exceeded", "color takes 1-128 sample points, or a range"});
        if (!within(match.tolerance, 0, 1) || !within(match.falloff, 0, 1))
          return finish(invalid("tolerance and falloff must be 0-1"));
        if (!within(request.path_tolerance, .5, 10)) return finish(invalid("path tolerance must be 0.5-10 layer pixels"));
        const bool named = op == PaintSelectOp::save || op == PaintSelectOp::load_saved || op == PaintSelectOp::delete_saved;
        if (named && (request.name.empty() || request.name.size() > kMaximumSavedSelectionName))
          return finish(invalid("name the saved selection (1-128 characters)"));
        const auto finite = [](const Point& p) { return std::isfinite(p.x) && std::isfinite(p.y); };
        if (!std::ranges::all_of(request.points, finite) || !std::ranges::all_of(request.exclude, finite) ||
            (request.box && !std::ranges::all_of(*request.box, finite)))
          return finish(invalid("Points must be finite"));
      }
      if (kind == PaintEditKind::select && (request.select == PaintSelectOp::load || request.select == PaintSelectOp::field)) {
        source = resolve(request.source);
        if (source && (request.select == PaintSelectOp::load ? !document.raster.find_paint_layer(*source) : !document.find_field(*source)))
          refuse(*source, "not_applicable");
        if (!receipt.refused.empty()) return refused();
      }
      context({*layer});
      const auto target = editor_.paint_layers.pixel_selection_target();
      const auto* painted = target ? session.document.raster.find_paint_layer(*target) : nullptr;
      const auto pixel = painted ? to_pixel(*target, painted->density) : std::nullopt;
      if (!pixel) return restore(inapplicable("The layer is hidden or has no Paint Layer"));
      receipt.layer = *target;
      if (kind == PaintEditKind::delete_pixels) { result = editor_.paint_layers.delete_selected_pixels(); break; }
      if (kind == PaintEditKind::copy_pixels) { result = editor_.paint_layers.copy_selected_pixels(); break; }
      if (kind == PaintEditKind::cut_pixels) { result = editor_.paint_layers.cut_selected_pixels(); break; }
      const auto* current = editor_.paint_layers.pixel_selection_for(*target);
      try {
        const auto domain = editor_.paint_layers.pixel_selection_domain(*target);
        // What Color Select and the smart modes read: the layer, or the rendered
        // visible or reference layers on its grid (the Fill tool's Sample).
        const auto selection_layer = [&]() -> PaintLayerIntent {
          auto sample = request.sample;
          std::vector<Uuid> references;
          if (sample == PaintFillSampleMode::references) {
            references = editor_.paint_layers.fill_references(*target);
            if (references.empty()) sample = PaintFillSampleMode::current;
          }
          if (sample == PaintFillSampleMode::current) return *painted;
          if (!sampler || !sampler->render) throw std::runtime_error("Rendered sampling is unavailable here");
          std::unordered_set<Uuid> kept;
          const auto collect = [&](const auto& self, const Uuid& node) -> void {
            kept.insert(node);
            if (const auto* children = session.document.children_of(node))
              for (const auto& child : *children) self(self, child);
          };
          for (const auto& root : references) collect(collect, root);
          auto scene = std::make_shared<const EvaluatedScene>(editor_.evaluation_.evaluator().scene());
          const auto count = scene->items.view().size();
          std::function<bool(const DrawItem&)> keep;
          if (sample == PaintFillSampleMode::references)
            keep = [kept](const DrawItem& item) { return kept.contains(item.owner) || kept.contains(item.source); };
          const PaintBackdrop backdrop(sampler->render(std::move(scene), count, *pixel, std::move(keep)));
          auto layer = *painted;
          layer.tiles = backdrop_paint_tiles(backdrop, domain);
          layer.indexed.reset();
          return layer;
        };
        switch (request.select) {
          case PaintSelectOp::none: result = editor_.paint_layers.deselect_pixels(false); break;
          case PaintSelectOp::reselect: result = editor_.paint_layers.deselect_pixels(true); break;
          case PaintSelectOp::all: {
            const std::array<Point, 2> corners{{{double(domain.x), double(domain.y)},
                                                {double(domain.x + domain.width), double(domain.y + domain.height)}}};
            result = editor_.paint_layers.set_pixel_selection(*target, shape_pixel_selection(PixelSelectionShape::rectangle, corners, false));
            break;
          }
          case PaintSelectOp::invert:
            if (!current) return restore(inapplicable("The layer has no active pixel selection to invert"));
            result = editor_.paint_layers.set_pixel_selection(*target, refine_pixel_selection(*current, PixelSelectionRefine::invert, 0, domain));
            break;
          case PaintSelectOp::shape: {
            for (const auto& point : request.points) points.push_back(transform_point(*pixel, world_of(point)));
            auto mask = shape_pixel_selection(request.shape, points, request.antialias);
            if (request.combine != PixelSelectionCombine::replace)
              mask = combine_pixel_selection(current ? *current : PixelMask{}, mask, request.combine);
            result = editor_.paint_layers.set_pixel_selection(*target, std::move(mask));
            break;
          }
          case PaintSelectOp::load:
            // A Paint Layer loads its own alpha; other sources need the desktop's branch rasterizer (excluded).
            result = editor_.paint_layers.load_pixel_selection(*source, request.combine, request.invert, {});
            break;
          case PaintSelectOp::grow:
          case PaintSelectOp::shrink:
          case PaintSelectOp::feather:
          case PaintSelectOp::smooth:
          case PaintSelectOp::border: {
            if (!current) return restore(inapplicable("The layer has no active pixel selection to change"));
            const auto refine_kinds = std::array{PixelSelectionRefine::grow, PixelSelectionRefine::shrink, PixelSelectionRefine::feather,
                PixelSelectionRefine::smooth, PixelSelectionRefine::border}[std::size_t(request.select) - std::size_t(PaintSelectOp::grow)];
            result = editor_.paint_layers.set_pixel_selection(*target,
                refine_pixel_selection(*current, refine_kinds, int(std::lround(request.radius)), domain), "Modify Selection");
            break;
          }
          case PaintSelectOp::refine_edge: {
            if (!current) return restore(inapplicable("The layer has no active pixel selection to refine"));
            // The Refine Edge brush strokes, in layer pixels, with the request's diameter.
            const auto stroke_mask = [&](const std::vector<Point>& stroke) {
              std::vector<Point> layer_stroke;
              for (const auto& point : stroke) layer_stroke.push_back(transform_point(*pixel, world_of(point)));
              return brush_stroke_pixel_mask(layer_stroke, request.diameter / 2);
            };
            application::RefineEdgeInput input{*painted, *current, stroke_mask(request.points), stroke_mask(request.exclude),
                                               domain, request.refine, request.refine_output};
            // Without an Edge Radius or brush strokes nothing is solved, so no GPU is needed.
            auto outcome = application::refine_edge(input, sampler ? sampler->refine_edge : RefineEdgeMatteSolver{});
            switch (request.refine_output) {
              case RefineEdgeOutput::selection:
                result = editor_.paint_layers.set_pixel_selection(*target, std::move(outcome.mask), "Refine Edge");
                break;
              case RefineEdgeOutput::paint_layer:
                result = editor_.paint_layers.add_refined_layer(*target, outcome.pixels ? std::move(*outcome.pixels) : PaintTileMap{});
                break;
              case RefineEdgeOutput::mask:
              case RefineEdgeOutput::paint_field:
                result = editor_.paint_layers.add_selection_field(*target, outcome.field ? std::move(*outcome.field) : PaintFieldGrid{},
                                                                  request.refine_output == RefineEdgeOutput::mask);
                break;
            }
            break;
          }
          case PaintSelectOp::color: {
            for (const auto& point : request.points) points.push_back(transform_point(*pixel, world_of(point)));
            const auto active_layer = selection_layer();
            PixelColorDistances distances(painted->indexed && request.sample == PaintFillSampleMode::current
                                              ? editor_.paint_layers.paint_layer_pixels(*target).value_or(PaintTileMap{})
                                              : active_layer.tiles,
                                          domain, points, request.color_match.range);
            auto mask = color_pixel_selection(distances, points, request.color_match);
            if (request.antialias) mask = refine_pixel_selection(mask, PixelSelectionRefine::feather, 1, {});
            if (mask.empty() && request.combine != PixelSelectionCombine::subtract)
              return restore(inapplicable("Nothing matches there"));
            if (request.combine != PixelSelectionCombine::replace)
              mask = combine_pixel_selection(current ? *current : PixelMask{}, mask, request.combine);
            result = editor_.paint_layers.set_pixel_selection(*target, std::move(mask));
            break;
          }
          case PaintSelectOp::field: {
            const auto captured = application::capture_field_selection(editor_, *source, *target);
            auto mask = application::field_selection_mask(captured);
            if (request.invert) mask = refine_pixel_selection(mask, PixelSelectionRefine::invert, 0, domain);
            if (request.combine != PixelSelectionCombine::replace)
              mask = combine_pixel_selection(current ? *current : PixelMask{}, mask, request.combine);
            result = editor_.paint_layers.set_pixel_selection(*target, std::move(mask), "Selection from Field");
            break;
          }
          case PaintSelectOp::path:
            if (!current) return restore(inapplicable("The layer has no active pixel selection to trace"));
            result = editor_.paint_layers.make_path_from_selection(*target, request.path_tolerance);
            break;
          case PaintSelectOp::save:
            if (!current) return restore(inapplicable("There is no active pixel selection to save"));
            result = editor_.paint_layers.save_pixel_selection(request.name);
            break;
          case PaintSelectOp::load_saved:
          case PaintSelectOp::delete_saved: {
            const auto& saved = session.document.saved_pixel_selections();
            if (std::ranges::none_of(saved, [&](const auto& entry) {
                  return entry.id.text() == request.name || entry.name == request.name;
                }))
              return restore(inapplicable("No saved selection is called \"" + request.name + '"'));
            result = request.select == PaintSelectOp::load_saved
                ? editor_.paint_layers.load_saved_pixel_selection(request.name, request.combine, request.invert)
                : editor_.paint_layers.delete_saved_pixel_selection(request.name);
            break;
          }
          case PaintSelectOp::object:
          case PaintSelectOp::subject:
          case PaintSelectOp::quick:
          case PaintSelectOp::magnetic: {
            // The desktop's smart modes, run to completion on the sampled pixels.
            const auto layer_point = [&](Point point) { return transform_point(*pixel, world_of(point)); };
            const auto sampled = selection_layer();
            PixelMask mask;
            std::optional<bool> ai;
            if (request.select == PaintSelectOp::quick) {
              for (const auto& point : request.points) points.push_back(layer_point(point));
              mask = application::quick_select_pixels(sampled, domain, points, request.diameter / 2);
            } else if (request.select == PaintSelectOp::magnetic) {
              const auto edges = application::edge_cost_map(sampled, domain);
              std::vector<Point> anchors;
              for (const auto& point : request.points)
                anchors.push_back(edges->to_layer(application::snap_to_edge(*edges, edges->to_cells(layer_point(point)), request.width)));
              points.push_back(anchors.front());
              for (std::size_t i = 1; i < anchors.size(); ++i) {
                auto wire = application::live_wire_path(*edges, edges->to_cells(anchors[i - 1]), edges->to_cells(anchors[i]));
                for (auto& wire_point : wire) wire_point = edges->to_layer(wire_point);
                points.insert(points.end(), wire.begin() + (wire.empty() ? 0 : 1), wire.end());
              }
              mask = shape_pixel_selection(PixelSelectionShape::lasso, points, request.antialias);
            } else {
              const auto image = application::smart_selection_image(sampled, domain);
              application::SmartSelectionResult found;
              if (request.select == PaintSelectOp::subject) found = application::select_subject_pixels(*image);
              else {
                application::ObjectSelectionPrompt prompt;
                for (const auto& point : request.points) prompt.include.push_back(layer_point(point));
                for (const auto& point : request.exclude) prompt.exclude.push_back(layer_point(point));
                if (request.box) {
                  const auto a = layer_point((*request.box)[0]), b = layer_point((*request.box)[1]);
                  prompt.box = Rect{std::min(a.x, b.x), std::min(a.y, b.y), std::abs(b.x - a.x), std::abs(b.y - a.y)};
                }
                found = application::select_object_pixels(*image, prompt);
              }
              mask = std::move(found.mask);
              ai = found.ai;
            }
            if (mask.empty() && request.combine != PixelSelectionCombine::subtract)
              return restore(inapplicable("Nothing was found to select there"));
            if (request.combine != PixelSelectionCombine::replace)
              mask = combine_pixel_selection(current ? *current : PixelMask{}, mask, request.combine);
            result = editor_.paint_layers.set_pixel_selection(*target, std::move(mask));
            if (result.ok && ai) result.message = *ai ? "Segmented with the AI model" : "Segmented by color";
            break;
          }
        }
      } catch (const std::exception& error) { result = {false, error.what()}; }
      break;
    }
    case PaintEditKind::fill_reference:
      if (!targets()) return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 16 targets"});
      for (const auto& id : ids)
        if (!document.object_of(id)) refuse(id, "not_applicable");
        else if (document.effective_lock(id, LockScope::selection)) refuse(id, "locked");
      if (!receipt.refused.empty()) return refused();
      result = editor_.paint_layers.set_fill_reference(ids, request.value);
      break;
    case PaintEditKind::clear:
    case PaintEditKind::liquify_snapshot:
    case PaintEditKind::liquify_snapshot_clear:
    case PaintEditKind::layer_settings: {
      if (!targets()) return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 16 Paint Layers"});
      for (const auto& id : ids)
        if (!document.raster.find_paint_layer(id)) refuse(id, "not_applicable");
        else if (document.effective_lock(id, LockScope::full_branch)) refuse(id, "locked");
      if (!receipt.refused.empty()) return refused();
      if (kind == PaintEditKind::clear) { result = editor_.paint_layers.clear_paint_layers(ids); break; }
      if (kind == PaintEditKind::liquify_snapshot || kind == PaintEditKind::liquify_snapshot_clear) {
        for (const auto& id : ids) {
          if (kind == PaintEditKind::liquify_snapshot) editor_.paint_layers.set_liquify_snapshot(id, document.raster.find_paint_layer(id)->tiles);
          else editor_.paint_layers.clear_liquify_snapshot(id);
        }
        break;
      }
      const int given = int(request.format.has_value()) + int(request.resampling.has_value()) + int(request.density.has_value());
      if (given != 1) return finish(invalid("Give exactly one of format, resampling or density"));
      if (request.density && !within(*request.density, kMinimumPaintDensity, kMaximumPaintDensity))
        return finish(LifecycleRefusal{"out_of_range", "density is 0.25-8 pixels per unit"});
      result = request.format ? editor_.paint_layers.set_paint_layer_format(ids, *request.format)
             : request.resampling ? editor_.paint_layers.set_paint_layer_resampling(ids, *request.resampling)
             : editor_.paint_layers.set_paint_layer_density(ids, *request.density);
      break;
    }
    case PaintEditKind::live_fill: {
      if (!unit_color(request.color) || !within(request.gap, 0, kLivePaintMaximumGap) ||
          !std::isfinite(request.point.x) || !std::isfinite(request.point.y))
        return finish(invalid("color components are 0-1, gap 0-10000, point finite"));
      if (!request.group.empty()) {
        const auto group = resolve(request.group);
        if (group && !(document.find_group(*group) && document.find_group(*group)->live_paint)) refuse(*group, "not_applicable");
        else if (group && document.effective_lock(*group, LockScope::hierarchy)) refuse(*group, "locked");
        if (!receipt.refused.empty()) return refused();
        result = editor_.paint_layers.paint_live_face(*group, world_of(request.point), request.color, request.clear);
        break;
      }
      context({});  // the canvas's vector fill: the clicked group, or a new one from the line art under the point
      result = editor_.paint_layers.fill_vector_at(world_of(request.point), request.color, request.gap, request.clear);
      break;
    }
    case PaintEditKind::paste_pixels: {  // Edit › Paste of copied pixels: a new Paint Layer above `layer`
      const auto anchor = resolve(request.layer);
      if (anchor && !document.object_of(*anchor)) refuse(*anchor, "not_applicable");
      if (!receipt.refused.empty()) return refused();
      if (!anchor) return finish(invalid("layer names the object to paste above"));
      if (!PaintLayerCommands::has_copied_pixels()) return finish(inapplicable("No pixels have been copied"));
      context({*anchor});
      result = editor_.paint_layers.paste_pixels();
      break;
    }
    case PaintEditKind::fill_new_layer:
      if (!unit_color(request.color) || !within(request.opacity, 0, 1) || !std::isfinite(request.point.x) || !std::isfinite(request.point.y))
        return finish(invalid("color/opacity are 0-1, point finite"));
      context({});  // as the canvas with nothing selected
      result = editor_.paint_layers.fill_without_layer(world_of(request.point), request.color, request.opacity, 0, false, {},
                                                       sampler ? sampler->rasterize : BranchRasterizer{});
      break;
    case PaintEditKind::expand:
      if (!targets()) return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 16 Live Fill groups"});
      for (const auto& id : ids)
        if (!(document.find_group(id) && document.find_group(id)->live_paint)) refuse(id, "not_applicable");
        else if (document.effective_lock(id, LockScope::hierarchy)) refuse(id, "locked");
      if (!receipt.refused.empty()) return refused();
      result = editor_.paint_layers.expand_live_paint(ids);
      break;
    case PaintEditKind::rasterize_images:  // API-037: the image inspector's Rasterize Image on the targets
      if (!targets()) return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 16 images or videos"});
      for (const auto& id : ids)
        if (const auto* image = document.raster.find_image(id); !image || is_editorial_audio(*image)) refuse(id, "not_applicable");
        else if (document.effective_lock(id, LockScope::full_branch)) refuse(id, "locked");
      if (!receipt.refused.empty()) return refused();
      if (!sampler || !sampler->rasterize) return finish(LifecycleRefusal{"operation_failed", "The output renderer is unavailable"});
      context(ids);
      result = editor_.paint_layers.rasterize_images(sampler->rasterize);
      break;
    case PaintEditKind::rasterize:  // API-043: Edit › Rasterize (Copy) of the targets' branches at the current frame
      if (!targets()) return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 16 objects"});
      for (const auto& id : ids)
        if (const auto* image = document.raster.find_image(id); image && is_editorial_audio(*image)) refuse(id, "not_applicable");
      if (!receipt.refused.empty()) return refused();
      if (!sampler || !sampler->rasterize) return finish(LifecycleRefusal{"operation_failed", "The output renderer is unavailable"});
      context(ids);
      result = editor_.paint_layers.rasterize_selection(sampler->rasterize, request.keep_source);
      break;
    case PaintEditKind::merge_layers:  // Convert › Merge Paint Layers of the sibling targets at the current frame
      if (!targets()) return finish(LifecycleRefusal{"limit_exceeded", "Name 2 to 16 Paint Layers under the same parent"});
      for (const auto& id : ids)
        if (!document.raster.find_paint_layer(id)) refuse(id, "not_applicable");
        else if (document.effective_lock(id, LockScope::full_branch)) refuse(id, "locked");
      if (!receipt.refused.empty()) return refused();
      if (ids.size() < 2) return finish(LifecycleRefusal{"limit_exceeded", "Name 2 to 16 Paint Layers under the same parent"});
      if (!sampler || !sampler->rasterize) return finish(LifecycleRefusal{"operation_failed", "The output renderer is unavailable"});
      context(ids);
      if (editor_.paint_layers.mergeable_paint_layers().size() != ids.size())
        return restore(LifecycleRefusal{"not_applicable", "The Paint Layers must share one parent"});
      result = editor_.paint_layers.merge_paint_layers(sampler->rasterize);
      break;
    case PaintEditKind::apply_scale:  // Edit › Apply Scale on the targets (images and Paint Layers)
      if (!targets()) return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 16 images or Paint Layers"});
      for (const auto& id : ids) {
        const auto* image = document.raster.find_image(id);
        const bool still = image ? !image->video && !image->gltf && !is_editorial_audio(*image)
                                 : document.raster.find_paint_layer(id) != nullptr;
        if (!still) refuse(id, "not_applicable");
        else if (document.effective_lock(id, LockScope::transform)) refuse(id, "locked");
      }
      if (!receipt.refused.empty()) return refused();
      if (!sampler || !sampler->rasterize) return finish(LifecycleRefusal{"operation_failed", "The output renderer is unavailable"});
      context(ids);
      result = editor_.paint_layers.apply_scale(sampler->rasterize);
      break;
    case PaintEditKind::trim: {  // Edit › Trim on the targets, or on everything with `all`
      if (request.all ? !request.targets.empty() : !targets())
        return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 16 images or Paint Layers, or use all without targets"});
      if (request.all) {
        ids = trim_targets(document);
      } else {
        for (const auto& id : ids)
          if (!trim_applies(document, id)) refuse(id, "not_applicable");
        if (!receipt.refused.empty()) return refused();
      }
      if (!sampler || !sampler->rasterize) return finish(LifecycleRefusal{"operation_failed", "The output renderer is unavailable"});
      if (!request.all) context(ids);
      const auto report = editor_.paint_layers.trim_to_bounds(sampler->rasterize, ids, request.trim_bounds);
      result = report.result;
      receipt.trimmed = report.trimmed;
      for (const auto& skip : report.skipped) receipt.skipped.push_back({std::string(skip.id.text()), {}, skip.code});
      receipt.message = result.message;  // also when nothing changed and no history step follows
      break;
    }
  }

  const bool recorded = session.history_revision != history;
  if (!result.ok || !recorded) {
    session.selection = selection;  // a refused command, or one that changed nothing: the caller's selection stays
    if (!result.ok) return finish(LifecycleRefusal{"operation_failed", result.message});
    receipt.committed = true;
    return finish();
  }
  if (session.selection != selection) ++session.selection_intent_generation;
  for (const auto& id : session.document.visible_order())
    if (!before.contains(id)) receipt.created.push_back(id);
  receipt.committed = true;
  receipt.history_recorded = true;
  receipt.label = std::string(editor_.session.undo_label());
  receipt.message = result.message;
  receipt.selection = session.selection.ordered;
  return finish();
}

}  // namespace vecto::core
