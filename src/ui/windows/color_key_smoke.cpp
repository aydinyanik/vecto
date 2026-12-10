#include "desktop_harness_window.hpp"
#include "vecto/application/color_harmony.hpp"
#include "vecto/core/color_animation.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "color_key_preferences.hpp"
#include "color_key_sliders.hpp"
#include "color_picker_support.hpp"
#include "paint_field_brush.hpp"
#include "ui_theme.hpp"

#include <QtGui/QWheelEvent>

#include <vector>

namespace vecto_desktop {

bool DesktopHarnessWindow::run_color_key_smoke() {
  using namespace vecto::core;
  namespace ui = vecto::ui::windows;
  bool passed = true;
  const auto check = [&](bool ok, const char* message) {
    if (!ok) { passed = false; std::fprintf(stderr, "Color key: %s\n", message); }
    return ok;
  };
  const auto redraw = [&] { sync_panels(); canvas_->submit_scene(); QApplication::processEvents(); };
  // A translucent solid Fill and a two-hue linear gradient, edited together.
  if (!check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
             editor_.properties.set_properties({{std::string(kBaseFillColor), Color{220, 40, 40, 128}}}).ok,
             "solid Fill fixture")) return false;
  const auto solid = *editor_.session.selection().primary;
  if (!check(editor_.creation.create_rectangle().ok, "gradient fixture")) return false;
  const auto gradient = *editor_.session.selection().primary;
  // A failed check must not leave Auto Key, the Stroke target, the theme or an open gesture to later smokes.
  struct Restore {
    DesktopHarnessWindow& window;
    bool stroke_target;
    ui::UiTheme theme;
    ui::ColorKeyDirection direction;
    ~Restore() {
      if (window.editor_.session.transaction_active()) {
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(window.canvas_, &escape);
      }
      (void)window.editor_.timeline.set_auto_key(false);
      window.swatch_stroke_target_ = stroke_target;
      (void)ui::set_ui_theme(theme);
      (void)ui::set_color_key_direction(direction);
    }
  } restore{*this, swatch_stroke_target_, ui::ui_theme(), ui::color_key_direction()};
  check(ui::set_color_key_direction(ui::ColorKeyDirection::vertical), "vertical hold-C drag");
  swatch_stroke_target_ = false;
  auto targets = canvas_->color_key_targets();
  if (!check(targets.size() == 1 &&
             editor_.appearance.set_fill_material_type(targets, FillMaterialType::linear_gradient).ok,
             "linear gradient Fill")) return false;
  const auto entry_of = [&](const AppearanceEntrySelection& target) -> const AppearanceEntry* {
    const auto* entries = editor_.session.document().appearance.appearance_entries(target.target);
    if (!entries) return nullptr;
    const auto found = std::ranges::find(*entries, target.entry, &AppearanceEntry::id);
    return found != entries->end() ? &*found : nullptr;
  };
  const auto* gradient_entry = entry_of(targets.front());
  if (!check(gradient_entry && gradient_entry->material.stops.size() >= 2, "gradient has stops")) return false;
  auto stops = gradient_entry->material.stops;
  stops.front().color = Color{40, 200, 60, 255}; stops.back().color = Color{40, 80, 220, 200};
  if (!check(editor_.appearance.set_gradient_value(targets, stops).ok, "two-hue gradient stops")) return false;
  check(editor_.timeline.set_auto_key(true).ok, "Auto Key on");
  if (!check(editor_.session.set_selection({solid, gradient}).ok, "select both fixtures")) return false;
  redraw();
  targets = canvas_->color_key_targets();
  if (!check(targets.size() == 2, "Fill targets for both objects")) return false;

  struct Probe { Uuid owner; std::string property; Color before; };
  std::vector<Probe> probes;
  for (const auto& target : targets) {
    const auto* entry = entry_of(target);
    if (!check(entry != nullptr, "targeted Fill exists")) return false;
    if (entry->material.type == FillMaterialType::solid)
      probes.push_back({target.target.id, appearance_color_animation_property(entry->id), entry->color});
    else for (const auto& stop : entry->material.stops)
      probes.push_back({target.target.id, gradient_stop_animation_property(entry->id, stop.id, "color"), stop.color});
  }
  const auto document = editor_.session.document();
  const auto history = editor_.session.undo_size();

  // Hold C, move 30 px up and 10 px right, release. The vertical drag adjusts only the hue channel:
  // it turns 1°/px over the upward move less the 4 px dead zone, and sideways movement is ignored.
  canvas_->setFocus(); canvas_->activateWindow();
  const QPoint start = canvas_->rect().center(), end = start + QPoint(10, -30);
  const double turned = 30.0 - 4.0;
  const auto gamut = ui::document_color_profile(*canvas_);
  QCursor::setPos(canvas_->mapToGlobal(start)); QApplication::processEvents();
  QKeyEvent claim(QEvent::ShortcutOverride, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
  claim.ignore(); QApplication::sendEvent(canvas_, &claim);
  check(claim.isAccepted(), "the canvas claims C over application shortcuts");
  QKeyEvent press(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
  QApplication::sendEvent(canvas_, &press);
  if (!check(press.isAccepted() && editor_.session.transaction_active(), "C press opens one color gesture")) return false;
  QCursor::setPos(canvas_->mapToGlobal(end));
  QMouseEvent move(QEvent::MouseMove, QPointF(end), QPointF(canvas_->mapToGlobal(end)), Qt::NoButton, Qt::NoButton,
                   Qt::NoModifier);
  QApplication::sendEvent(canvas_, &move);
  QKeyEvent release(QEvent::KeyRelease, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
  QApplication::sendEvent(canvas_, &release);
  redraw();

  check(!editor_.session.transaction_active() && editor_.session.undo_size() == history + 1,
        "release commits exactly one undo step");
  for (const auto& probe : probes) {
    const auto* track = editor_.session.document().find_base_animation_track(probe.owner, probe.property);
    const auto value = animation_base_value(editor_.session.evaluated_document(), probe.owner, probe.property);
    const auto* after = value ? std::get_if<Color>(&*value) : nullptr;
    if (!check(after != nullptr, "adjusted color is readable")) continue;
    const double turn = wrap_color_hue(animation_oklch(*after).hue - animation_oklch(probe.before).hue);
    check(std::abs(turn - turned) < 1.5, "every color keeps its own hue and turns by the drag offset");
    check(std::abs(vecto::application::okhsv_coordinates(*after, gamut)[0] -
                   vecto::application::okhsv_coordinates(probe.before, gamut)[0]) < .02,
          "sideways movement keeps saturation");
    check(after->alpha == probe.before.alpha, "alpha is unchanged");
    check(track != nullptr, "Auto Key keys every adjusted color");
  }
  check(editor_.session.undo().ok && editor_.session.document() == document, "one undo restores the colors");

  // After C the sliders stay and drag like ordinary sliders: pressing the lightness slider at its
  // middle sets the reference (first) color's lightness to 50% in one undo step.
  auto* sliders = dynamic_cast<ui::ColorKeySliders*>(canvas_->findChild<QWidget*>(QStringLiteral("FreeformColorHud")));
  if (check(sliders && sliders->isVisible() && sliders->interactive(), "the sliders stay draggable after C")) {
    const QPointF at = sliders->slider_point(ui::ColorKeyChannel::lightness, .5);
    QMouseEvent slider_press(QEvent::MouseButtonPress, at, sliders->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton,
                             Qt::NoModifier);
    QApplication::sendEvent(sliders, &slider_press);
    QMouseEvent slider_release(QEvent::MouseButtonRelease, at, sliders->mapToGlobal(at), Qt::LeftButton, Qt::NoButton,
                               Qt::NoModifier);
    QApplication::sendEvent(sliders, &slider_release);
    redraw();
    check(!editor_.session.transaction_active() && editor_.session.undo_size() == history + 1,
          "a slider drag is one undo step");
    const auto& reference = probes.front();
    const auto value = animation_base_value(editor_.session.evaluated_document(), reference.owner, reference.property);
    const auto* after = value ? std::get_if<Color>(&*value) : nullptr;
    check(after && std::abs(animation_oklch(*after).lightness - .5) < .02, "the lightness slider sets 50% lightness");
    check(sliders->isVisible(), "the sliders stay after a slider drag");
    check(editor_.session.undo().ok && editor_.session.document() == document, "undo restores the slider edit");
    // Scrolling the canvas puts them away.
    const QPointF center(canvas_->rect().center());
    QWheelEvent wheel(center, canvas_->mapToGlobal(center), {}, {}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase,
                      false);
    QApplication::sendEvent(canvas_, &wheel);
    check(!sliders->isVisible(), "scrolling the canvas hides the sliders");
  }
  // The slider press made lightness active. With the sliders closed the first tap only opens them;
  // the second, while open, wraps the channel back to hue.
  for (int i = 0; i < 2; ++i) {
    QKeyEvent down(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
    QApplication::sendEvent(canvas_, &down);
    QKeyEvent up(QEvent::KeyRelease, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
    QApplication::sendEvent(canvas_, &up);
    redraw();
  }

  // Tapping C (press and release without moving) cycles the channel and leaves no trace.
  const auto tap = [&] {
    QKeyEvent down(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
    QApplication::sendEvent(canvas_, &down);
    QKeyEvent up(QEvent::KeyRelease, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
    QApplication::sendEvent(canvas_, &up);
    redraw();
  };
  // Hold C, right-click (ignored), move `by` and release.
  const auto drag = [&](QPoint by) {
    const QPoint to = start + by;
    QCursor::setPos(canvas_->mapToGlobal(start)); QApplication::processEvents();
    QKeyEvent down(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
    QApplication::sendEvent(canvas_, &down);
    QMouseEvent right(QEvent::MouseButtonPress, QPointF(start), QPointF(canvas_->mapToGlobal(start)), Qt::RightButton,
                      Qt::RightButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &right);
    QMouseEvent right_up(QEvent::MouseButtonRelease, QPointF(start), QPointF(canvas_->mapToGlobal(start)), Qt::RightButton,
                         Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &right_up);
    QCursor::setPos(canvas_->mapToGlobal(to));
    QMouseEvent moved(QEvent::MouseMove, QPointF(to), QPointF(canvas_->mapToGlobal(to)), Qt::NoButton, Qt::NoButton,
                      Qt::NoModifier);
    QApplication::sendEvent(canvas_, &moved);
    QKeyEvent up(QEvent::KeyRelease, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
    QApplication::sendEvent(canvas_, &up);
    redraw();
  };
  // Lightness moves 0.5%/px past the dead zone: 20 px raise it by 8%.
  const auto check_lighter = [&](const char* message) {
    for (const auto& probe : probes) {
      const auto value = animation_base_value(editor_.session.evaluated_document(), probe.owner, probe.property);
      const auto* after = value ? std::get_if<Color>(&*value) : nullptr;
      if (!check(after != nullptr, "lightness-adjusted color is readable")) continue;
      check(std::abs(animation_oklch(*after).lightness - std::min(1.0, animation_oklch(probe.before).lightness + .08)) < .02,
            message);
    }
    check(editor_.session.undo().ok && editor_.session.document() == document, "undo restores the lightness edit");
  };
  tap();
  tap();
  check(!editor_.session.transaction_active() && editor_.session.undo_size() == history &&
            editor_.session.document() == document,
        "tapping C changes no color and records no undo step");
  auto* flash = canvas_->findChild<QWidget*>(QStringLiteral("FreeformColorHud"));
  check(flash && flash->isVisible(), "a tap briefly shows the sliders");
  drag(QPoint(0, -20));
  check_lighter("two taps switch the channel to lightness; right-click does not toggle it");
  check(ui::set_color_key_direction(ui::ColorKeyDirection::horizontal), "horizontal hold-C drag");
  drag(QPoint(20, 0));
  check_lighter("the horizontal setting adjusts the channel by dragging right");
  check(ui::set_color_key_direction(ui::ColorKeyDirection::vertical), "vertical hold-C drag restored");
  // A third tap wraps back to hue for the checks below.
  tap();

  // The HUD is interface chrome, so its surface must follow the Interface theme.
  std::optional<QColor> dark_surface;
  // Dark is the reference, so sample it before the other themes, whatever the
  // display order of the theme list.
  std::vector<ui::UiThemeOption> themes{ui::ui_theme_option(ui::UiTheme::Dark)};
  for (const auto& theme : ui::ui_themes)
    if (theme.theme != ui::UiTheme::Dark) themes.push_back(theme);
  for (const auto& theme : themes) {
    if (!check(ui::set_ui_theme(theme.theme), "switch Interface theme")) continue;
    QKeyEvent hold(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
    QApplication::sendEvent(canvas_, &hold); QApplication::processEvents();
    auto* hud = dynamic_cast<ui::ColorKeySliders*>(canvas_->findChild<QWidget*>(QStringLiteral("FreeformColorHud")));
    const auto image = hud && hud->isVisible() ? hud->grab().toImage() : QImage{};
    if (check(!image.isNull(), "C shows the color sliders")) {
      // The active slider's ring, away from its marker.
      const QPointF ring = hud->surface_point() * image.devicePixelRatio();
      const auto surface = image.pixelColor(ring.toPoint());
      check((surface.lightnessF() > .5) == ui::is_light_theme(theme.theme), "HUD surface lightness follows the theme");
      if (theme.theme == ui::UiTheme::Dark) dark_surface = surface;
      else check(dark_surface && surface != *dark_surface, "HUD surface uses the theme's palette, not Dark's");
    }
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &escape);
    QKeyEvent let_go(QEvent::KeyRelease, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
    QApplication::sendEvent(canvas_, &let_go); QApplication::processEvents();
  }

  // With the Paint tool on a Paint Layer, C edits the session brush ink. Each ink change
  // re-syncs the panels, which must not cancel the gesture and restore the old ink.
  const auto previous_brush = ui::paint_field_brush();
  if (check(editor_.paint_layers.create_paint_layer().ok, "Paint Layer fixture")) {
    canvas_->activate_paint_field_tool(); redraw();
    auto brush = previous_brush; const Color ink{200, 60, 40, 255};
    brush.color = ink; ui::set_paint_field_brush(brush);
    const auto brush_history = editor_.session.undo_size();
    QCursor::setPos(canvas_->mapToGlobal(start)); QApplication::processEvents();
    const QCursor tool_cursor = canvas_->cursor();
    QKeyEvent brush_press(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
    QApplication::sendEvent(canvas_, &brush_press);
    const QCursor held = canvas_->cursor();
    const QImage circle = held.pixmap().toImage();
    check(!circle.isNull() && circle.pixelColor(circle.width() / 2, circle.height() / 2).rgb() == ui::qt_color(ink).rgb(),
          "C replaces the pointer with a circle of the current color");
    QCursor::setPos(canvas_->mapToGlobal(end));
    QMouseEvent brush_move(QEvent::MouseMove, QPointF(end), QPointF(canvas_->mapToGlobal(end)), Qt::NoButton,
                           Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &brush_move);
    QKeyEvent brush_release(QEvent::KeyRelease, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
    QApplication::sendEvent(canvas_, &brush_release);
    redraw();
    const auto adjusted = ui::paint_field_brush().color;
    check(brush_press.isAccepted() &&
              std::abs(wrap_color_hue(animation_oklch(adjusted).hue - animation_oklch(ink).hue) - turned) < 1.5,
          "C turns the Paint brush ink by the drag offset");
    check(adjusted.alpha == ink.alpha && editor_.session.undo_size() == brush_history,
          "brush ink keeps its alpha and records no undo step");
    check(canvas_->cursor() == tool_cursor, "releasing C restores the tool's pointer");

    // Alt is fine adjustment, as in scrub fields: the same move turns the ink a tenth as far.
    const auto coarse = ui::paint_field_brush().color;
    QCursor::setPos(canvas_->mapToGlobal(start)); QApplication::processEvents();
    QKeyEvent fine_press(QEvent::KeyPress, Qt::Key_C, Qt::AltModifier, QStringLiteral("c"));
    QApplication::sendEvent(canvas_, &fine_press);
    QCursor::setPos(canvas_->mapToGlobal(end));
    QMouseEvent fine_move(QEvent::MouseMove, QPointF(end), QPointF(canvas_->mapToGlobal(end)), Qt::NoButton,
                          Qt::NoButton, Qt::AltModifier);
    QApplication::sendEvent(canvas_, &fine_move);
    QKeyEvent fine_release(QEvent::KeyRelease, Qt::Key_C, Qt::AltModifier, QStringLiteral("c"));
    QApplication::sendEvent(canvas_, &fine_release);
    redraw();
    check(std::abs(wrap_color_hue(animation_oklch(ui::paint_field_brush().color).hue - animation_oklch(coarse).hue) - turned / 10.0) < .5,
          "Alt turns the ink at one-tenth sensitivity");

    // A click while C is held samples the desktop; it must not reach the Paint tool.
    QKeyEvent sample_hold(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
    QApplication::sendEvent(canvas_, &sample_hold);
    const QCursor before_click = canvas_->cursor();
    const QPointF global(canvas_->mapToGlobal(end));
    QMouseEvent click(QEvent::MouseButtonPress, QPointF(end), global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &click);
    // Sampling shows the crosshair; without screen capture the gesture ends. Either way the circle goes.
    const bool claimed = canvas_->cursor() != before_click;
    const auto* cross = canvas_->findChild<QWidget*>(QStringLiteral("FreeformColorHud"));
    check(!cross || !cross->isVisible(), "sampling hides the color sliders");
    QMouseEvent unclick(QEvent::MouseButtonRelease, QPointF(end), global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &unclick);
    QKeyEvent sample_escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &sample_escape);
    QKeyEvent sample_release(QEvent::KeyRelease, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
    QApplication::sendEvent(canvas_, &sample_release);
    redraw();
    check(claimed && editor_.session.undo_size() == brush_history,
          "a click while C is held starts sampling instead of painting");
    canvas_->activate_move_tool(false);
  }
  ui::set_paint_field_brush(previous_brush);
  return passed;
}

}  // namespace vecto_desktop
