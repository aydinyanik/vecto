#include "product_canvas.hpp"
#include "../tablet_input.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/application/color_harmony.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "appearance_color_edit_session.hpp"
#include "color_key_sliders.hpp"
#include "color_picker_support.hpp"
#include "color_set_flash.hpp"
#include "paint_color_sets.hpp"
#include "../system_cursor.hpp"
#include "color_key_preferences.hpp"

#include <chrono>

#include <QtGui/QGuiApplication>
#include <numbers>

namespace vecto::ui::windows {
bool ProductCanvas::freeform_key(QKeyEvent* event, bool press) {
  if (freeform_gesture_) {
    if (press && (event->key() == Qt::Key_Escape || event->matches(QKeySequence::Undo) || event->matches(QKeySequence::Redo))) {
      finish_freeform_gesture({}, true); event->accept(); return true;
    }
    if (freeform_gesture_->color) {
      if (event->key() == Qt::Key_C) {
        if (!press && !event->isAutoRepeat()) {
          const QPointF view = mapFromGlobal(vecto::ui::TabletInput::cursor_position());
          // A held button or pen keeps sampling after C is released; lifting it ends the gesture.
          if (freeform_gesture_->sample_pressed) freeform_gesture_->finish_after_sample = true;
          else if (color_key_tap(view)) cycle_color_key_channel(view);
          else finish_freeform_gesture(view);
        }
        event->accept(); return true;
      }
      if (event->key() == Qt::Key_Shift || event->key() == Qt::Key_Alt ||
          event->key() == Qt::Key_Control || event->key() == Qt::Key_Meta) {
        if (!event->isAutoRepeat()) freeform_color_mode(event->modifiers(), mapFromGlobal(vecto::ui::TabletInput::cursor_position()));
        // The brush ink's "+" badge follows Shift even when the mode did not change.
        if (event->key() == Qt::Key_Shift && freeform_gesture_ && freeform_gesture_->brush_color) show_freeform_hud();
        event->accept(); return true;
      }
    }
    return false;
  }
  if (!press || event->isAutoRepeat() || editor_.session.text_edit()) return false;
  const bool color_key = event->key() == Qt::Key_C && !(event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier));
  if (const auto context = freeform_context()) {
    if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
      const auto& points = editor_.appearance.selected_freeform_points(context->target.selection);
      if (points.empty()) return false;
      const auto result = editor_.appearance.delete_freeform_gradient_points(context->target.selection, points);
      if (!result.ok) failed_(QString::fromStdString(result.message));
      submit_scene_and_overlays(); changed_(); event->accept(); return true;
    }
  }
  if (!color_key) return false;
  const QPointF view = mapFromGlobal(vecto::ui::TabletInput::cursor_position());
  std::string label;
  auto gesture = color_key_gesture(view, label);
  if (!gesture) return false;
  begin_color_gesture(std::move(*gesture), label, event->modifiers(), view);
  event->accept(); return true;
}

// The colors hold-C edits: selected free-form points (with `hover`, the point under the pointer
// when none is selected), the Paint Brush ink, or the selected objects' Fill or Stroke.
std::optional<ProductCanvas::FreeformGesture> ProductCanvas::color_key_gesture(std::optional<QPointF> hover,
                                                                              std::string& label, bool slider) {
  if (const auto context = freeform_context()) {
    const auto previous = editor_.appearance.selected_freeform_points(context->target.selection);
    auto points = freeform_selected_points(*context);
    if (points.empty() && hover) {
      if (const auto hit = freeform_point_hit(*context, *hover); !hit.text().empty()) {
        editor_.appearance.select_freeform_points(context->target.selection, {hit});
        points = freeform_selected_points(*context);
      }
    }
    if (!points.empty()) {
      FreeformGesture gesture;
      gesture.context = *context; gesture.previous_selection = previous;
      const auto& selection = context->target.selection;
      for (const auto& point : points)
        gesture.color_slots.push_back({.address = {selection.target.id,
                                           core::freeform_point_animation_property(selection.entry, point.id, "color")},
                                       .color = point.color, .reference = gesture.color_slots.size()});
      label = "Adjust Gradient Point Color";
      return gesture;
    }
  }
  if (!color_key_available(slider)) return std::nullopt;
  if (paint_field_tool_active_) {
    if (!brush_color_key_available()) return std::nullopt;
    FreeformGesture gesture;
    gesture.brush_color = true;
    gesture.original_swatch = paint_field_brush().swatch;
    gesture.color_slots.push_back({.color = paint_field_brush().color});
    label.clear();
    return gesture;
  }
  FreeformGesture gesture;
  gesture.selection_colors = true; gesture.color_slots = object_color_slots();
  if (gesture.color_slots.empty()) return std::nullopt;
  label = "Adjust Color";
  return gesture;
}

// Paint Layer ink only; scalar Paint Fields have no color. A tablet stroke does not
// set mouseButtons(), so an open stroke is checked directly.
bool ProductCanvas::brush_color_key_available() const {
  return paint_field_tool_active_ && !paint_field_gesture_ && (paint_brush_tool_active() || paint_layer_selected());
}

// Paint tool Alt+click: the screen color under the pointer becomes the loose brush color, as a
// click while C is held does. Alpha stays the ink's own.
void ProductCanvas::sample_paint_brush_color() {
  if (paint_color_sampler_ && paint_color_sampler_->finishing()) return;
  const auto brush = paint_field_brush();
  const application::ColorSetColor original{brush.color, brush.swatch};
  auto sampled = std::make_shared<std::optional<core::Color>>();
  paint_color_sampler_ = std::make_unique<ScreenEyedropper>(*this, [sampled](core::Color color) { *sampled = color; });
  paint_color_sampler_->set_stable_source(true);
  if (!paint_color_sampler_->begin()) {
    paint_color_sampler_.reset();
    failed_(QStringLiteral("Desktop color sampling is unavailable on this display session."));
    return;
  }
  paint_color_sampler_->sample();
  paint_color_sampler_->finish([alive = QPointer<ProductCanvas>(this), sampled, original](bool ok) {
    if (!alive) return;
    if (alive->paint_color_sampler_) alive->paint_color_sampler_->release();
    if (!ok || !*sampled) {
      alive->failed_(QStringLiteral("The screen color could not be sampled."));
      return;
    }
    auto ink = paint_field_brush();
    auto color = **sampled;
    color.alpha = ink.color.alpha;
    ink.color = color;
    set_paint_field_brush_in_place(ink);
    sample_paint_color_set_to_loose(original, ink);
  });
}

bool ProductCanvas::color_key_available(bool slider) const {
  // A C press waits for every pointer button to be up; a slider press holds its own button.
  return camera_navigation_mode_ == CameraNavigationMode::edit && !move_shortcut_held_ && !editor_.session.text_edit() &&
      (slider || vecto::ui::TabletInput::buttons() == Qt::NoButton) && !editor_.session.transaction_active();
}

namespace {
constexpr double achromatic = 1.0e-7;

// The first few pixels along the drag direction do nothing, so pressing C never nudges the color.
constexpr double color_key_dead_zone = 4.0;
// A C press released sooner than this, having moved less than the slop, is a tap: it cycles the
// channel and undoes any nudge instead of adjusting.
constexpr auto color_key_tap_time = std::chrono::milliseconds(250);
constexpr double color_key_tap_slop = 12.0;

// The signed distance along the preferred drag direction, less the dead zone. Movement across
// that direction is ignored, so only one channel ever changes.
double color_key_drag(QPointF offset, ColorKeyDirection direction) {
  double along = 0.0;
  switch (direction) {
    case ColorKeyDirection::vertical: along = -offset.y(); break;
    case ColorKeyDirection::horizontal: along = offset.x(); break;
    case ColorKeyDirection::diagonal: along = (offset.x() - offset.y()) / std::numbers::sqrt2; break;
  }
  return std::copysign(std::max(0.0, std::abs(along) - color_key_dead_zone), along);
}

ColorKeyChannel next_color_key_channel(ColorKeyChannel channel) {
  switch (channel) {
    case ColorKeyChannel::hue: return ColorKeyChannel::saturation;
    case ColorKeyChannel::saturation: return ColorKeyChannel::lightness;
    case ColorKeyChannel::lightness: return ColorKeyChannel::hue;
  }
  return ColorKeyChannel::hue;
}

// The black and white rings keep the circle visible on any artwork.
QCursor color_key_cursor(const QColor& color, qreal ratio) {
  constexpr int size = 20;
  QPixmap pixmap(QSize(size, size) * ratio);
  pixmap.setDevicePixelRatio(ratio);
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setRenderHint(QPainter::Antialiasing);
  const QRectF circle(3, 3, size - 6, size - 6);
  painter.setPen(QPen(QColor(0, 0, 0, 200), 3.0)); painter.setBrush(Qt::NoBrush); painter.drawEllipse(circle);
  painter.setPen(QPen(Qt::white, 1.0)); painter.setBrush(QColor(color.red(), color.green(), color.blue()));
  painter.drawEllipse(circle);
  // Qt's xcb cursor takes the hotspot in physical pixels; other platforms scale it.
  const int hotspot = QGuiApplication::platformName() == QLatin1String("xcb") ? qRound(size * ratio / 2) : size / 2;
  return QCursor(pixmap, hotspot, hotspot);
}
}  // namespace

std::vector<ProductCanvas::ColorSlot> ProductCanvas::object_color_slots() const {
  std::vector<ColorSlot> result;
  const auto targets = color_key_targets ? color_key_targets() : std::vector<core::AppearanceEntrySelection>{};
  if (targets.empty()) return result;
  const auto& document = editor_.session.document();
  const auto& frame = editor_.session.evaluated_document();
  for (const auto& selection : targets) {
    const auto* entries = document.appearance.appearance_entries(selection.target);
    if (!entries) continue;
    const auto entry = std::ranges::find(*entries, selection.entry, &core::AppearanceEntry::id);
    if (entry == entries->end() || !entry->enabled) continue;
    const auto reference = result.size();
    const auto add = [&](std::string property) {
      core::AnimationPropertyAddress address{selection.target.id, std::move(property)};
      if (const auto color = application::color_edit_value(frame, address))
        result.push_back({.address = std::move(address), .color = *color, .reference = reference});
    };
    bool path = false;
    if (entry->kind == core::AppearanceEntryKind::fill && entry->material.type == core::FillMaterialType::freeform_gradient) {
      for (const auto& point : entry->material.freeform_points)
        add(core::freeform_point_animation_property(entry->id, point.id, "color"));
    } else if (const auto* stops = ramp_of(*entry, path)) {
      for (const auto& stop : *stops) add(core::gradient_stop_animation_property(entry->id, stop.id, "color", path));
    } else {
      add(core::appearance_color_animation_property(entry->id));
    }
  }
  return result;
}

void ProductCanvas::begin_color_gesture(FreeformGesture gesture, const std::string& label,
                                        Qt::KeyboardModifiers modifiers, QPointF view) {
  if (!gesture.brush_color) {
    const auto result = editor_.session.begin_transaction(label);
    if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
    gesture.transaction = true;
  }
  gesture.original_color = gesture.color_slots.front().color; gesture.anchor = view;
  gesture.color = true;
  gesture.press_view = view; gesture.pressed_at = std::chrono::steady_clock::now();
  gesture.direction = color_key_direction();
  gesture.sliders_open = freeform_hud_ && freeform_hud_->isVisible() && freeform_hud_->interactive();
  gesture.selection_generation = editor_.session.selection_intent_generation();
  gesture.session = editor_.session.document_session_generation();
  if (color_key_hues_.size() > 4096) color_key_hues_.clear();
  if (testAttribute(Qt::WA_SetCursor)) gesture.previous_cursor = cursor();
  // A slider drag belongs to the floater, which holds the pointer while its button is down.
  if (!gesture.slider) { grabMouse(); grabKeyboard(); }
  freeform_gesture_ = std::move(gesture);
  freeform_updates_.begin_gesture(); reanchor_freeform_color(view);
  freeform_color_mode(modifiers, view); show_freeform_hud();
}

void ProductCanvas::reanchor_freeform_color(QPointF view) {
  if (!freeform_gesture_) return;
  auto& gesture = *freeform_gesture_;
  const auto& frame = editor_.session.evaluated_document();
  auto& colors = gesture.color_slots;
  for (auto& slot : colors)
    if (gesture.brush_color) slot.color = paint_field_brush().color;
    else if (const auto color = application::color_edit_value(frame, slot.address)) slot.color = *color;
  for (auto& slot : colors) {
    const auto lch = core::animation_oklch(slot.color);
    // A neutral color with no remembered hue borrows its reference group's first chromatic hue, so
    // saturating a gray stop tints it toward its gradient instead of red.
    double hue = lch.hue;
    if (lch.chroma <= achromatic) {
      hue = 0.0;
      for (auto other = colors.begin() + static_cast<std::ptrdiff_t>(slot.reference);
           other != colors.end() && other->reference == slot.reference; ++other)
        if (const auto color = core::animation_oklch(other->color); color.chroma > achromatic) { hue = color.hue; break; }
    }
    const auto [remembered, inserted] = color_key_hues_.try_emplace(
        gesture.brush_color ? std::string{"paint-brush"} : slot.address.owner.text() + '|' + slot.address.property, hue);
    if (!inserted && lch.chroma > achromatic) remembered->second = lch.hue;
    slot.remembered_hue = &remembered->second; slot.hue = remembered->second;
  }
  gesture.anchor = view;
}

void ProductCanvas::freeform_color_mode(Qt::KeyboardModifiers modifiers, QPointF view) {
  if (!freeform_gesture_ || !freeform_gesture_->color || freeform_gesture_->finishing) return;
  auto& gesture = *freeform_gesture_;
  if (modifiers == gesture.modifiers) return;
  freeform_updates_.flush(view);
  if (!freeform_gesture_) return;
  gesture.modifiers = modifiers;
  reanchor_freeform_color(view); show_freeform_hud();
}

bool ProductCanvas::color_key_tap(QPointF view) const {
  if (!freeform_gesture_ || !freeform_gesture_->color) return false;
  const auto& gesture = *freeform_gesture_;
  if (gesture.sampled || gesture.sampling || gesture.finishing) return false;
  const double travel = std::max(gesture.travel, QLineF(gesture.press_view, view).length());
  return travel < color_key_tap_slop && std::chrono::steady_clock::now() - gesture.pressed_at < color_key_tap_time;
}

void ProductCanvas::cycle_color_key_channel(QPointF view) {
  if (!freeform_gesture_) return;
  auto& gesture = *freeform_gesture_;
  // The tap leaves no trace: the colors, their remembered hues and the history are as before.
  for (const auto& slot : gesture.color_slots) *slot.remembered_hue = slot.hue;
  const core::Color original = gesture.original_color;
  const double hue = gesture.color_slots.front().hue;
  const bool open = gesture.sliders_open;
  finish_freeform_gesture(view, true);
  // The first tap opens the sliders on the channel last used; taps while they are open cycle.
  if (open) color_key_channel_ = next_color_key_channel(color_key_channel_);
  persist_color_key_sliders(original, hue);
}

void ProductCanvas::sync_color_key_sampling(QPointF view) {
  if (!freeform_gesture_ || !freeform_gesture_->color || freeform_gesture_->finishing) return;
  auto& gesture = *freeform_gesture_;
  if (gesture.sample_pressed == gesture.sampling) return;
  freeform_updates_.flush(view);
  if (!freeform_gesture_) return;
  if (gesture.sample_pressed) {
    if (!freeform_sampler_) freeform_sampler_ = std::make_unique<ScreenEyedropper>(*this, [this](core::Color color) {
      if (!freeform_gesture_ || !freeform_gesture_->sampling) return;
      const auto& color_slots = freeform_gesture_->color_slots;
      const auto gamut = document_color_profile(*this);
      const auto sample = core::animation_oklch(color);
      std::vector<core::AnimationSample> values;
      for (std::size_t i = 0; i < color_slots.size(); ++i) {
        auto next = color;
        if (color_slots[i].reference != i) {
          const auto& reference = color_slots[color_slots[i].reference];
          const auto from = core::animation_oklch(reference.color);
          auto lch = core::animation_oklch(color_slots[i].color);
          lch.lightness = std::clamp(lch.lightness + sample.lightness - from.lightness, 0.0, 1.0);
          lch.chroma = std::max(0.0, lch.chroma + sample.chroma - from.chroma);
          lch.hue = core::wrap_color_hue(color_slots[i].hue + (sample.chroma > achromatic ? sample.hue - reference.hue : 0.0));
          next = application::gamut_map_oklch(core::animation_rgb(lch), gamut);
        }
        next.alpha = color_slots[i].color.alpha;
        values.push_back({{}, color_slots[i].address.owner, color_slots[i].address.property, next});
      }
      if (!apply_color_key_values(values)) { finish_freeform_gesture({}, true); return; }
      show_freeform_hud();
    });
    freeform_sampler_->set_stable_source(true);
    gesture.sampling = true;
    // Brush ink: a sample becomes the loose color; Shift+click adds it to the Color Set.
    gesture.sampled = true;
    if (QGuiApplication::queryKeyboardModifiers().testFlag(Qt::ShiftModifier)) gesture.add_to_set = true;
    // Hide the cross before capture so it never lands in the sampled screen.
    if (freeform_hud_) freeform_hud_->hide();
    if (!freeform_sampler_->begin()) {
      failed_(QStringLiteral("Desktop color sampling is unavailable on this display session."));
      finish_freeform_gesture({}, true); return;
    }
    freeform_sampler_->sample(); setCursor(system_cursor(Qt::CrossCursor));
  } else {
    gesture.finishing = true; freeform_sampler_->sample();
    freeform_sampler_->finish([alive = QPointer<ProductCanvas>(this)](bool ok) { if (alive) alive->freeform_sample_finished(ok); });
    return;
  }
  reanchor_freeform_color(view); show_freeform_hud();
}

void ProductCanvas::freeform_sample_finished(bool ok) {
  if (!freeform_gesture_) return;
  if (freeform_sampler_) freeform_sampler_->release();
  const bool finish = freeform_gesture_->finish_after_sample;
  freeform_gesture_->sampling = false; freeform_gesture_->finishing = false;
  const QPointF view = mapFromGlobal(vecto::ui::TabletInput::cursor_position());
  reanchor_freeform_color(view); freeform_updates_.begin_gesture();
  if (!ok) { failed_(QStringLiteral("The screen color could not be sampled.")); finish_freeform_gesture(view, true); }
  else if (finish) finish_freeform_gesture(view);
  else { sync_color_key_sampling(view); show_freeform_hud(); }
}

void ProductCanvas::update_freeform_color(QPointF view) {
  // A slider drag follows the floater's own pointer, not the canvas.
  if (!freeform_gesture_ || freeform_gesture_->slider || freeform_gesture_->sampling || freeform_gesture_->finishing) return;
  auto& gesture = *freeform_gesture_;
  gesture.travel = std::max(gesture.travel, QLineF(gesture.press_view, view).length());
  // Alt is fine adjustment, matching scrub fields.
  const double precision = gesture.modifiers.testFlag(Qt::AltModifier) ? .1 : 1.0;
  const double step = color_key_drag(view - gesture.anchor, gesture.direction) * precision;
  // Nothing is written until the drag leaves the dead zone. `moved` marks a color gesture that
  // has written, so returning to the anchor later restores the anchored colors.
  if (step == 0.0 && !gesture.moved) return;
  gesture.moved = true;
  // Hue turns 1° per pixel, saturation moves 1% and perceptual lightness 0.5%.
  const double scale = color_key_channel_ == ColorKeyChannel::hue ? 1.0
      : color_key_channel_ == ColorKeyChannel::saturation ? .01 : .005;
  const auto values = color_key_shift(step * scale);
  if (!apply_color_key_values(values)) { finish_freeform_gesture(view, true); return; }
  show_freeform_hud();
}

// Every color moves its active channel by `delta` (degrees for hue, a fraction for saturation and
// lightness) from where it was anchored, so gradients keep their spread.
std::vector<core::AnimationSample> ProductCanvas::color_key_shift(double delta) {
  std::vector<core::AnimationSample> values;
  if (!freeform_gesture_) return values;
  const auto gamut = document_color_profile(*this);
  for (const auto& slot : freeform_gesture_->color_slots) {
    double hue = slot.hue;
    core::Color color;
    switch (color_key_channel_) {
      case ColorKeyChannel::hue: {
        hue = core::wrap_color_hue(slot.hue + delta);
        const auto sv = application::okhsv_coordinates(slot.color, gamut);
        color = application::okhsv_color(hue, sv[0], sv[1], slot.color.alpha, gamut);
        break;
      }
      case ColorKeyChannel::saturation: {
        const auto sv = application::okhsv_coordinates(slot.color, gamut);
        color = application::okhsv_color(hue, std::clamp(sv[0] + delta, 0.0, 1.0), sv[1], slot.color.alpha, gamut);
        break;
      }
      case ColorKeyChannel::lightness: {
        auto lch = core::animation_oklch(slot.color);
        lch.hue = hue; lch.lightness = std::clamp(lch.lightness + delta, 0.0, 1.0);
        color = application::gamut_map_oklch(core::animation_rgb(lch), gamut);
        break;
      }
    }
    values.push_back({{}, slot.address.owner, slot.address.property, color});
    *slot.remembered_hue = hue;
  }
  return values;
}

bool ProductCanvas::apply_color_key_values(const std::vector<core::AnimationSample>& values) {
  if (freeform_gesture_->brush_color) {
    auto brush = paint_field_brush();
    brush.color = std::get<core::Color>(values.front().value);
    // The color in use changes in place; the finish decides about the Color Set.
    set_paint_field_brush_in_place(brush);
    return true;
  }
  const auto result = editor_.colors.edit_color_values(values, "Adjust Color");
  if (!result.ok) { failed_(QString::fromStdString(result.message)); return false; }
  submit_scene_and_overlays();
  return true;
}

core::Color ProductCanvas::color_key_current(const ColorSlot& slot) const {
  if (freeform_gesture_ && freeform_gesture_->brush_color) return paint_field_brush().color;
  return application::color_edit_value(editor_.session.displayed_document(), slot.address).value_or(slot.color);
}

void ProductCanvas::show_freeform_hud() {
  if (!freeform_gesture_ || !freeform_gesture_->color) return;
  const auto& gesture = *freeform_gesture_;
  // Sampling hides the sliders.
  if (gesture.sampling) { if (freeform_hud_) freeform_hud_->hide(); return; }
  auto& hud = color_key_hud();
  const auto& first = gesture.color_slots.front();
  const auto current = color_key_current(first);
  auto state = color_key_sliders_state(current, *first.remembered_hue, gesture.direction);
  state.add = gesture.brush_color && QGuiApplication::queryKeyboardModifiers().testFlag(Qt::ShiftModifier);
  hud.set_state(std::move(state));
  // While C is held the floater lets the pointer through to the canvas.
  hud.set_interactive(gesture.slider);
  hud.dock(); hud.show();
  if (gesture.slider) return;
  // Each new pixmap is a new platform cursor, so rebuild only when the color changes.
  if (const QColor shown = qt_color(current); freeform_cursor_rgb_ != shown.rgb()) {
    freeform_cursor_rgb_ = shown.rgb();
    freeform_cursor_ = color_key_cursor(shown, devicePixelRatioF());
  }
  if (cursor() != freeform_cursor_) setCursor(freeform_cursor_);
}

void ProductCanvas::open_freeform_picker(QPointF view) {
  const auto context = freeform_context();
  if (!context) return;
  auto points = freeform_selected_points(*context);
  if (points.empty()) return;
  if (freeform_picker_) freeform_picker_->cancelEditing();
  freeform_picker_target_ = context->target.selection; freeform_picker_points_ = std::move(points);
  if (!freeform_picker_anchor_) { freeform_picker_anchor_ = new QWidget(this); freeform_picker_anchor_->resize(1, 1); }
  freeform_picker_anchor_->move(view.toPoint());
  const auto addresses = [this] {
    std::vector<core::AnimationPropertyAddress> result;
    if (freeform_picker_target_) for (const auto& point : freeform_picker_points_)
      result.push_back({freeform_picker_target_->target.id,
          core::freeform_point_animation_property(freeform_picker_target_->entry, point.id, "color")});
    return result;
  };
  const ColorPickerPopover::Callbacks callbacks{
      [this] {
        if (freeform_picker_editing_) return true;
        const auto result = editor_.session.begin_transaction("Set Gradient Point Color");
        if (!result.ok) { failed_(QString::fromStdString(result.message)); return false; }
        freeform_picker_editing_ = true; return true;
      },
      [this](core::Color color) {
        if (!freeform_picker_target_) return;
        auto values = freeform_picker_points_; for (auto& point : values) point.color = color;
        const auto result = editor_.appearance.edit_freeform_gradient_points(*freeform_picker_target_, values, "color");
        if (!result.ok) failed_(QString::fromStdString(result.message));
        else { submit_scene_and_overlays(); if (freeform_picker_keys_) freeform_picker_keys_->refresh(); }
      },
      [this] { close_freeform_picker_edit(false); }, [this] { close_freeform_picker_edit(true); },
      [this, addresses] { freeform_picker_exposure_.begin(editor_, addresses()); },
      [this](double stops) {
        const auto result = freeform_picker_exposure_.preview(editor_, stops);
        if (!result.ok) { failed_(QString::fromStdString(result.message)); return false; }
        submit_scene_and_overlays(); if (freeform_picker_keys_) freeform_picker_keys_->refresh(); return true;
      }};
  if (!freeform_picker_) {
    freeform_picker_ = new ColorPickerPopover(callbacks, this);
    freeform_picker_->setObjectName(QStringLiteral("FreeformPointPicker"));
    freeform_picker_->setStableSamplingSource(true);
    freeform_picker_keys_ = std::make_unique<ColorPickerAnimationBindings>(editor_, *freeform_picker_,
        QStringLiteral("Gradient Point Color"), addresses, [this] { submit_scene_and_overlays(); changed_(); }, failed_);
  }
  freeform_picker_->setDefaultValue({76, 141, 255, 255});
  freeform_picker_->setMixedColor(std::ranges::any_of(freeform_picker_points_, [this](const auto& point) {
    return point.color != freeform_picker_points_.front().color;
  }));
  freeform_picker_->showBelow(*freeform_picker_anchor_, freeform_picker_points_.front().color, callbacks,
      QStringLiteral("Gradient point color"));
  freeform_picker_keys_->refresh();
}

void ProductCanvas::close_freeform_picker_edit(bool cancel) {
  if (!freeform_picker_editing_) return;
  freeform_picker_editing_ = false; freeform_picker_exposure_.clear();
  (void)(cancel ? editor_.session.cancel_transaction() : editor_.session.commit_transaction());
  submit_scene_and_overlays(); changed_();
}

// X / Shift+X with the Paint Brush (docs/features/color-sets.md).
void ProductCanvas::cycle_color_set(int step) {
  bool cycled = false;
  update_paint_color_sets([&](application::ColorSets& sets) {
    cycled = sets.cycle(step);
    return cycled;
  });
  if (!cycled) {
    status_changed_(QStringLiteral("No Color Set yet: Shift+click colors to make one."));
    return;
  }
  const auto& sets = paint_color_sets();
  std::vector<QColor> colors;
  std::optional<std::size_t> active;
  if (sets.current() && !sets.loose_active()) {
    const auto& set = sets.sets()[*sets.current()];
    for (const auto& entry : set.colors) colors.push_back(qt_color(entry.color));
    active = set.active;
  }
  if (!color_set_flash_) color_set_flash_ = new ColorSetFlash(this);
  color_set_flash_->flash(std::move(colors), active, qt_color(sets.loose().color), vecto::ui::TabletInput::cursor_position());
}

}
