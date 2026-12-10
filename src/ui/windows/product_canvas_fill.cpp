#include "product_canvas.hpp"
#include "object_context_menu.hpp"
#include "paint_field_brush.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include <QtWidgets/QApplication>
#include "../../renderer/skia_paint_backdrop.hpp"
#include "../system_cursor.hpp"

#include <bit>
#include <unordered_set>

// Fill tool (docs/features/fill.md): hover shows the region and its virtual gap
// closures; a click fills the previewed region at once, or computes it in place.
namespace vecto::ui::windows {
namespace {
// The fill a click or hover at (x, y) would make, from `walls` when they were
// built for the same seed color.
core::PaintFillPreview fill_region_at(const core::PaintFillSample& pixels, core::PixelRect domain,
    std::shared_ptr<const core::PaintFillWalls> walls, const core::PaintFillOptions& options, int x, int y,
    bool outlines, std::stop_token stop) {
  const auto seed = pixels.pixel(x, y);
  if (!walls || walls->seed_color != seed || walls->tolerance != options.tolerance ||
      walls->gap != (options.contiguous ? std::max(0.0, options.gap) : 0.0))
    walls = core::paint_fill_walls(pixels, domain, seed, options, stop);
  auto region = core::paint_fill_region(*walls, x, y, options, outlines, stop);
  return {std::move(walls), std::move(region)};
}
}  // namespace

void ProductCanvas::activate_fill_tool() {
  if (fill_tool_active_) return;
  activate_move_tool(false);
  fill_tool_active_ = true;
  if (!fill_timer_) {
    fill_timer_ = new QTimer(this);
    fill_timer_->setInterval(16);
    connect(fill_timer_, &QTimer::timeout, this, [this] { tick_fill_tool(); });
  }
  fill_timer_->start();
  setCursor(system_cursor(Qt::CrossCursor));
  setAccessibleDescription(QStringLiteral("Fill. Click a region to fill it with the paint color. With no Paint Layer selected, a click makes a new filled layer."));
  status_changed_(QStringLiteral("Fill — click to fill the selected Paint Layer; with none selected, a shape or the background makes a new filled layer"));
  update_overlays(); changed_();
}

void ProductCanvas::deactivate_fill_tool() {
  if (!fill_tool_active_) return;
  finish_fill_gesture(false);
  fill_tool_active_ = false;
  fill_job_.cancel();
  if (fill_timer_) fill_timer_->stop();
  fill_session_.reset();
  fill_preview_.reset();
  fill_hover_.reset();
  fill_requested_.reset();
  live_paint_hover_.reset();
}

void ProductCanvas::set_fill_tool_options(FillToolOptions options) {
  options.fill.tolerance = std::clamp(options.fill.tolerance, 0.0, 1.0);
  options.fill.gap = std::clamp(options.fill.gap, 0.0, 256.0);
  options.fill.expand_pixels = std::clamp(options.fill.expand_pixels, 0.0, 256.0);
  options.opacity = std::clamp(options.opacity, 0.0, 1.0);
  options.leftover_area = std::clamp(options.leftover_area, 1, 100000);
  if (options == fill_options_) return;
  fill_options_ = options;
  fill_job_.cancel();
  fill_session_.reset();
  fill_preview_.reset();
  fill_requested_.reset();
  if (fill_hover_ && pointer_view_) (void)fill_pointer(*pointer_view_, 1);
  fill_overlay_dirty_ = true;
}

ProductCanvas::SampleSources ProductCanvas::sample_sources(const core::Uuid& target, FillSample sample) const {
  SampleSources sources;
  sources.sample = sample;
  if (sample == FillSample::references) {
    sources.references = editor_.paint_layers.fill_references(target);
    if (sources.references.empty()) sources.sample = FillSample::current;
  }
  if (sources.sample == FillSample::current) return sources;
  const auto& document = editor_.session.document();
  const auto collect = [&](const auto& self, const core::Uuid& node) -> void {
    sources.kept.insert(node);
    if (const auto* children = document.children_of(node))
      for (const auto& child : *children) self(self, child);
  };
  for (const auto& root : sources.references) collect(collect, root);
  const auto keep = [&](const core::DrawItem& item) { return sources.kept.contains(item.owner) || sources.kept.contains(item.source); };
  for (const auto& item : editor_.frame.scene().items.view()) {
    if (sources.sample == FillSample::references && !keep(item)) continue;
    for (const auto* pointer : {static_cast<const void*>(item.path.get()), static_cast<const void*>(item.paint_raster.get()),
                                static_cast<const void*>(item.image_pixels.get()), static_cast<const void*>(item.text_paint_plan.get()),
                                static_cast<const void*>(item.appearance_layers.data())})
      sources.signature.push_back(reinterpret_cast<std::uintptr_t>(pointer));
    for (const double value : {item.world_matrix.a, item.world_matrix.b, item.world_matrix.c, item.world_matrix.d,
                               item.world_matrix.tx, item.world_matrix.ty})
      sources.signature.push_back(std::bit_cast<std::uintptr_t>(value));
  }
  return sources;
}

std::shared_ptr<const core::PaintBackdrop> ProductCanvas::sample_backdrop(const SampleSources& sources,
                                                                         const core::AffineTransform& to_pixel) const {
  const auto& scene = editor_.frame.scene();
  auto shared = std::make_shared<const core::EvaluatedScene>(scene);
  std::function<bool(const core::DrawItem&)> filter;
  if (sources.sample == FillSample::references)
    filter = [kept = sources.kept](const core::DrawItem& item) { return kept.contains(item.owner) || kept.contains(item.source); };
  return std::make_shared<const core::PaintBackdrop>(
      renderer::paint_sample_renderer(std::move(shared), scene.items.view().size(), to_pixel, std::move(filter)));
}

// Rebuilds the sample when the target, its placement, the frame or the sampled
// artwork changed; otherwise keeps it, so walls and previews stay valid.
bool ProductCanvas::prepare_fill_session() {
  // In Quick Mask the selection's layer takes the fill, and Current Layer
  // samples the mask itself.
  const bool quick_mask = quick_mask_painting();
  const auto target = quick_mask ? editor_.paint_layers.pixel_selection_target() : editor_.paint_layers.fill_target();
  const auto* layer = target ? editor_.session.document().raster.find_paint_layer(*target) : nullptr;
  const auto world = target ? editor_.session.displayed_document().world_matrix(*target) : std::nullopt;
  const auto inverse = world ? core::inverse(*world) : std::nullopt;
  if (!layer || !inverse) {
    fill_session_.reset();
    fill_preview_.reset();
    return false;
  }
  const auto d = layer->density;
  const auto to_pixel = core::compose({d, 0, 0, d, 0, 0}, *inverse);
  auto sources = sample_sources(*target, fill_options_.sample);
  const auto sample = sources.sample;
  auto signature = sources.signature;
  // Indexed Color layers sample as displayed (resolved tiles are cached, so
  // unchanged pixels keep their tile pointers).
  const auto shown = sample == FillSample::current && quick_mask ? quick_mask_tiles(*target)
      : sample == FillSample::current && layer->indexed
      ? editor_.paint_layers.paint_layer_pixels(*target).value_or(core::PaintTileMap{}) : layer->tiles;
  if (sample == FillSample::current)
    for (const auto& [key, tile] : shown) signature.push_back(reinterpret_cast<std::uintptr_t>(tile.get()));
  const auto frame = editor_.timeline.current_frame();
  if (fill_session_ && fill_session_->target == *target && fill_session_->frame == frame && fill_session_->sample == sample &&
      fill_session_->quick_mask == quick_mask && fill_session_->to_pixel == to_pixel && fill_session_->signature == signature)
    return true;
  FillSession session;
  session.target = *target;
  session.frame = frame;
  session.sample = sample;
  session.to_pixel = to_pixel;
  session.signature = std::move(signature);
  session.quick_mask = quick_mask;
  session.domain = editor_.paint_layers.pixel_selection_domain(*target);
  session.id = ++fill_session_ids_;
  if (sample == FillSample::current) {
    session.pixels = std::make_shared<const core::PaintFillSample>(shown);
    session.behind_lines = true;
    session.sources = quick_mask ? QStringLiteral("the Quick Mask") : QString::fromStdString(layer->name);
  } else {
    session.pixels = std::make_shared<const core::PaintFillSample>(sample_backdrop(sources, to_pixel));
    session.behind_lines = sample == FillSample::all || sources.kept.contains(*target);
    QStringList names;
    if (sample == FillSample::all) names.push_back(QStringLiteral("all visible layers"));
    for (const auto& root : sources.references)
      if (const auto* object = editor_.session.document().object_of(root)) names.push_back(QString::fromStdString(object->name));
    session.sources = names.join(QStringLiteral(", "));
  }
  if (quick_mask) session.behind_lines = false;
  status_changed_(QStringLiteral("Fill — filling %1, bounded by %2")
      .arg(quick_mask ? QStringLiteral("the Quick Mask (white selects, black deselects)") : QString::fromStdString(layer->name),
           session.sources));
  fill_session_ = std::move(session);
  fill_preview_.reset();
  fill_job_.cancel();
  fill_requested_.reset();
  return true;
}

bool ProductCanvas::fill_preview_covers(int x, int y) const {
  if (!fill_session_ || !fill_preview_ || fill_preview_->session != fill_session_->id) return false;
  const auto& result = *fill_preview_->result;
  return result.walls && result.walls->seed_color == fill_session_->pixels->pixel(x, y) && (result.region.at(x, y) & core::PaintFillRegion::kFlood);
}

void ProductCanvas::request_fill_preview(int x, int y) {
  if (!fill_session_) return;
  if (fill_job_.busy()) { fill_requested_ = {x, y}; return; }
  fill_requested_.reset();
  const auto& session = *fill_session_;
  const auto pixels = session.pixels;
  const auto walls = session.walls;
  const auto domain = session.domain;
  const auto options = fill_options_.fill;
  // A new session cancels this job, so a polled result always belongs to the current one.
  fill_job_.request([pixels, walls, domain, options, x, y](std::stop_token stop) {
    application::PixelSelectionResult result;
    result.fill = std::make_shared<const core::PaintFillPreview>(fill_region_at(*pixels, domain, walls, options, x, y, true, stop));
    return result;
  });
}

void ProductCanvas::tick_fill_tool() {
  if (const auto result = fill_job_.poll()) {
    if (result->fill && fill_session_) {
      fill_preview_ = FillPreview{fill_session_->id, result->fill};
      fill_session_->walls = result->fill->walls;
      fill_overlay_dirty_ = true;
    }
    if (fill_requested_) request_fill_preview(fill_requested_->first, fill_requested_->second);
  }
  if (isVisible() && std::exchange(fill_overlay_dirty_, false)) submit_scene();
}

core::PaintPixel ProductCanvas::fill_color() const {
  const auto color = core::color_in_space(paint_field_brush().color, core::ColorSpace::linear_srgb);
  const auto alpha = static_cast<float>(color.alpha * fill_options_.opacity);
  return {static_cast<float>(color.red) * alpha, static_cast<float>(color.green) * alpha,
          static_cast<float>(color.blue) * alpha, alpha};
}

// One fill step of the current gesture at layer pixel (x, y): the area (unless
// already filled by this gesture) and/or the line under it, by Apply To.
void ProductCanvas::apply_fill_at(int x, int y) {
  if (!fill_session_ || !fill_gesture_) return;
  auto& gesture = *fill_gesture_;
  const auto& session = *fill_session_;
  const auto color = fill_color();
  if (fill_options_.apply != FillApply::lines &&
      std::ranges::none_of(gesture.regions, [&](const auto& region) { return region->at(x, y) & core::PaintFillRegion::kFlood; })) {
    std::shared_ptr<const core::PaintFillRegion> region;
    if (fill_preview_covers(x, y)) {
      region = std::shared_ptr<const core::PaintFillRegion>(fill_preview_->result, &fill_preview_->result->region);
    } else {
      try {
        auto preview = std::make_shared<const core::PaintFillPreview>(
            fill_region_at(*session.pixels, session.domain, session.walls, fill_options_.fill, x, y, false, {}));
        fill_session_->walls = preview->walls;
        region = std::shared_ptr<const core::PaintFillRegion>(preview, &preview->region);
      } catch (const std::exception& error) {
        failed_(QString::fromUtf8(error.what()));
        return;
      }
    }
    if (!region->empty() && session.quick_mask) {
      try {
        core::PaintLayerIntent mask;
        mask.format = core::PaintPixelFormat::rgba8;
        mask.tiles = quick_mask_tiles(session.target);
        (void)stream_stroke_tiles(session.target, core::fill_paint_pixels(mask, *region, color, false, nullptr, fill_options_.target), true);
      } catch (const std::exception& error) {
        failed_(QString::fromUtf8(error.what()));
        return;
      }
      gesture.changed = true;
      gesture.regions.push_back(std::move(region));
    } else if (!region->empty()) {
      const auto result = editor_.paint_layers.stream_fill(session.target, *region, color, session.behind_lines, fill_options_.target,
                                                           paint_field_brush().swatch);
      if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
      gesture.changed = true;
      gesture.regions.push_back(std::move(region));
    }
  }
  if (fill_options_.apply != FillApply::areas && gesture.lines && color[3] > 0.F) {
    // The line layer may sit on its own pixel grid.
    const auto& lines = *gesture.lines;
    const auto world = core::transform_point(*core::inverse(session.to_pixel), {x + .5, y + .5});
    const auto pixel = core::transform_point(lines.to_pixel, world);
    const int lx = static_cast<int>(std::floor(pixel.x)), ly = static_cast<int>(std::floor(pixel.y));
    const auto* layer = editor_.session.document().raster.find_paint_layer(lines.id);
    if (!layer || !lines.domain.contains(lx, ly)) return;
    // Lines already in the fill color are skipped, so dragging along a line recolors it once.
    const core::PaintFillSample current(layer->indexed ? editor_.paint_layers.paint_layer_pixels(lines.id).value_or(core::PaintTileMap{})
                                                       : layer->tiles);
    const auto under = current.pixel(lx, ly);
    const auto target = core::PaintTile::encode_rgba8({color[0], color[1], color[2], color[3]}, .5F);
    if (under[3] > 0 && under[0] == std::uint8_t(target[0] * under[3] / 255) && under[1] == std::uint8_t(target[1] * under[3] / 255) &&
        under[2] == std::uint8_t(target[2] * under[3] / 255)) return;
    const auto result = editor_.paint_layers.stream_line_recolor(lines.id, lines.domain, lx, ly,
        color, fill_options_.fill.tolerance, paint_field_brush().swatch);
    if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
    gesture.changed = true;
  }
}

bool ProductCanvas::begin_fill_gesture() {
  if (editor_.session.transaction_active()) { status_changed_(QStringLiteral("Finish the current edit first")); return false; }
  // Quick Mask fills change only the selection, committed when the gesture ends.
  if (fill_session_->quick_mask) { fill_gesture_ = FillGesture{}; return true; }
  const auto started = editor_.session.begin_transaction("Fill");
  if (!started.ok) { failed_(QString::fromStdString(started.message)); return false; }
  FillGesture gesture;
  const auto sublayers = editor_.paint_layers.drawing_sublayers(fill_session_->target);
  if (const auto* layer = editor_.session.document().raster.find_paint_layer(sublayers.lines);
      layer && fill_options_.apply != FillApply::areas) {
    const auto world = editor_.session.displayed_document().world_matrix(sublayers.lines);
    if (const auto inverse = world ? core::inverse(*world) : std::nullopt) {
      const auto d = layer->density;
      gesture.lines = FillGesture::Lines{sublayers.lines, core::compose({d, 0, 0, d, 0, 0}, *inverse),
                                         editor_.paint_layers.pixel_selection_domain(sublayers.lines)};
    }
  }
  fill_gesture_ = std::move(gesture);
  return true;
}

void ProductCanvas::finish_fill_gesture(bool accept) {
  if (!fill_gesture_) return;
  // Lasso: every open area mostly inside the loop fills, each from its own seed.
  if (accept && fill_options_.mode == FillMode::lasso && fill_session_ && fill_gesture_->lasso.size() >= 3) {
    std::vector<core::Point> points;
    for (const auto& world : fill_gesture_->lasso) points.push_back(core::transform_point(fill_session_->to_pixel, world));
    try {
      const auto mask = core::shape_pixel_selection(core::PixelSelectionShape::lasso, points, false);
      auto options = fill_options_.fill;
      const auto walls = core::paint_fill_walls(*fill_session_->pixels, fill_session_->domain, {}, options);
      fill_session_->walls = walls;
      for (const auto& [x, y] : core::paint_fill_lasso_seeds(*walls, mask)) apply_fill_at(x, y);
    } catch (const std::exception& error) {
      failed_(QString::fromUtf8(error.what()));
      accept = false;
    }
  }
  const bool changed = fill_gesture_->changed;
  fill_gesture_.reset();
  if (fill_session_ && fill_session_->quick_mask) {
    if (accept && changed && quick_mask_tiles_) {
      const auto result = commit_quick_mask(fill_session_->target, *quick_mask_tiles_);
      if (!result.ok) failed_(QString::fromStdString(result.message));
    } else if (changed) quick_mask_tiles_.reset();  // drop the canceled fills
  }
  if (QWidget::mouseGrabber() == this) releaseMouse();
  if (editor_.session.transaction_active()) {
    const auto result = accept && changed ? editor_.session.commit_transaction() : editor_.session.cancel_transaction();
    if (!result.ok) failed_(QString::fromStdString(result.message));
  }
  fill_preview_.reset();
  fill_overlay_dirty_ = true;
  submit_scene(); changed_();
}

void ProductCanvas::fill_leftovers() {
  if (!fill_tool_active_) activate_fill_tool();
  if (!prepare_fill_session()) { status_changed_(QStringLiteral("Select an unlocked, visible Paint Layer or drawing first")); return; }
  if (fill_session_->quick_mask) { status_changed_(QStringLiteral("Fill Leftovers fills layer pixels; leave Quick Mask (Q) first")); return; }
  try {
    auto options = fill_options_.fill;
    options.gap = 0;
    options.contiguous = true;
    const auto walls = core::paint_fill_walls(*fill_session_->pixels, fill_session_->domain, {}, options);
    const auto result = editor_.paint_layers.fill_leftovers(fill_session_->target, *walls, fill_options_.leftover_area);
    if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
  } catch (const std::exception& error) {
    failed_(QString::fromUtf8(error.what()));
    return;
  }
  fill_preview_.reset();
  status_changed_(QStringLiteral("Filled leftover specks up to %1 pixels").arg(fill_options_.leftover_area));
  submit_scene(); changed_();
}

// phase 0 press, 1 move or hover, 2 release. A press starts one undoable
// gesture: a click, a drag across regions, or a lasso.
bool ProductCanvas::fill_pointer(QPointF view, int phase, Qt::MouseButton button) {
  if (!fill_tool_active_) return false;
  pointer_view_ = view;
  if (phase == 2) { finish_fill_gesture(true); return true; }
  if (phase == 0 && button != Qt::LeftButton) return true;
  const auto world = current_projection().view_to_world({view.x(), view.y()});
  // The session stays frozen while a gesture streams fills into the layer.
  if (!fill_gesture_ && !prepare_fill_session()) {
    // Without a Paint Layer a click makes one, or fills an existing Live Fill group.
    live_paint_pointer(world, phase);
    return true;
  }
  live_paint_hover_.reset();
  const auto pixel = core::transform_point(fill_session_->to_pixel, world);
  const int x = static_cast<int>(std::floor(pixel.x)), y = static_cast<int>(std::floor(pixel.y));
  if (phase == 0) {
    if (!begin_fill_gesture()) return true;
    grabMouse();
  }
  if (fill_gesture_ && fill_options_.mode == FillMode::lasso) {
    fill_gesture_->lasso.push_back(world);
    fill_overlay_dirty_ = true;
    return true;
  }
  if (!fill_session_->domain.contains(x, y)) {
    fill_hover_.reset();
    fill_overlay_dirty_ |= fill_preview_.has_value();
    if (!fill_gesture_) fill_preview_.reset();
    return true;
  }
  fill_hover_ = {x, y};
  if (fill_gesture_) {
    apply_fill_at(x, y);
    submit_scene();
    return true;
  }
  if (!fill_preview_covers(x, y)) request_fill_preview(x, y);
  return true;
}

// No Paint Layer selected: a click on a shape or the background makes a filled Paint
// Layer, and hover tints what it would fill. Inside a Live Fill group a click fills
// the area under it (Alt clears it), and hover tints the selected group's area.
bool ProductCanvas::live_paint_pointer(core::Point world, int phase) {
  if (phase == 0) {
    const bool clear = QApplication::keyboardModifiers().testFlag(Qt::AltModifier);
    const bool areas = fill_options_.mode != FillMode::lasso && fill_options_.apply != FillApply::lines;
    live_paint_hover_.reset();
    fill_overlay_dirty_ = true;
    if (!areas && !editor_.paint_layers.live_paint_target()) {
      status_changed_(QStringLiteral("Select a Paint Layer to use Lasso or Lines; a plain click makes a new filled layer"));
      return true;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto result = editor_.paint_layers.fill_without_layer(world, paint_field_brush().color, fill_options_.opacity,
                                                                fill_options_.fill.gap, clear, paint_field_brush().swatch,
                                                                installed_branch_rasterizer());
    QApplication::restoreOverrideCursor();
    if (!result.ok) status_changed_(QString::fromStdString(result.message));
    else if (result.message.empty()) status_changed_(QStringLiteral("Filled · Alt-click clears an area · Gap Size of a Live Fill group is in its Object tab"));
    else status_changed_(QStringLiteral("New Paint Layer “%1” · it is now selected, so the next click fills it").arg(QString::fromStdString(result.message)));
    submit_scene(); changed_();
    return true;
  }
  const auto group = editor_.paint_layers.live_paint_target();
  if (!group) {
    const auto preview = editor_.paint_layers.fill_layer_preview(world);
    const auto* shown = live_paint_hover_ && live_paint_hover_->face ? &*live_paint_hover_ : nullptr;
    const bool same = preview && shown && shown->view.to_world == preview->to_world && shown->face->paths == preview->outline->paths;
    if (same) return true;
    fill_overlay_dirty_ |= preview.has_value() || shown;
    if (preview) live_paint_hover_ = LivePaintHover{{}, 0, core::LivePaintView{nullptr, preview->to_world}, preview->outline};
    else live_paint_hover_.reset();
    return preview.has_value();
  }
  if (editor_.session.document().children_of(*group)->empty()) { live_paint_hover_.reset(); return false; }
  const auto generation = editor_.frame.scene().generation;
  if (!live_paint_hover_ || live_paint_hover_->group != *group || live_paint_hover_->generation != generation || !live_paint_hover_->view.faces) {
    const auto view = editor_.paint_layers.live_paint_view(*group);
    if (!view) { live_paint_hover_.reset(); return false; }
    live_paint_hover_ = LivePaintHover{*group, generation, *view, nullptr};
  }
  auto& hover = *live_paint_hover_;
  const auto to_group = core::inverse(hover.view.to_world);
  const auto face = to_group ? core::live_paint_face_at(*hover.view.faces, core::transform_point(*to_group, world)) : std::nullopt;
  std::shared_ptr<const core::PixelSelectionContours> contours;
  if (face) {
    auto rings = std::make_shared<core::PixelSelectionContours>();
    for (const auto& element : hover.view.faces->faces[*face].path->elements) {
      if (element.verb == core::PathVerb::move) rings->paths.push_back({element.points[0]});
      else if (element.verb == core::PathVerb::line) rings->paths.back().push_back(element.points[0]);
      else if (element.verb == core::PathVerb::close && !rings->paths.back().empty())
        rings->paths.back().push_back(rings->paths.back().front());
    }
    contours = std::move(rings);
  }
  fill_overlay_dirty_ |= (contours != nullptr) != (hover.face != nullptr) || (contours && face);
  hover.face = std::move(contours);
  return true;
}

void ProductCanvas::append_fill_overlay(renderer::CanvasOverlay& overlay) const {
  if (fill_gesture_ && !fill_gesture_->lasso.empty()) overlay.pixel_selection_gesture = fill_gesture_->lasso;
  if (fill_tool_active_ && live_paint_hover_ && live_paint_hover_->face) {
    overlay.fill_preview_contours = live_paint_hover_->face;
    overlay.fill_preview_to_world = live_paint_hover_->view.to_world;
    overlay.fill_preview_color = core::color_in_space(paint_field_brush().color, core::ColorSpace::srgb);
    return;
  }
  if (!fill_tool_active_ || !fill_session_ || !fill_preview_ || fill_preview_->session != fill_session_->id || !fill_hover_ ||
      fill_options_.mode == FillMode::lasso || fill_options_.apply == FillApply::lines)
    return;
  const auto& region = fill_preview_->result->region;
  const auto to_world = core::inverse(fill_session_->to_pixel);
  if (!region.outline || !to_world) return;
  overlay.fill_preview_contours = region.outline;
  overlay.fill_closure_contours = region.closures;
  overlay.fill_preview_to_world = *to_world;
  overlay.fill_preview_color = core::color_in_space(paint_field_brush().color, core::ColorSpace::srgb);
}

}  // namespace vecto::ui::windows
