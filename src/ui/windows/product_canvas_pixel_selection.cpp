#include "product_canvas.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/mask_commands.hpp"
#include "../system_cursor.hpp"
#include "object_context_menu.hpp"
#include "paint_field_brush.hpp"

namespace vecto::ui::windows {
void ProductCanvas::activate_pixel_selection_tool() {
  if (pixel_selection_tool_active_) return;
  activate_move_tool(false);
  pixel_selection_tool_active_ = true;
  if (!pixel_timer_) {
    pixel_timer_ = new QTimer(this);
    pixel_timer_->setInterval(16);
    connect(pixel_timer_, &QTimer::timeout, this, [this] { tick_pixel_selection(); });
  }
  pixel_timer_->start();
  pixel_animation_clock_.start();
  setCursor(system_cursor(Qt::CrossCursor));
  setAccessibleDescription(QStringLiteral("Pixel Select. Shift adds, Alt subtracts, Shift+Alt intersects. Enter applies; Escape cancels."));
  status_changed_(QStringLiteral("Pixel Select — choose a Paint Layer; Shift adds, Alt subtracts, Shift+Alt intersects"));
  update_overlays(); changed_();
}

void ProductCanvas::deactivate_pixel_selection_tool() {
  object_hover_job_.cancel();
  object_hover_.reset();
  object_hover_waiting_.reset();
  end_refine_edge(false);
  if (!pixel_selection_tool_active_ && !pixel_edit_) return;
  // An Object prompt being refined is a selection already shown: keep it.
  if (pixel_edit_ && pixel_edit_->refining && !pixel_edit_->transform) finish_pixel_edit(true);
  else if (pixel_edit_ && (pixel_edit_->transform || !pixel_edit_->commit)) finish_pixel_edit(false);
  pixel_selection_tool_active_ = false;
  // Keep ants moving while painting inside the retained selection.
}

void ProductCanvas::set_pixel_selection_options(PixelSelectionOptions options) {
  options.tolerance = std::clamp(options.tolerance, 0.0, 1.0);
  options.falloff = std::clamp(options.falloff, 0.0, 1.0);
  options.diameter = std::clamp(options.diameter, 1.0, 2048.0);
  options.feather = std::clamp(options.feather, 0, 256);
  options.edge_width = std::clamp(options.edge_width, 1.0, 256.0);
  options.frequency = std::clamp(options.frequency, 0.0, 100.0);
  const bool same_mode = options.shape == pixel_options_.shape;
  // A retune already running reruns with the newest options when it finishes.
  if (pixel_edit_ && pixel_edit_->retune && same_mode) {
    pixel_options_ = options;
    request_pixel_selection();
    return;
  }
  if (pixel_edit_ && !pixel_edit_->transform && !pixel_edit_->commit) {
    // An Object prompt or a Magnetic outline in progress survives option edits
    // in its own mode; the prompt reruns with them. A mode change keeps an
    // Object selection and drops other unfinished gestures.
    if (pixel_edit_->refining && same_mode) {
      pixel_options_ = options;
      request_pixel_selection();
      update_overlays();
      return;
    }
    if (!(same_mode && options.shape == core::PixelSelectionShape::magnetic)) finish_pixel_edit(pixel_edit_->refining);
  }
  if (!same_mode) {
    end_refine_edge(false);
    object_hover_job_.cancel();
    object_hover_.reset();
    object_hover_waiting_.reset();
  }
  const auto previous = std::exchange(pixel_options_, options);
  // Live retune: right after a selection, its options rerun it in place. Without
  // one, choosing a Color Range selects it at once.
  if (!pixel_edit_ && !retune_pixel_selection() && pixel_selection_tool_active_ &&
      options.shape == core::PixelSelectionShape::color && options.color_range != core::PixelColorRange::sampled &&
      options.color_range != previous.color_range && prepare_pixel_edit()) {
    pixel_edit_->combine = options.combine;
    pixel_edit_->commit = pixel_edit_->released = true;
    request_pixel_selection();
  }
  update_overlays();
}

bool ProductCanvas::prepare_pixel_edit() {
  const auto target = editor_.paint_layers.pixel_selection_target();
  if (!target) { status_changed_(QStringLiteral("Select one unlocked Paint Layer or exposed paint cel first")); return false; }
  if (editor_.session.transaction_active()) { status_changed_(QStringLiteral("Finish the current edit first")); return false; }
  const auto* layer = editor_.session.document().raster.find_paint_layer(*target);
  const auto world = editor_.session.displayed_document().world_matrix(*target);
  if (!layer || !world) return false;
  PixelEdit edit;
  edit.source = *layer;
  if (const auto* mask = editor_.paint_layers.pixel_selection_for(*target)) edit.original = *mask;
  edit.to_world = core::compose(*world, {1 / layer->density, 0, 0, 1 / layer->density, 0, 0});
  const auto inv = core::inverse(edit.to_world);
  if (!inv) return false;
  edit.from_world = *inv;
  edit.document_session = editor_.session.document_session_generation();
  edit.frame = editor_.timeline.current_frame();
  try {
    edit.sample = pixel_selection_sample(*target, editor_.paint_layers.pixel_selection_domain(*target));
  } catch (const std::exception& error) {
    failed_(QString::fromUtf8(error.what()));
    return false;
  }
  pixel_edit_ = std::move(edit);
  return true;
}

void ProductCanvas::tick_pixel_selection() {
  poll_content_fill();
  poll_object_hover();
  tick_refine_edge();
  if (pixel_edit_) {
    const auto& edit = *pixel_edit_;
    const auto* layer = editor_.session.document().raster.find_paint_layer(edit.source.id);
    if (editor_.session.document_session_generation() != edit.document_session || editor_.timeline.current_frame()!=edit.frame ||
        editor_.paint_layers.pixel_selection_target() != edit.source.id || !layer ||
        (edit.transform ? !editor_.session.transaction_active() : layer->tiles != edit.source.tiles)) {
      finish_pixel_edit(false); return;
    }
  }
  if (auto result = pixel_job_.poll(); result && pixel_edit_) {
    if (!result->error.empty()) {
      const auto message = QString::fromStdString(result->error);
      finish_pixel_edit(false); failed_(message); return;
    }
    if (auto& edit = *pixel_edit_; edit.transform) {
      core::ActionResult action{true, {}};
      if (result->floating) {
        edit.floating = std::move(result->floating);
        edit.preview_pending = false;
        action = editor_.paint_layers.stream_floating_pixels(edit.source.id, std::move(result->tiles),
            std::make_shared<const core::PaintFloatingPixels>(core::PaintFloatingPixels{*edit.floating, edit.matrix}));
        if (action.ok && edit.commit) request_pixel_transform();
      } else {
        edit.merged = true;
        action = editor_.paint_layers.stream_pixel_selection(edit.source.id, result->mask, std::move(result->tiles));
      }
      if (!action.ok) { finish_pixel_edit(false); failed_(QString::fromStdString(action.message)); return; }
      submit_scene();
    } else if (result->image) {
      keep_smart_image(edit.source.id, edit.source.tiles, edit.sample, result->image);
      pixel_preview_ = std::move(result->mask);
      const auto engine = result->ai ? QStringLiteral("AI") : QStringLiteral("by color");
      if (edit.refining)
        status_changed_(QStringLiteral("Object Select (%1) — Shift-click adds to the object, Alt-click removes, Backspace undoes a "
                                       "point, Enter applies, Esc cancels").arg(engine));
    } else if (pixel_options_.shape == core::PixelSelectionShape::magnetic && !edit.commit) {
      if (result->edges) edit.edges = result->edges;
      apply_magnetic_wire(std::move(result->path));
      pixel_overlay_dirty_ = true;
    } else pixel_preview_ = std::move(result->mask);
    if (pixel_request_pending_) { pixel_request_pending_=false; request_pixel_selection(); }
    else if (pixel_edit_->commit) finish_pixel_edit(true);
    // A command that waited for the Object selection to apply runs now.
    if (!pixel_edit_ && pixel_pending_command_) {
      const auto [command, amount] = *std::exchange(pixel_pending_command_, std::nullopt);
      pixel_selection_command(command, amount);
    }
  }
  if (pixel_edit_ && std::exchange(pixel_edit_->preview_pending, false) && !pixel_edit_->commit) {
    preview_pixel_transform();
    pixel_overlay_dirty_ = true;
  }
  if (pixel_animation_clock_.elapsed()>=50) {
    pixel_animation_clock_.restart();
    pixel_dash_phase_ = std::fmod(pixel_dash_phase_ + 1, 8.0F);
    // Only marching ants animate.
    const bool ants = !quick_mask_ && pixel_options_.display == core::PixelSelectionDisplay::marching_ants;
    pixel_overlay_dirty_ |= pixel_edit_.has_value() || (ants && editor_.paint_layers.pixel_selection_state().active);
  }
  if (isVisible() && std::exchange(pixel_overlay_dirty_,false)) submit_scene();
  // An Object selection started or ended: the bar's selection commands follow it.
  if (std::exchange(pixel_bar_dirty_, false) && paint_field_brush_changed()) paint_field_brush_changed()();
}

void ProductCanvas::finish_pixel_edit(bool accept) {
  if (!pixel_edit_) return;
  if (accept && pixel_edit_->transform && !pixel_edit_->merged) {
    // An unmoved transform changes nothing; otherwise merge once, then commit.
    if (pixel_edit_->matrix == pixel_edit_->start_matrix) accept = false;
    else {
      if (!pixel_edit_->commit) {
        // Show the release position before merging, or the result jumps to it.
        if (std::exchange(pixel_edit_->preview_pending, false)) {
          preview_pixel_transform();
          if (!pixel_edit_) return;
          submit_scene();
        }
        // Pixels merge onto the tiles the lift leaves; a pending lift requests it.
        if (!pixel_edit_->pixels || pixel_edit_->floating) request_pixel_transform();
      }
      pixel_edit_->commit = pixel_edit_->released = true;
      pixel_edit_->dragging = false;
      status_changed_(QStringLiteral("Applying pixel transform…")); return;
    }
  }
  if (accept && pixel_job_.busy()) {
    pixel_edit_->commit = true;
    pixel_edit_->released = true;
    pixel_edit_->dragging = false;
    status_changed_(QStringLiteral("Finishing pixel selection…")); return;
  }
  if (QWidget::mouseGrabber() == this) releaseMouse();
  pixel_job_.cancel();
  pixel_request_pending_=false;
  if (!accept) pixel_pending_command_.reset();
  const auto edit = std::move(*pixel_edit_);
  pixel_edit_.reset();
  core::ActionResult result{true, {}};
  if (edit.transform && edit.document_session == editor_.session.document_session_generation() && editor_.session.transaction_active())
    result = accept ? editor_.session.commit_transaction() : editor_.session.cancel_transaction();
  else if (accept && pixel_preview_) {
    result = editor_.paint_layers.set_pixel_selection(edit.source.id, *pixel_preview_, "Select Pixels", edit.retune);
    // The gesture stays live for retuning while the selection is its result.
    if (result.ok && edit.retunable) pixel_recipe_ = PixelRecipe{edit, *pixel_preview_};
    else if (result.ok) pixel_recipe_.reset();
  }
  pixel_preview_.reset();
  if (accept && result.ok && edit.transform && edit.pixels) {
    const auto* layer = editor_.session.document().raster.find_paint_layer(edit.source.id);
    const auto* mask = editor_.paint_layers.pixel_selection_for(edit.source.id);
    if (layer && mask) pixel_float_ = PixelFloat{edit.source, edit.original, *mask, edit.matrix, layer->tiles,
                                                 edit.base, edit.document_session, edit.frame, edit.duplicate};
  }
  if (!result.ok) failed_(QString::fromStdString(result.message));
  update_overlays(); submit_scene(); changed_();
}

void ProductCanvas::request_pixel_selection() {
  if (!pixel_edit_) return;
  if (pixel_job_.busy()) { pixel_request_pending_=true; return; }
  const auto shape = pixel_options_.shape;
  const bool smart = shape == core::PixelSelectionShape::object || shape == core::PixelSelectionShape::magnetic;
  if (shape == core::PixelSelectionShape::color || shape == core::PixelSelectionShape::paint || smart) {
    try { pixel_edit_->domain = editor_.paint_layers.pixel_selection_domain(pixel_edit_->source.id); }
    catch (const std::exception& error) { finish_pixel_edit(false); failed_(QString::fromUtf8(error.what())); return; }
  }
  pixel_edit_->ran = pixel_options_;
  if (smart && !(shape == core::PixelSelectionShape::magnetic && pixel_edit_->commit)) {
    pixel_edit_->retunable = shape == core::PixelSelectionShape::object;
    pixel_job_.request(smart_selection_work());
    return;
  }
  pixel_edit_->retunable = true;
  // Color distances are kept for Tolerance, Falloff and Contiguous changes and
  // rebuilt for new samples, a new Color Range or another Sample source.
  if (shape == core::PixelSelectionShape::color) {
    const auto& distances = pixel_edit_->distances;
    const bool range = pixel_options_.color_range != core::PixelColorRange::sampled;
    if (distances && (distances->range() != pixel_options_.color_range || distances->domain() != pixel_edit_->domain ||
                      (!range && pixel_edit_->distance_samples != pixel_edit_->points.size())))
      pixel_edit_->distances.reset();
  }
  if (!pixel_edit_->distances) pixel_edit_->distance_samples = pixel_edit_->points.size();
  auto& distances = pixel_edit_->distances;
  if (shape == core::PixelSelectionShape::color && !distances)
    distances = std::make_shared<core::PixelColorDistances>(core::PaintTileMap{}, core::PixelRect{}, std::span<const core::Point>{},
                                                            pixel_options_.color_range);
  const auto edit = *pixel_edit_;
  const auto options = pixel_options_;
  pixel_job_.request([edit, options](std::stop_token stop) {
    core::PixelMask mask;
    if (options.shape == core::PixelSelectionShape::color) {
      // The distances are built here, off the UI thread, on first use.
      auto& distances = *edit.distances;
      if (distances.domain() != edit.domain) {
        const auto layer = application::SampledPixels::read(edit.source, edit.sample.get(), stop);
        distances = core::PixelColorDistances(layer.tiles, edit.domain, edit.points, options.color_range);
      }
      const core::PixelColorMatch match{options.tolerance, options.falloff, options.contiguous, options.color_range};
      mask = core::color_pixel_selection(distances, edit.points, match, stop);
      if (options.antialias) mask = core::refine_pixel_selection(mask, core::PixelSelectionRefine::feather, 1, {}, stop);
    } else if (options.shape == core::PixelSelectionShape::paint) {
      const auto layer = application::SampledPixels::read(edit.source, edit.sample.get(), stop);
      mask = application::quick_select_pixels(layer, edit.domain, edit.points, options.diameter / 2, stop);
    } else mask = core::shape_pixel_selection(options.shape, edit.points, options.antialias, stop);
    if (options.feather) mask = core::refine_pixel_selection(mask, core::PixelSelectionRefine::feather, options.feather, {}, stop);
    return application::PixelSelectionResult{core::combine_pixel_selection(edit.original, mask, edit.combine, stop), {}, {}, {}};
  });
}

bool ProductCanvas::load_layer_selection(const core::Uuid& source, core::PixelSelectionCombine combine, bool invert) {
  if (!editor_.paint_layers.pixel_selection_target()) return false;
  if (pixel_transform_active()) { status_changed_(QStringLiteral("Apply or cancel the pixel transform first")); return true; }
  finish_pixel_edit(false);
  const auto result = windows::load_pixel_selection(editor_, source, combine, invert);
  if (!result.ok) failed_(QString::fromStdString(result.message));
  update_overlays(); changed_();
  return true;
}

void ProductCanvas::pixel_selection_command(const QString& command, int amount) {
  if (command == "apply") { finish_pixel_edit(true); return; }
  if (command == "cancel") { finish_pixel_edit(false); return; }
  end_refine_edge(false);
  // An Object selection still being refined is already shown, so commands act
  // on it: it is applied first, after its running prompt when one is pending.
  if (pixel_edit_ && pixel_edit_->refining && !pixel_edit_->transform && command != "none") {
    if (pixel_job_.busy()) {
      pixel_pending_command_ = {command, amount};
      finish_pixel_edit(true);
      return;
    }
    finish_pixel_edit(true);
  }
  finish_pixel_edit(false);
  if (command == "refine") {
    begin_refine_edge();
    return;
  }
  if (command == "copy" || command == "cut") {
    (void)copy_selected_pixels(command == "cut");
    return;
  }
  if (command == "mask") {
    // Mask Layer from Selection: the same command as the Create Mask button.
    if (!editor_.paint_layers.pixel_selection_target() ||
        !editor_.paint_layers.pixel_selection_for(*editor_.paint_layers.pixel_selection_target())) {
      status_changed_(QStringLiteral("Mask Layer needs a pixel selection on the selected Paint Layer"));
      return;
    }
    const auto result = editor_.masks.create_from_selection();
    if (!result.ok) failed_(QString::fromStdString(result.message));
    update_overlays(); submit_scene(); changed_();
    return;
  }
  if (command == "none" || command == "reselect") {
    const auto result = editor_.paint_layers.deselect_pixels(command == "reselect");
    if (!result.ok) status_changed_(QString::fromStdString(result.message));
    update_overlays(); changed_(); return;
  }
  if (!pixel_selection_tool_active_ && !pixel_move_active()) activate_pixel_selection_tool();
  if (!prepare_pixel_edit()) return;
  if (command == "subject") {
    // Select Subject replaces the selection with the layer's main subject.
    try { pixel_edit_->domain = editor_.paint_layers.pixel_selection_domain(pixel_edit_->source.id); }
    catch (const std::exception& error) { finish_pixel_edit(false); failed_(QString::fromUtf8(error.what())); return; }
    pixel_edit_->commit = pixel_edit_->released = true;
    const auto edit = *pixel_edit_;
    const auto feather = pixel_options_.feather;
    auto image = cached_smart_image(edit.source, edit.sample, edit.domain);
    status_changed_(QStringLiteral("Selecting the subject…"));
    pixel_job_.request([edit, feather, image](std::stop_token stop) {
      const auto pixels = image ? image : application::smart_selection_image(
          application::SampledPixels::read(edit.source, edit.sample.get(), stop), edit.domain);
      auto subject = application::select_subject_pixels(*pixels, stop);
      if (feather) subject.mask = core::refine_pixel_selection(subject.mask, core::PixelSelectionRefine::feather, feather, {}, stop);
      application::PixelSelectionResult result;
      result.mask = std::move(subject.mask);
      result.image = pixels;
      result.ai = subject.ai;
      return result;
    });
    return;
  }
  // Shrink keeps edges on the layer domain boundary where they are.
  if (command == "all" || command == "invert" || command == "shrink") {
    try { pixel_edit_->domain = editor_.paint_layers.pixel_selection_domain(pixel_edit_->source.id); }
    catch (const std::exception& error) { finish_pixel_edit(false); failed_(QString::fromUtf8(error.what())); return; }
  }
  if (command != "all" && pixel_edit_->original.empty()) { finish_pixel_edit(false); return; }
  const auto edit = *pixel_edit_;
  if (command == "delete") {
    const auto result = editor_.session.begin_transaction("Delete Selected Pixels");
    if (!result.ok) { finish_pixel_edit(false); return; }
    pixel_edit_->transform = pixel_edit_->pixels = true;
  }
  pixel_edit_->commit = pixel_edit_->released = true;
  pixel_job_.request([edit, command, amount](std::stop_token stop) {
    if (command == "delete") return application::PixelSelectionResult{edit.original, core::erase_selected_pixels(edit.source, edit.original, stop), {}, {}};
    if (command == "all") {
      const auto r = edit.domain;
      const std::array<core::Point, 2> p{{{double(r.x), double(r.y)}, {double(r.x + r.width), double(r.y + r.height)}}};
      return application::PixelSelectionResult{core::shape_pixel_selection(core::PixelSelectionShape::rectangle, p, false, stop), {}, {}, {}};
    }
    const auto kind = command == "invert" ? core::PixelSelectionRefine::invert
                      : command == "grow"   ? core::PixelSelectionRefine::grow
                      : command == "shrink" ? core::PixelSelectionRefine::shrink
                      : command == "smooth" ? core::PixelSelectionRefine::smooth
                      : command == "border" ? core::PixelSelectionRefine::border
                                            : core::PixelSelectionRefine::feather;
    return application::PixelSelectionResult{core::refine_pixel_selection(edit.original, kind, amount, edit.domain, stop), {}, {}, {}};
  });
}
} // namespace vecto::ui::windows
