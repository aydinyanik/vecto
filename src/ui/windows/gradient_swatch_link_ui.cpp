#include "gradient_swatch_link_ui.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/swatch_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include "swatch_drop.hpp"

#include <QtCore/QMetaObject>
#include <QtCore/QMimeData>
#include <QtCore/QPointer>
#include <QtGui/QDropEvent>

#include <algorithm>

namespace vecto::ui::windows {

namespace {
// A color dropped on an empty part of the ramp: one new stop on every gradient field,
// linked when Alt is held, in one undo record.
void add_dropped_stop(core::EditorServices& editor, QDropEvent* event, GradientRampControl& ramp,
                      const std::vector<core::AnimationPropertyAddress>& fields, bool drop,
                      const std::function<void()>& changed, const std::function<void(QString)>& failed) {
  const auto color = accept_ramp_stop_drag(editor, event, &ramp, drop, !fields.empty(), true);
  if (!color) return;
  std::vector<core::AnimationPropertyAddress> added;
  auto result = editor.session.begin_transaction("Add Gradient Key");
  const bool opened = result.ok;
  if (result.ok) result = editor.swatches.add_gradient_field_stops(fields, ramp.dropOffset(event->position()), *color, added);
  if (result.ok) result = apply_dragged_swatch(editor, *event, added);
  if (result.ok) {
    result = editor.session.commit_transaction();
  } else if (opened) {
    (void)editor.session.cancel_transaction();
  }
  if (!result.ok) {
    event->ignore();
    if (failed) failed(QString::fromStdString(result.message));
    return;
  }
  if (changed) changed();
}
}  // namespace

SwatchLinkBadge* bind_gradient_swatch_link(core::EditorServices& editor, GradientRampControl& ramp, QBoxLayout& badge_row,
                                           SwatchLinkBadge::AddressProvider fields,
                                           GradientStopColorAddresses stop_colors,
                                           std::function<void()> changed, std::function<void(QString)> failed) {
  auto* badge = new SwatchLinkBadge(ramp.parentWidget());
  badge->setObjectName(QStringLiteral("GradientSwatchLinkBadge"));
  badge->configure(editor, fields, changed, failed);
  badge->attachFieldMenu(&ramp);
  badge_row.addWidget(badge);
  const QPointer<SwatchLinkBadge> guard(badge);
  bind_gradient_swatch_drops(editor, ramp, std::move(fields), std::move(stop_colors),
      [guard, changed] {
        if (changed) changed();
        if (guard) guard->refresh();
      }, std::move(failed));
  return badge;
}

void bind_gradient_swatch_drops(core::EditorServices& editor, GradientRampControl& ramp,
                                SwatchLinkBadge::AddressProvider fields, GradientStopColorAddresses stop_colors,
                                std::function<void()> changed, std::function<void(QString)> failed) {
  // Stops of a gradient-linked field are the swatch's stops.
  const auto swatch_stops = [&editor, stop_colors](const core::Uuid& stop) {
    auto addresses = stop_colors ? stop_colors(stop) : std::vector<core::AnimationPropertyAddress>{};
    for (auto& address : addresses)
      address = core::linked_gradient_stop_address(editor.session.document(), address).value_or(address);
    return addresses;
  };
  const QPointer<GradientRampControl> ramp_guard(&ramp);
  ramp.setSwatchHooks(
      [&editor, swatch_stops](const core::Uuid& stop) {
        const auto addresses = swatch_stops(stop);
        return !addresses.empty() && std::ranges::all_of(addresses, [&](const core::AnimationPropertyAddress& a) {
          return core::swatch_link(editor.session.document(), a) != nullptr;
        });
      },
      [&editor, ramp_guard, swatch_stops, fields, changed, failed](QDropEvent* event, const core::Uuid& stop,
                                                                   bool drop) {
        const auto dragged = dragged_swatch(event->mimeData(), editor.session.document());
        const bool gradient = dragged && dragged->swatch->kind == core::SwatchKind::gradient;
        const auto refreshed = [ramp_guard, changed] {
          if (changed) changed();
          if (ramp_guard) ramp_guard->update();
        };
        // A color replaces the stop under the pointer, or adds one on an empty part of the ramp.
        if (!gradient && stop.empty() && ramp_guard && (dragged || dragged_plain_color(event->mimeData()))) {
          add_dropped_stop(editor, event, *ramp_guard, fields(), drop, refreshed, failed);
          return true;
        }
        const auto targets = gradient ? fields()
            : stop.empty() ? std::vector<core::AnimationPropertyAddress>{} : swatch_stops(stop);
        return handle_swatch_drop(editor, event, ramp_guard.data(), targets, drop, refreshed, failed);
      });
}

void bind_gradient_swatch_copy(core::EditorServices& editor, GradientRampControl& ramp) {
  ramp.setSwatchHooks({}, [&editor, guard = QPointer<GradientRampControl>(&ramp)](
                              QDropEvent* event, const core::Uuid& stop, bool drop) {
    if (!guard) return false;
    const auto frame = editor.timeline.current_frame();
    const auto dragged = dragged_swatch(event->mimeData(), editor.session.document());
    auto color = dragged ? std::nullopt : dragged_plain_color(event->mimeData());
    std::optional<std::vector<core::GradientStop>> stops;
    if (dragged && dragged->swatch->kind == core::SwatchKind::gradient)
      stops = core::sampled_gradient_swatch_stops(*dragged->source, dragged->id, frame);
    else if (dragged)
      color = core::sampled_swatch_color(*dragged->source, dragged->id, frame);
    if (!stops && !color) return false;
    // A color on an empty part of the ramp adds a stop there, as a ramp click does.
    if (!stops && stop.empty()) {
      const auto added = accept_ramp_stop_drag(editor, event, guard.data(), drop, true, false);
      if (added) {
        // Deferred like the edit below.
        QMetaObject::invokeMethod(guard.data(), [guard, offset = guard->dropOffset(event->position()), value = *added] {
          if (guard) guard->insertStop(offset, value);
        }, Qt::QueuedConnection);
      }
      return true;
    }
    const bool ready = !editor.session.transaction_active();
    // Keep a drag that entered during an edit: see handle_swatch_drop.
    if (!ready && event->type() != QEvent::DragEnter) {
      event->ignore();
      return true;
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
    if (!drop || !ready) return true;
    if (!stops) {
      stops = guard->stops();
      for (auto& value : *stops)
        if (value.id == stop) value.color = *color;
    }
    // Deferred: the edit may rebuild the inspector while Qt is still delivering the drop.
    QMetaObject::invokeMethod(guard.data(), [guard, next = std::move(*stops)] {
      if (guard) guard->editValue(next);
    }, Qt::QueuedConnection);
    return true;
  });
}

core::AppearanceEntry displayed_gradient_entry(const core::EditorServices& editor, const core::Uuid& owner,
                                               core::AppearanceEntry entry) {
  for (const bool path : {false, true}) {
    const core::AnimationPropertyAddress field{owner, core::gradient_field_property(entry.id, path)};
    auto stops = core::linked_gradient_value(editor.session.document(), field, editor.timeline.current_frame());
    if (!stops) continue;
    if (!path) {
      entry.material.stops = std::move(*stops);
      entry.material.sampling.reset();
    } else if (entry.path_length_material) {
      entry.path_length_material->stops = std::move(*stops);
      entry.path_length_material->sampling.reset();
    }
  }
  return entry;
}

}  // namespace vecto::ui::windows
