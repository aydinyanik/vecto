// Pixel Select's smart modes on the canvas: Object (hover, click, box and
// refining prompts) and Magnetic Lasso (live wire with automatic anchors).
// The algorithms live in application/smart_pixel_selection.hpp.
#include "product_canvas.hpp"
#include "vecto/application/matte_segmentation.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "../system_cursor.hpp"

namespace vecto::ui::windows {
namespace {

// Same click tolerance as the marquees, in logical view pixels.
constexpr double kObjectClickTolerance = 4.0;
// A click this close to the first Magnetic Lasso anchor closes the outline.
constexpr double kCloseDistance = 7.0;

core::PixelSelectionCombine combine_for(Qt::KeyboardModifiers mods, core::PixelSelectionCombine fallback) {
  const bool shift = mods.testFlag(Qt::ShiftModifier), alt = mods.testFlag(Qt::AltModifier);
  if (shift && alt) return core::PixelSelectionCombine::intersect;
  if (shift) return core::PixelSelectionCombine::add;
  if (alt) return core::PixelSelectionCombine::subtract;
  return fallback;
}

bool same_pixel(core::Point a, core::Point b) {
  return std::floor(a.x) == std::floor(b.x) && std::floor(a.y) == std::floor(b.y);
}

}  // namespace

std::shared_ptr<const application::SmartSelectionImage> ProductCanvas::cached_smart_image(
    const core::PaintLayerIntent& layer, const std::shared_ptr<const application::SampledPixels>& sample,
    core::PixelRect domain) const {
  if (!smart_image_ || smart_image_->layer != layer.id || smart_image_->domain != domain) return nullptr;
  if (smart_image_->sample != sample || !core::same_paint_tiles(smart_image_->tiles, layer.tiles)) return nullptr;
  return smart_image_->image;
}

void ProductCanvas::keep_smart_image(const core::Uuid& layer, const core::PaintTileMap& tiles,
                                     std::shared_ptr<const application::SampledPixels> sample,
                                     std::shared_ptr<const application::SmartSelectionImage> image) {
  if (!image) return;
  smart_image_ = SmartLayerImage{layer, tiles, std::move(sample), image->domain, std::move(image)};
}

application::PixelSelectionJob::Work ProductCanvas::smart_selection_work() const {
  const auto edit = *pixel_edit_;
  const auto options = pixel_options_;
  if (options.shape == core::PixelSelectionShape::object) {
    auto image = cached_smart_image(edit.source, edit.sample, edit.domain);
    return [edit, options, image](std::stop_token stop) {
      // The image is built without the stop token: the next prompt reuses it.
      const auto pixels = image ? image : application::smart_selection_image(
          application::SampledPixels::read(edit.source, edit.sample.get(), stop), edit.domain);
      auto object = application::select_object_pixels(*pixels, edit.prompt, stop);
      auto mask = std::move(object.mask);
      if (options.feather) mask = core::refine_pixel_selection(mask, core::PixelSelectionRefine::feather, options.feather, {}, stop);
      application::PixelSelectionResult result;
      result.mask = core::combine_pixel_selection(edit.original, mask, edit.combine, stop);
      result.image = pixels;
      result.ai = object.ai;
      return result;
    };
  }
  // Magnetic Lasso's live wire; the edge map is made once per gesture, one
  // cell per view pixel at the press (never finer than a layer pixel), so it
  // follows the edges on screen and Width is in view pixels. Its tiles are
  // built only where the search reads them, near the pointer.
  return [edit](std::stop_token stop) {
    auto edges = edit.edges;
    if (!edges) {
      const int step = std::clamp(int(std::floor(edit.view_scale)), 1, 256);
      edges = application::edge_cost_map(application::SampledPixels::read(edit.source, edit.sample.get(), stop),
                                         edit.domain, {}, step);
    }
    application::PixelSelectionResult result;
    result.edges = edges;
    const auto target = application::snap_to_edge(*edges, edges->to_cells(edit.wire_target), edit.wire_width);
    // The wire stays within Width of where the pointer went.
    std::vector<core::Point> trail;
    for (const auto& point : edit.trail) trail.push_back(edges->to_cells(point));
    auto path = application::live_wire_path(*edges, edges->to_cells(edit.points.back()), target, stop, trail,
                                            edit.wire_width + 2);
    for (auto& point : path) point = edges->to_layer(point);
    // The screen-sized cells find the edge; the outline is then placed on it
    // exactly, by the same search at one cell per layer pixel in a band one
    // coarse cell wide around that path.
    if (edges->step() > 1 && path.size() >= 2 && !stop.stop_requested()) {
      const auto& fine = edges->fine();
      std::vector<core::Point> guide;
      for (const auto& point : path) guide.push_back(fine.to_cells(point));
      auto refined = application::live_wire_path(fine, fine.to_cells(edit.points.back()), guide.back(), stop, guide,
                                                 edges->step() + 1.0);
      if (refined.size() >= 2) {
        for (auto& point : refined) point = fine.to_layer(point);
        path = std::move(refined);
      }
    }
    if (!path.empty()) path.front() = edit.points.back();
    result.path = std::move(path);
    return result;
  };
}

void ProductCanvas::request_object_hover(core::Point point) {
  const auto target = editor_.paint_layers.pixel_selection_target();
  const auto* layer = target ? editor_.session.document().raster.find_paint_layer(*target) : nullptr;
  if (!layer || editor_.session.transaction_active()) {
    object_hover_.reset();
    return;
  }
  // Anywhere inside the object already shown, a click picks the same object.
  std::shared_ptr<const application::SampledPixels> sample;
  core::PixelRect domain;
  try {
    domain = editor_.paint_layers.pixel_selection_domain(*target);
    sample = pixel_selection_sample(*target, domain);
  } catch (const std::exception&) {
    return;
  }
  if (object_hover_ && object_hover_->layer == *target && core::same_paint_tiles(object_hover_->tiles, layer->tiles) &&
      object_hover_->sample == sample &&
      object_hover_->generation == application::matte_segmentation_generation() &&
      object_hover_->mask.at(std::int64_t(std::floor(point.x)), std::int64_t(std::floor(point.y))) >= 128)
    return;
  if (object_hover_job_.busy()) {
    object_hover_waiting_ = point;
    return;
  }
  if (!domain.contains(int(std::floor(point.x)), int(std::floor(point.y)))) {
    object_hover_.reset();
    pixel_overlay_dirty_ = true;
    return;
  }
  auto image = cached_smart_image(*layer, sample, domain);
  object_hover_layer_ = *target;
  object_hover_tiles_ = layer->tiles;
  object_hover_sample_ = sample;
  object_hover_point_ = point;
  object_hover_job_.request([source = *layer, sample, domain, image, point](std::stop_token stop) {
    const auto pixels = image ? image : application::smart_selection_image(
        application::SampledPixels::read(source, sample.get(), stop), domain);
    application::ObjectSelectionPrompt prompt;
    prompt.include = {point};
    auto object = application::select_object_pixels(*pixels, prompt, stop);
    // The hover outline is drawn from contours: trace them here, off the UI thread.
    (void)object.mask.contours();
    application::PixelSelectionResult result;
    result.mask = std::move(object.mask);
    result.image = pixels;
    result.ai = object.ai;
    return result;
  });
}

void ProductCanvas::poll_object_hover() {
  auto result = object_hover_job_.poll();
  if (!result) return;
  const auto* layer = editor_.session.document().raster.find_paint_layer(object_hover_layer_);
  keep_smart_image(object_hover_layer_, object_hover_tiles_, object_hover_sample_, result->image);
  const bool showing = pixel_selection_tool_active_ && pixel_options_.shape == core::PixelSelectionShape::object && !pixel_edit_;
  const bool current = layer && core::same_paint_tiles(layer->tiles, object_hover_tiles_);
  if (result->error.empty() && current && showing && editor_.paint_layers.pixel_selection_target() == object_hover_layer_)
    object_hover_ = ObjectHover{object_hover_layer_, object_hover_tiles_, std::move(result->mask),
                                application::matte_segmentation_generation(), object_hover_point_, object_hover_sample_};
  else object_hover_.reset();
  pixel_overlay_dirty_ = true;
  if (const auto waiting = std::exchange(object_hover_waiting_, std::nullopt); waiting && showing) request_object_hover(*waiting);
}

bool ProductCanvas::object_selection_pointer(QPointF view, Qt::KeyboardModifiers mods, int phase) {
  const auto world = current_projection().view_to_world({view.x(), view.y()});
  setCursor(system_cursor(Qt::CrossCursor));
  if (!pixel_edit_ && phase == 1) {
    const auto target = editor_.paint_layers.pixel_selection_target();
    const auto to_world = target ? editor_.paint_layers.paint_pixels_to_world(*target) : std::nullopt;
    const auto from_world = to_world ? core::inverse(*to_world) : std::nullopt;
    if (from_world) request_object_hover(core::transform_point(*from_world, world));
    return true;
  }
  if (phase == 0 && pixel_edit_ && pixel_edit_->refining && !pixel_edit_->dragging) {
    auto& edit = *pixel_edit_;
    const bool shift = mods.testFlag(Qt::ShiftModifier), alt = mods.testFlag(Qt::AltModifier);
    if (shift != alt) {
      // Refining: Shift-click includes more, Alt-click excludes.
      (shift ? edit.prompt.include : edit.prompt.exclude).push_back(core::transform_point(edit.from_world, world));
      edit.included.push_back(shift);
      request_pixel_selection();
      pixel_overlay_dirty_ = true;
      return true;
    }
    // A plain click applies this object and starts the next prompt.
    finish_pixel_edit(true);
    if (pixel_edit_) return true;
  }
  if (phase == 0 && !pixel_edit_) {
    if (!prepare_pixel_edit()) return true;
    auto& edit = *pixel_edit_;
    // A click inside the highlighted object selects exactly that object: it
    // reuses the hover's prompt, and the highlight shows until the result.
    const auto press = core::transform_point(edit.from_world, world);
    const bool hovered = object_hover_ && object_hover_->layer == edit.source.id &&
        core::same_paint_tiles(object_hover_->tiles, edit.source.tiles) && object_hover_->sample == edit.sample &&
        object_hover_->generation == application::matte_segmentation_generation() &&
        object_hover_->mask.at(std::int64_t(std::floor(press.x)), std::int64_t(std::floor(press.y))) >= 128;
    edit.hover_point = hovered ? std::optional(object_hover_->point) : std::nullopt;
    edit.hover_mask = hovered ? object_hover_->mask : core::PixelMask{};
    object_hover_.reset();
    object_hover_waiting_.reset();
    edit.combine = combine_for(mods, pixel_options_.combine);
    edit.press = core::transform_point(edit.from_world, world);
    edit.press_view = view;
    edit.points = {edit.press, edit.press};
    edit.past_click_tolerance = false;
    edit.dragging = true;
    grabMouse();
    pixel_overlay_dirty_ = true;
    return true;
  }
  if (!pixel_edit_) return true;
  auto& edit = *pixel_edit_;
  const auto point = core::transform_point(edit.from_world, world);
  if (phase == 1 && edit.dragging) {
    const double moved = std::max(std::abs(view.x() - edit.press_view.x()), std::abs(view.y() - edit.press_view.y()));
    edit.past_click_tolerance = edit.past_click_tolerance || moved > kObjectClickTolerance;
    edit.points = {edit.press, point};
    pixel_overlay_dirty_ = true;
    return true;
  }
  if (phase == 2 && edit.dragging) {
    edit.dragging = false;
    if (QWidget::mouseGrabber() == this) releaseMouse();
    if (edit.past_click_tolerance) {
      // A drag boxes the object in.
      edit.prompt.box = core::Rect{std::min(edit.press.x, point.x), std::min(edit.press.y, point.y),
                                   std::abs(point.x - edit.press.x), std::abs(point.y - edit.press.y)};
    } else {
      edit.prompt.include.push_back(edit.hover_point.value_or(edit.press));
      edit.included.push_back(true);
      if (edit.hover_point && edit.combine == core::PixelSelectionCombine::replace && !pixel_options_.feather)
        pixel_preview_ = edit.hover_mask;
    }
    edit.points.clear();
    edit.refining = edit.released = true;
    pixel_bar_dirty_ = true;  // Refine Edge applies to the shown Object selection
    status_changed_(QStringLiteral("Object Select — finding the object…"));
    request_pixel_selection();
    pixel_overlay_dirty_ = true;
    return true;
  }
  if (phase == 3 && edit.refining) finish_pixel_edit(true);  // double-click applies
  return true;
}

bool ProductCanvas::magnetic_selection_pointer(QPointF view, Qt::KeyboardModifiers mods, int phase) {
  const auto world = current_projection().view_to_world({view.x(), view.y()});
  setCursor(system_cursor(Qt::CrossCursor));
  // Pen pressure narrows the edge search.
  const double pressure = std::clamp(pixel_pen_pressure_.value_or(0.0), 0.0, 1.0);
  const double width = pixel_options_.edge_width * (1 - .75 * pressure);
  if (!pixel_edit_) {
    if (phase != 0) return true;
    if (!prepare_pixel_edit()) return true;
    auto& edit = *pixel_edit_;
    edit.combine = combine_for(mods, pixel_options_.combine);
    const auto point = core::transform_point(edit.from_world, world);
    const auto beside = core::transform_point(edit.from_world, current_projection().view_to_world({view.x() + 1, view.y()}));
    edit.view_scale = std::max(1e-6, std::hypot(beside.x - point.x, beside.y - point.y));
    edit.points = {point};
    edit.anchors = {0};
    edit.wire_target = point;
    edit.wire_width = width;
    edit.press_view = view;
    edit.dragging = true;
    edit.past_click_tolerance = false;
    status_changed_(QStringLiteral("Magnetic Lasso — follow an edge; click adds an anchor, Backspace removes the last, "
                                   "Enter or double-click closes, Esc cancels"));
    request_pixel_selection();  // builds the edge map
    pixel_overlay_dirty_ = true;
    return true;
  }
  auto& edit = *pixel_edit_;
  const auto point = core::transform_point(edit.from_world, world);
  if (phase == 1) {
    edit.wire_target = point;
    edit.wire_width = width;
    const auto last = edit.trail.empty() ? edit.points.back() : edit.trail.back();
    if (std::hypot(point.x - last.x, point.y - last.y) >= edit.view_scale && edit.trail.size() < 4096) edit.trail.push_back(point);
    if (edit.dragging) {
      const double moved = std::max(std::abs(view.x() - edit.press_view.x()), std::abs(view.y() - edit.press_view.y()));
      edit.past_click_tolerance = edit.past_click_tolerance || moved > kObjectClickTolerance;
    }
    request_pixel_selection();
    pixel_overlay_dirty_ = true;
    return true;
  }
  if (phase == 3) {
    close_magnetic_selection();
    return true;
  }
  if (phase == 2) {
    // Traced with the button held (a pen drag), releasing closes the outline;
    // after a click, the outline keeps following the pointer.
    const bool traced = edit.dragging && edit.past_click_tolerance;
    edit.dragging = false;
    if (traced) close_magnetic_selection();
    return true;
  }
  if (phase != 0) return true;
  edit.press_view = view;
  edit.dragging = true;
  edit.past_click_tolerance = false;
  const auto first = current_projection().world_to_view(core::transform_point(edit.to_world, edit.points.front()));
  if (edit.points.size() + edit.wire.size() >= 3 && std::hypot(first.x - view.x(), first.y - view.y()) < kCloseDistance) {
    close_magnetic_selection();
    return true;
  }
  // A click fixes the wire up to here as a manual anchor.
  if (edit.wire.size() >= 2 && same_pixel(edit.wire.front(), edit.points.back()))
    edit.points.insert(edit.points.end(), edit.wire.begin() + 1, edit.wire.end());
  else edit.points.push_back(point);
  edit.anchors.push_back(edit.points.size() - 1);
  edit.wire.clear();
  edit.trail.clear();
  edit.wire_target = point;
  request_pixel_selection();
  pixel_overlay_dirty_ = true;
  return true;
}

void ProductCanvas::apply_magnetic_wire(std::vector<core::Point> path) {
  if (!pixel_edit_) return;
  auto& edit = *pixel_edit_;
  // A wire from an anchor that has since been fixed or removed is stale.
  if (path.size() < 2 || !same_pixel(path.front(), edit.points.back())) {
    edit.wire.clear();
    if (!path.empty()) request_pixel_selection();
    return;
  }
  // Path cooling: the start of the wire that stayed put since the last update is
  // settled; past the Frequency spacing it is fixed and ends in a new anchor.
  std::size_t common = 0;
  while (common < path.size() && common < edit.wire.size() && path[common] == edit.wire[common]) ++common;
  const double spacing = (8 + (100 - pixel_options_.frequency) * .6) * edit.view_scale;
  double length = 0;
  std::size_t settle = 0;
  for (std::size_t i = 1; i < common; ++i) {
    length += std::hypot(path[i].x - path[i - 1].x, path[i].y - path[i - 1].y);
    if (length >= spacing) {
      settle = i;
      break;
    }
  }
  if (settle > 0) {
    edit.points.insert(edit.points.end(), path.begin() + 1, path.begin() + std::ptrdiff_t(settle) + 1);
    edit.anchors.push_back(edit.points.size() - 1);
    path.erase(path.begin(), path.begin() + std::ptrdiff_t(settle));
    // The trail restarts at the new anchor.
    const auto anchor = edit.points.back();
    const auto nearest = std::ranges::min_element(edit.trail, {}, [&](const core::Point& p) {
      return std::hypot(p.x - anchor.x, p.y - anchor.y);
    });
    if (nearest != edit.trail.end()) edit.trail.erase(edit.trail.begin(), nearest + 1);
  }
  edit.wire = std::move(path);
}

void ProductCanvas::close_magnetic_selection() {
  if (!pixel_edit_ || pixel_edit_->commit) return;
  auto& edit = *pixel_edit_;
  if (edit.wire.size() >= 2 && same_pixel(edit.wire.front(), edit.points.back()))
    edit.points.insert(edit.points.end(), edit.wire.begin() + 1, edit.wire.end());
  edit.wire.clear();
  if (edit.points.size() < 3) {
    status_changed_(QStringLiteral("Trace at least three points before closing the Magnetic Lasso"));
    return;
  }
  edit.commit = edit.released = true;
  edit.dragging = false;
  request_pixel_selection();
}

bool ProductCanvas::smart_selection_key(int key) {
  auto& edit = *pixel_edit_;
  const bool remove = key == Qt::Key_Backspace || key == Qt::Key_Delete;
  const bool enter = key == Qt::Key_Return || key == Qt::Key_Enter;
  if (pixel_options_.shape == core::PixelSelectionShape::magnetic && !edit.commit) {
    if (enter) {
      close_magnetic_selection();
      return true;
    }
    if (!remove) return false;
    if (edit.anchors.size() <= 1) {
      finish_pixel_edit(false);
      return true;
    }
    edit.anchors.pop_back();
    edit.points.resize(edit.anchors.back() + 1);
    edit.wire.clear();
    edit.trail.clear();
    request_pixel_selection();
    pixel_overlay_dirty_ = true;
    return true;
  }
  if (pixel_options_.shape == core::PixelSelectionShape::object && edit.refining && !edit.commit && remove) {
    // Backspace takes back the newest refining point.
    if (!edit.included.empty()) {
      auto& points = edit.included.back() ? edit.prompt.include : edit.prompt.exclude;
      if (!points.empty()) points.pop_back();
      edit.included.pop_back();
    }
    if (edit.prompt.include.empty() && !edit.prompt.box) finish_pixel_edit(false);
    else request_pixel_selection();
    pixel_overlay_dirty_ = true;
    return true;
  }
  return false;
}

void ProductCanvas::append_smart_selection_overlay(renderer::CanvasOverlay& overlay, const core::AffineTransform& mapping) const {
  const auto shape = pixel_options_.shape;
  if (shape == core::PixelSelectionShape::object && !pixel_edit_ && object_hover_ && !object_hover_->mask.empty() &&
      editor_.paint_layers.pixel_selection_target() == object_hover_->layer) {
    // What a click would select, tinted like the Fill tool's hover preview.
    if (const auto to_world = editor_.paint_layers.paint_pixels_to_world(object_hover_->layer)) {
      overlay.fill_preview_contours = object_hover_->mask.contours();
      overlay.fill_preview_to_world = *to_world;
      overlay.fill_preview_color = core::Color{103 / 255.0, 181 / 255.0, 240 / 255.0, 1};
    }
  }
  if (!pixel_edit_ || pixel_edit_->transform || pixel_edit_->commit) return;
  const auto& edit = *pixel_edit_;
  if (shape == core::PixelSelectionShape::object) {
    for (const auto& p : edit.prompt.include) overlay.pixel_selection_anchors.push_back(core::transform_point(mapping, p));
    for (const auto& p : edit.prompt.exclude) overlay.pixel_selection_exclusions.push_back(core::transform_point(mapping, p));
    std::vector<core::Point> outline;
    if (edit.dragging && edit.past_click_tolerance && edit.points.size() == 2) {
      const auto a = edit.points[0], b = edit.points[1];
      outline = {a, {b.x, a.y}, b, {a.x, b.y}, a};
    } else if (edit.prompt.box && !edit.dragging) {
      const auto& r = *edit.prompt.box;
      outline = {{r.x, r.y}, {r.x + r.width, r.y}, {r.x + r.width, r.y + r.height}, {r.x, r.y + r.height}, {r.x, r.y}};
    }
    for (const auto& p : outline) overlay.pixel_selection_gesture.push_back(core::transform_point(mapping, p));
    return;
  }
  if (shape != core::PixelSelectionShape::magnetic) return;
  for (const auto& p : edit.points) overlay.pixel_selection_gesture.push_back(core::transform_point(mapping, p));
  if (edit.wire.size() >= 2 && same_pixel(edit.wire.front(), edit.points.back()))
    for (std::size_t i = 1; i < edit.wire.size(); ++i) overlay.pixel_selection_gesture.push_back(core::transform_point(mapping, edit.wire[i]));
  else overlay.pixel_selection_gesture.push_back(core::transform_point(mapping, edit.wire_target));
  for (const auto index : edit.anchors)
    if (index < edit.points.size()) overlay.pixel_selection_anchors.push_back(core::transform_point(mapping, edit.points[index]));
}

}  // namespace vecto::ui::windows
