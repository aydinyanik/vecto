#include "timeline_drawing_lane.hpp"
#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "timeline_visibility_table.hpp"
#include "mouth_chart_menu.hpp"
#include "color_picker_widgets.hpp"
#include "product_dialog.hpp"
#include "attribute_tooltips.hpp"

#include <QtCore/QSettings>
#include <QtGui/QCursor>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

// The Dope Sheet's Drawing menu: cel, timing, role, navigation and onion commands.
namespace vecto::ui::windows {

namespace {
TimelineDrawingLane::LibraryActions& library_actions() {
  static TimelineDrawingLane::LibraryActions actions;
  return actions;
}
// Role filters offered for stepping, flipping and onion skin.
std::array<std::pair<QString, core::DrawingRoleMask>, 4> role_filters() {
  using core::DrawingRole;
  const auto key = core::drawing_role_bit(DrawingRole::key), breakdown = core::drawing_role_bit(DrawingRole::breakdown);
  return {{{QStringLiteral("All Drawings"), 0},
           {QStringLiteral("Keys"), key},
           {QStringLiteral("Keys and Breakdowns"), core::DrawingRoleMask(key | breakdown)},
           {QStringLiteral("Keys, Breakdowns and Specials"),
            core::DrawingRoleMask(key | breakdown | core::drawing_role_bit(DrawingRole::special))}}};
}
}  // namespace

void TimelineDrawingLane::set_library_actions(LibraryActions actions) { library_actions() = std::move(actions); }

// Role of the drawings of the selected exposures, or of the exposed drawing.
void TimelineDrawingLane::populate_role_menu(QMenu& role) {
  role.setObjectName(QStringLiteral("timelineRoleMenu"));
  auto& editor = editor_;
  const auto command = command_;
  // The checked role is the one every target shares.
  std::optional<core::DrawingRole> shared;
  bool mixed{};
  const auto note = [&](const core::Uuid& layer, const core::Uuid& drawing) {
    const auto* group = editor.session.document().find_group(layer);
    if (!group || !group->drawing_sheet || drawing.text().empty()) return;
    const auto value = core::drawing_role(*group->drawing_sheet, drawing);
    if (shared && *shared != value) mixed = true;
    shared = value;
  };
  for (const auto& ref : editor.timeline.timeline_selection().exposures)
    if (const auto sheet = core::drawing_sheet_for_edit(editor.session.document(), ref.layer))
      note(ref.layer, core::exposed_drawing(*sheet, ref.start));
  if (editor.timeline.timeline_selection().exposures.empty())
    for (const auto& layer : editor.drawing_layers.selected_drawing_layers())
      if (const auto sheet = core::drawing_sheet_for_edit(editor.session.document(), layer))
        note(layer, core::exposed_drawing(*sheet, editor.timeline.current_frame()));
  static constexpr std::array<std::pair<const char*, core::DrawingRole>, 5> roles{{
      {"Key", core::DrawingRole::key}, {"Breakdown", core::DrawingRole::breakdown},
      {"Inbetween", core::DrawingRole::inbetween}, {"Special Inbetween", core::DrawingRole::special},
      {"None", core::DrawingRole::none}}};
  for (const auto& [text, value] : roles) {
    auto* action = role.addAction(QString::fromLatin1(text), [&editor, command, value] { command(editor.drawing_layers.set_drawing_role(value)); });
    action->setCheckable(true);
    action->setChecked(shared && !mixed && *shared == value);
  }
  role.setEnabled(shared.has_value());
}

// Session onion options (red previous, green next by default) and the selected
// layers' saved on/off setting.
void TimelineDrawingLane::populate_onion_menu(QMenu& onion) {
  onion.setObjectName(QStringLiteral("timelineOnionMenu"));
  auto& editor = editor_;
  const auto command = command_;
  auto* parent = &table_;
  const auto& session = editor.drawing_layers.drawing_session();
  const auto option = [&](QMenu* target, QString text, bool checked, std::function<void(core::DrawingSessionSettings&)> change) {
    QAction* action = target->addAction(text, [&editor, command, change = std::move(change)] {
      auto settings = editor.drawing_layers.drawing_session(); change(settings);
      command(editor.drawing_layers.set_drawing_session(settings));
    });
    action->setCheckable(true);
    action->setChecked(checked);
    return action;
  };
  option(&onion, QStringLiteral("Show Onion Skin"), session.onion, [](auto& s) {
    s.onion = !s.onion;
    if (s.onion && s.onion_before + s.onion_after == 0) s.onion_before = s.onion_after = 1;
  });
  const auto layers = editor.drawing_layers.selected_drawing_layers();
  const bool layer_on = std::ranges::all_of(layers, [&](const core::Uuid& id) {
    const auto* group = editor.session.document().find_group(id);
    return group && group->drawing_sheet && group->drawing_sheet->onion;
  });
  auto* layer = onion.addAction(QStringLiteral("Onion This Layer"), [&editor, command, layer_on] {
    command(editor.drawing_layers.set_drawing_layer_onion(!layer_on));
  });
  layer->setCheckable(true);
  layer->setChecked(!layers.empty() && layer_on);
  layer->setEnabled(!layers.empty());
  onion.addSeparator();
  option(&onion, QStringLiteral("Neighbouring Drawings"), session.onion_mode == core::OnionMode::drawings,
         [](auto& s) { s.onion_mode = core::OnionMode::drawings; });
  option(&onion, QStringLiteral("Every Few Frames"), session.onion_mode == core::OnionMode::frames,
         [](auto& s) { s.onion_mode = core::OnionMode::frames; });
  auto* spacing = onion.addMenu(QStringLiteral("Frames Between Ghosts"));
  for (std::int32_t frames = 1; frames <= 4; ++frames)
    option(spacing, QString::number(frames), session.onion_step == frames, [frames](auto& s) { s.onion_step = frames; });
  spacing->setEnabled(session.onion_mode == core::OnionMode::frames);
  auto* shown = onion.addMenu(QStringLiteral("Show Roles"));
  for (const auto& [text, mask] : role_filters())
    option(shown, text, session.onion_roles == mask, [mask](auto& s) { s.onion_roles = mask; });
  onion.addSeparator();
  // Light table: pinned references and shift-and-trace (editor state).
  onion.addAction(QStringLiteral("Pin Drawing"), [&editor, command] { command(editor.drawing_layers.pin_drawings(true)); });
  onion.addAction(QStringLiteral("Unpin Drawing"), [&editor, command] { command(editor.drawing_layers.pin_drawings(false)); })
      ->setEnabled(!session.pinned.empty());
  onion.addAction(QStringLiteral("Unpin All"), [&editor, command] {
    auto settings = editor.drawing_layers.drawing_session(); settings.pinned.clear();
    command(editor.drawing_layers.set_drawing_session(settings));
  })->setEnabled(!session.pinned.empty());
  option(&onion, QStringLiteral("Shift and Trace"), session.shift_trace, [](auto& s) {
    s.shift_trace = !s.shift_trace;
    if (s.shift_trace) s.onion = true;
  })->setToolTip(QStringLiteral("Drag on the canvas to move ghosts; Shift rotates, Alt scales, Esc cancels"));
  using Trace = core::DrawingSessionSettings::TraceGhosts;
  auto* traced = onion.addMenu(QStringLiteral("Trace Ghosts"));
  for (const auto& [text, value] : std::array<std::pair<const char*, Trace>, 4>{{
           {"All", Trace::all}, {"Before", Trace::previous}, {"After", Trace::next}, {"Pinned", Trace::pinned}}})
    option(traced, QString::fromLatin1(text), session.trace_ghosts == value, [value](auto& s) { s.trace_ghosts = value; });
  onion.addAction(QStringLiteral("Flip Ghosts Horizontally"), [&editor, command] {
    command(editor.drawing_layers.flip_trace_ghosts() ? core::ActionResult{true, {}} : core::ActionResult{false, "No ghosts to flip"});
  });
  onion.addAction(QStringLiteral("Reset Ghost Positions"), [&editor, command] {
    editor.drawing_layers.set_onion_trace({});
    command({true, {}});
  })->setEnabled(!editor.drawing_layers.onion_trace().empty());
  onion.addSeparator();
  // Previous and next ghosts have their own count, opacity and tint.
  for (const bool before : {true, false}) {
    auto* side = onion.addMenu(before ? QStringLiteral("Before") : QStringLiteral("After"));
    const auto count = before ? session.onion_before : session.onion_after;
    for (std::int32_t n = 0; n <= 5; ++n)
      option(side, n ? QStringLiteral("%1 Ghost%2").arg(n).arg(n > 1 ? QStringLiteral("s") : QString{}) : QStringLiteral("None"),
             count == n, [before, n](auto& s) {
               (before ? s.onion_before : s.onion_after) = n;
               s.onion = s.onion_before + s.onion_after > 0;
             });
    side->addSeparator();
    auto* opacity = side->addMenu(QStringLiteral("Opacity"));
    const auto current = before ? session.onion_before_opacity : session.onion_after_opacity;
    for (const int percent : {10, 20, 30, 45, 60, 80})
      option(opacity, QStringLiteral("%1%").arg(percent), std::abs(current * 100 - percent) < 0.5,
             [before, percent](auto& s) { (before ? s.onion_before_opacity : s.onion_after_opacity) = percent / 100.0; });
    side->addAction(QStringLiteral("Tint…"), [&editor, command, parent, before] {
      const auto& session = editor.drawing_layers.drawing_session();
      const auto tint = before ? session.onion_before_tint : session.onion_after_tint;
      // The menu that opened the picker is gone, so anchor it at the pointer.
      auto* anchor = parent->findChild<QWidget*>(QStringLiteral("onionTintAnchor"));
      if (!anchor) {
        anchor = new QWidget(parent);
        anchor->setObjectName(QStringLiteral("onionTintAnchor"));
        anchor->hide();
      }
      anchor->setGeometry(QRect(parent->mapFromGlobal(QCursor::pos()), QSize(1, 1)));
      auto* picker = dynamic_cast<ColorPickerPopover*>(parent->findChild<QFrame*>(QStringLiteral("onionTintPicker")));
      if (!picker) {
        picker = new ColorPickerPopover({}, parent);
        picker->setObjectName(QStringLiteral("onionTintPicker"));
      }
      auto pending = std::make_shared<core::Color>(tint);
      ColorPickerPopover::Callbacks callbacks;
      callbacks.begin = [] { return true; };
      callbacks.preview = [pending](core::Color value) { *pending = value; };
      callbacks.commit = [&editor, command, before, pending] {
        auto settings = editor.drawing_layers.drawing_session();
        auto color = core::color_in_space(*pending, core::ColorSpace::srgb);
        color.alpha = 1.0;
        (before ? settings.onion_before_tint : settings.onion_after_tint) = color;
        command(editor.drawing_layers.set_drawing_session(settings));
      };
      picker->showBelow(*anchor, tint, std::move(callbacks),
                        before ? QStringLiteral("Before tint") : QStringLiteral("After tint"));
    });
  }
}

// Dope Sheet timing over the selected exposures and keys (Stage 4a).
void TimelineDrawingLane::populate_timing_menu(QMenu& timing) {
  timing.setObjectName(QStringLiteral("timelineTimingMenu"));
  auto& editor = editor_;
  const auto command = command_;
  auto* parent = &table_;
  const auto add = [&](QMenu* target, QString text, std::function<core::ActionResult()> run) {
    return target->addAction(text, [command, run = std::move(run)] { command(run()); });
  };
  // Count prompts return a cancelled no-op without changing anything.
  const auto ask = [parent](QString title, QString label, int value, int maximum) {
    return prompt_integer(parent, title, label, value, 1, maximum);
  };
  const auto& selection = editor.timeline.timeline_selection();
  const bool items = !selection.exposures.empty() || !selection.keys.empty();
  add(&timing, QStringLiteral("Insert Time…"), [&editor, ask] {
    const auto frames = ask(QStringLiteral("Insert Time"), QStringLiteral("Frames at the playhead:"), 1, 10000);
    return frames ? editor.drawing_layers.insert_timeline_time(*frames) : core::ActionResult{true, {}};
  });
  add(&timing, QStringLiteral("Delete Time…"), [&editor, ask] {
    const auto frames = ask(QStringLiteral("Delete Time"), QStringLiteral("Frames from the playhead:"), 1, 10000);
    return frames ? editor.drawing_layers.delete_timeline_time(*frames) : core::ActionResult{true, {}};
  });
  timing.addSeparator();
  add(&timing, QStringLiteral("Reverse"), [&editor] { return editor.timeline.mirror_selected_keys(); })->setEnabled(items);
  add(&timing, QStringLiteral("Repeat…"), [&editor, ask] {
    const auto count = ask(QStringLiteral("Repeat"), QStringLiteral("Copies after the selection:"), 1, 1000);
    return count ? editor.drawing_layers.repeat_timeline_selection(*count) : core::ActionResult{true, {}};
  })->setEnabled(items);
  add(&timing, QStringLiteral("Ping-Pong"), [&editor] { return editor.drawing_layers.ping_pong_timeline_selection(); })->setEnabled(items);
  timing.addSeparator();
  auto* retime = timing.addMenu(QStringLiteral("Retime Selected Drawings"));
  auto* expose = timing.addMenu(QStringLiteral("Expose Selected Drawings"));
  static constexpr std::array<const char*, 4> names{"Ones", "Twos", "Threes", "Fours"};
  for (std::int32_t frames = 1; frames <= 4; ++frames) {
    const auto label = QStringLiteral("On %1").arg(QString::fromLatin1(names[std::size_t(frames - 1)]));
    add(retime, label, [&editor, frames] { return editor.drawing_layers.retime_selected_exposures(frames); });
    add(expose, label, [&editor, frames] { return editor.drawing_layers.expose_selected_drawings(frames); });
  }
  add(retime, QStringLiteral("Custom…"), [&editor, ask] {
    const auto frames = ask(QStringLiteral("Retime Selected Drawings"), QStringLiteral("Frames per drawing:"), 2, 10000);
    return frames ? editor.drawing_layers.retime_selected_exposures(*frames) : core::ActionResult{true, {}};
  });
  retime->setEnabled(!selection.exposures.empty());
}

void TimelineDrawingLane::populate_menu(QMenu& menu) {
  auto* drawing = menu.addMenu(QStringLiteral("Drawing"));
  drawing->setObjectName(QStringLiteral("timelineDrawingMenu"));
  const auto layers = editor_.drawing_layers.selected_drawing_layers();
  auto& editor = editor_;
  const auto command = command_;
  const auto add = [&](QMenu* target, QString text, std::function<core::ActionResult()> run) {
    return target->addAction(text, [command, run = std::move(run)] { command(run()); });
  };
  add(drawing, QStringLiteral("New Cel"), [&editor] { return editor.drawing_layers.new_drawing_cel(); });
  add(drawing, QStringLiteral("Duplicate Cel"), [&editor] { return editor.drawing_layers.duplicate_drawing_cel(); });
  add(drawing, QStringLiteral("Insert Blank"), [&editor] { return editor.drawing_layers.insert_drawing_blank(); });
  add(drawing, QStringLiteral("Clear Cel Content"), [&editor] { return editor.drawing_layers.clear_drawing_cel(); });
  add(drawing, QStringLiteral("Remove Assignment"), [&editor] { return editor.drawing_layers.remove_drawing_assignment(); });
  add(drawing, QStringLiteral("Make Unique"), [&editor] { return editor.drawing_layers.make_drawing_unique(); });
  // Shape tweens (docs/features/shape-tween.md): the selected cels, or the one at the playhead.
  drawing->setToolTipsVisible(true);
  auto* tween = drawing->addMenu(QStringLiteral("Tween"));
  tween->setToolTipsVisible(true);
  tween->menuAction()->setToolTip(attribute_tooltip(QStringLiteral("timeline.tween.menu")));
  add(tween, QStringLiteral("Create Tween"), [&editor] { return editor.drawing_layers.create_drawing_tweens(); })
      ->setToolTip(attribute_tooltip(QStringLiteral("timeline.tween.create")));
  add(tween, QStringLiteral("Remove Tween"), [&editor] { return editor.drawing_layers.remove_drawing_tweens(); })
      ->setToolTip(attribute_tooltip(QStringLiteral("timeline.tween.remove")));
  tween->addSeparator();
  populate_tween_menu(*tween, {});
  if (layers.size() == 1) {
    auto* expose = drawing->addMenu(QStringLiteral("Expose Drawing"));
    const auto& children = editor.session.document().find_group(layers.front())->children;
    for (std::size_t i = 0; i < children.size(); ++i) {
      const auto* object = editor.session.document().object_of(children[i]);
      const auto name = QStringLiteral("%1  %2").arg(i + 1).arg(object ? QString::fromStdString(object->name) : QString{});
      auto* action = add(expose, name, [&editor, id = children[i]] { return editor.drawing_layers.expose_drawing(id); });
      if (const auto pixmap = thumbnails_.thumbnail(children[i], 64); !pixmap.isNull()) action->setIcon(QIcon(pixmap));
    }
    expose->setStyleSheet(QStringLiteral("QMenu { icon-size: 48px; }"));
  }
  for (auto* action : drawing->actions()) action->setEnabled(!layers.empty());
  drawing->addSeparator();
  auto* hold = drawing->addMenu(QStringLiteral("Hold Length"));
  auto* cadence = drawing->addMenu(QStringLiteral("Expose All On"));
  auto* length = drawing->addMenu(QStringLiteral("New Cel Length"));
  static constexpr std::array<const char*, 4> names{"Ones", "Twos", "Threes", "Fours"};
  for (std::int32_t frames = 1; frames <= 4; ++frames) {
    const auto label = QStringLiteral("%1 (%2 frame%3)").arg(names[std::size_t(frames - 1)]).arg(frames)
        .arg(frames > 1 ? QStringLiteral("s") : QString{});
    add(hold, label, [&editor, frames] { return editor.drawing_layers.set_drawing_hold(frames); });
    add(cadence, label, [&editor, frames] { return editor.drawing_layers.expose_drawings_on(frames); });
    auto* option = add(length, label, [&editor, frames] {
      auto settings = editor.drawing_layers.drawing_session(); settings.exposure = frames;
      return editor.drawing_layers.set_drawing_session(settings);
    });
    option->setCheckable(true);
    option->setChecked(editor.drawing_layers.drawing_session().exposure == frames);
  }
  hold->setEnabled(!layers.empty());
  cadence->setEnabled(!layers.empty());
  populate_timing_menu(*drawing->addMenu(QStringLiteral("Timing")));
  // Timing takes (Stage 12b): alternative timings of the same drawings.
  auto* takes = drawing->addMenu(QStringLiteral("Takes"));
  takes->setObjectName(QStringLiteral("timelineTakesMenu"));
  add(takes, QStringLiteral("New Take"), [&editor] { return editor.drawing_layers.new_drawing_take(); })
      ->setToolTip(QStringLiteral("Copy this timing into a new take and use it; the drawings stay shared"));
  if (layers.size() == 1) {
    const auto [names, used] = editor.drawing_layers.drawing_takes(layers.front());
    if (!names.empty()) takes->addSeparator();
    for (const auto& name : names) {
      auto* option = add(takes, QString::fromStdString(name), [&editor, name] { return editor.drawing_layers.switch_drawing_take(name); });
      option->setCheckable(true);
      option->setChecked(name == used);
    }
    if (!names.empty()) {
      takes->addSeparator();
      add(takes, QStringLiteral("Rename Take…"), [&editor, used] {
        const auto name = prompt_text(QApplication::activeWindow(), QStringLiteral("Rename Take"), QStringLiteral("Name"),
                                      QString::fromStdString(used));
        return name ? editor.drawing_layers.rename_drawing_take(name->toStdString()) : core::ActionResult{true, {}};
      });
      add(takes, QStringLiteral("Delete Take"), [&editor] { return editor.drawing_layers.delete_drawing_take(); });
    }
  }
  takes->setEnabled(!layers.empty());
  // Drawing assets (Stage 12c): the selected exposures' frames, or the whole layer.
  if (const auto& library = library_actions(); library.save && library.insert) {
    std::optional<std::pair<std::int32_t, std::int32_t>> frames;
    if (layers.size() == 1)
      if (const auto sheet = core::drawing_sheet_for_edit(editor.session.document(), layers.front()))
        for (const auto& ref : editor.timeline.timeline_selection().exposures)
          if (ref.layer == layers.front())
            if (const auto at = core::drawing_exposure_at(*sheet, ref.start)) {
              const auto& exposure = sheet->exposures[*at];
              frames = frames ? std::pair{std::min(frames->first, exposure.start), std::max(frames->second, exposure.end)}
                              : std::pair{exposure.start, exposure.end};
            }
    auto* save = drawing->addAction(frames ? QStringLiteral("Save Selected Drawings to Library…") : QStringLiteral("Save Drawings to Library…"),
        [layer = layers.empty() ? core::Uuid{} : layers.front(), frames] { library_actions().save(layer, frames); });
    save->setToolTip(QStringLiteral("Save the drawings with their timing as a library asset: a cycle, a mouth set or "
                                    "reusable drawings"));
    save->setEnabled(layers.size() == 1);
    drawing->addAction(QStringLiteral("Insert from Library…"), [] { library_actions().insert(); })->setEnabled(layers.size() == 1);
  }
  populate_role_menu(*drawing->addMenu(QStringLiteral("Role")));
  auto* mouth = drawing->addMenu(QStringLiteral("Mouth Chart"));
  if (layers.size() == 1) populate_mouth_chart_menu(*mouth, editor, layers.front(), thumbnails_, command);
  mouth->setEnabled(layers.size() == 1);
  add(drawing, QStringLiteral("Audition Timing"), [&editor] { return audition_drawing_timing(editor); })
      ->setToolTip(QStringLiteral("Play the audio under the selected exposures, or the exposure at the playhead, once"));
  drawing->addSeparator();
  add(drawing, QStringLiteral("Previous Drawing\t,"), [&editor] { return editor.drawing_layers.step_to_drawing(-1); });
  add(drawing, QStringLiteral("Next Drawing\t."), [&editor] { return editor.drawing_layers.step_to_drawing(1); });
  auto* step = drawing->addMenu(QStringLiteral("Step Through"));
  const auto& session = editor.drawing_layers.drawing_session();
  for (const auto& [text, mask] : role_filters()) {
    auto* option = add(step, text, [&editor, mask] {
      auto settings = editor.drawing_layers.drawing_session(); settings.flip_roles = mask;
      return editor.drawing_layers.set_drawing_session(settings);
    });
    option->setCheckable(true);
    option->setChecked(session.flip_roles == mask);
  }
  drawing->addSeparator();
  populate_onion_menu(*drawing->addMenu(QStringLiteral("Onion Skin")));
  auto* auto_cel = add(drawing, QStringLiteral("Auto-create Cel When Painting"), [&editor] {
    auto settings = editor.drawing_layers.drawing_session(); settings.auto_create_cel = !settings.auto_create_cel;
    return editor.drawing_layers.set_drawing_session(settings);
  });
  auto_cel->setCheckable(true);
  auto_cel->setChecked(session.auto_create_cel);
  auto* rows = drawing->addMenu(QStringLiteral("Row Size"));
  static constexpr std::array<const char*, 3> sizes{"Small (numbers)", "Medium (thumbnails)", "Large (thumbnails)"};
  for (int size = 0; size < 3; ++size) {
    auto* option = rows->addAction(QString::fromLatin1(sizes[std::size_t(size)]), [this, size] {
      drawing_row_size() = size;
      QSettings().setValue(QStringLiteral("timeline/drawingRowSize"), size);
      if (relayout_) relayout_();
    });
    option->setCheckable(true);
    option->setChecked(drawing_row_size() == size);
  }
}

}  // namespace vecto::ui::windows
