#include "product_canvas.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "swatch_drop.hpp"
#include "asset_drag_drop.hpp"
#include <QtCore/QMimeData>

namespace vecto::ui::windows {

// SWATCH-001: resolves the authored Fill/Stroke field painted under the pointer
// from the evaluated scene. Only the topmost hit item is considered, so a field
// hidden behind visible artwork is never targeted.
std::optional<std::pair<core::AnimationPropertyAddress, core::AppearanceEntryKind>>
ProductCanvas::color_field_at(QPointF point, bool solid_only) const {
  const auto projection = current_projection();
  const auto world = projection.view_to_world({point.x(), point.y()});
  const auto& document = editor_.session.document();
  for (const auto* item : editor_.frame.hit_order(world)) {
    const auto picked = editor_.frame.hit_test(*item, world, 3.0 / projection.scale);  // FX-group and own pins
    if (!picked) continue;
    const auto* entry = core::hit_appearance_entry(*item, *picked, 3.0 / projection.scale);
    if (!entry || (solid_only && (entry->material.type != core::FillMaterialType::solid || entry->blend_paint)))
      return std::nullopt;
    const auto authored = [&](core::AppearanceTarget target) {
      const auto* entries = document.appearance.appearance_entries(target);
      return entries && std::ranges::find(*entries, entry->entry, &core::AppearanceEntry::id) != entries->end();
    };
    const auto property = core::appearance_color_animation_property(entry->entry);
    if (entry->tag) {
      if (authored({core::AppearanceOwnerKind::style_definition, entry->definition}))
        return std::pair{core::AnimationPropertyAddress{entry->definition, property}, entry->kind};
      return std::nullopt;
    }
    // A fill or stroke a Set Appearance node gave the shape: keyed on the object carrying the graph.
    if (const auto styled = graph_appearance_target(*item, entry->kind); styled && authored(*styled))
      return std::pair{core::AnimationPropertyAddress{styled->id, property}, entry->kind};
    for (const auto& owner : {item->owner, item->source})
      if (authored({core::AppearanceOwnerKind::base, owner}))
        return std::pair{core::AnimationPropertyAddress{owner, property}, entry->kind};
    return std::nullopt;
  }
  return std::nullopt;
}

ColorLinkSample ProductCanvas::color_link_at_global(QPoint global) const {
  const QString copied = QStringLiteral(" The sampled color was copied instead.");
  const auto* widget = QApplication::widgetAt(global);
  const auto point = QPointF(mapFromGlobal(global));
  if (!widget || (widget != this && !isAncestorOf(widget)) || !rect().contains(point.toPoint()))
    return {{}, QStringLiteral("Ctrl+Alt links only a vector Fill or Stroke on the canvas.") + copied};
  const auto& document = editor_.session.document();
  const auto field = color_field_at(point);
  if (!field) {
    // The topmost object under the pointer paints pixels (Paint Layer, image, video) or
    // carries no authored Fill/Stroke of its own.
    const auto projection = current_projection();
    const auto world = projection.view_to_world({point.x(), point.y()});
    for (const auto* item : editor_.frame.hit_order(world)) {
      if (!editor_.frame.hit_test(*item, world, 3.0 / projection.scale)) continue;
      const auto* object = document.object_of(item->owner);
      const auto name = object ? QString::fromStdString(object->name) : QStringLiteral("this object");
      return {{}, QStringLiteral("Can't link to '%1': it has no vector Fill or Stroke color, only pixels.")
                      .arg(name) + copied};
    }
    return {{}, QStringLiteral("Nothing to link under the pointer.") + copied};
  }
  const auto role = field->second == core::AppearanceEntryKind::stroke ? QStringLiteral("Stroke")
                                                                        : QStringLiteral("Fill");
  if (!color_field_at(point, true))
    return {{}, QStringLiteral("Can't link a gradient or blended %1; only a solid color links.").arg(role) + copied};
  // An animated source can link: its keys move onto the shared swatch.
  if (!core::swatch_link_source_eligible(document, field->first))
    return {{}, QStringLiteral("Can't link this %1 color: 3D material, light and locked colors stay unlinked.")
                    .arg(role) + copied};
  return {field->first, {}};
}

bool ProductCanvas::swatch_drag_event(QDropEvent* event, bool drop) {
  if (event->mimeData()->hasFormat(kMaterialMime)) {
    std::vector<core::Uuid> owners;
    const auto projection=current_projection();
    const auto point=event->position();
    const auto world=projection.view_to_world({point.x(),point.y()});
    for (const auto* item:editor_.frame.hit_order(world))
      if (editor_.frame.hit_test(*item,world,3.0/projection.scale)) {owners.push_back(item->owner);break;}
    // Entering empty canvas must still allow a later move over an object.
    if (!drop && event->type()==QEvent::DragEnter) {event->setDropAction(Qt::CopyAction);event->accept();return true;}
    return handle_material_drop(editor_,event,owners,false,drop,[this]{submit_scene_and_overlays();changed_();},failed_);
  }
  if (!swatch_drag_id(event->mimeData(), editor_.session.document()) && !dragged_plain_color(event->mimeData()))
    return false;
  std::vector<core::AnimationPropertyAddress> targets;
  if (const auto field = color_field_at(event->position())) {
    // The field under the pointer; a selected object brings the selection along.
    const auto* link_owner = editor_.session.document().appearance.find_style_definition(field->first.owner);
    std::optional<core::Uuid> object;
    if (!link_owner) object = field->first.owner;
    targets = object ? swatch_object_targets(editor_, *object, field->second, field->first)
                     : std::vector{field->first};
  }
  return handle_swatch_drop(editor_, event, this, targets, drop, [this] {
    submit_scene_and_overlays();
    changed_();
  }, failed_);
}

}  // namespace vecto::ui::windows
