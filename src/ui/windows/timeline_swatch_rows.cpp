#include "timeline_panel.hpp"

#include "swatch_link_ui.hpp"
#include "attribute_tooltips.hpp"
#include "vecto/core/surface_material.hpp"

namespace vecto::ui::windows {

// SWATCH-001: an animated swatch's keys appear under every in-scope object that
// uses it (a linked row with a chain marker) and, when unused, under the
// Swatches row. The row's track is the swatch's own track, so key edits there
// edit the swatch, never the owner's local value.
auto TimelinePanel::swatch_track_rows() const -> std::vector<SwatchTrackRowState> {
  const auto& document = editor_.session.document();
  std::vector<SwatchTrackRowState> rows;
  const auto in_scope = [&](const core::Uuid& id) {
    if (editor_.timeline.timeline_filter() != core::TimelineFilter::document &&
        std::ranges::find(editor_.session.selection().ordered, id) == editor_.session.selection().ordered.end())
      return false;
    const auto* board = document.owning_artboard(id);
    return board && board->id == editor_.session.active_artboard_id();
  };
  for (const auto& track : document.base_animation_tracks()) {
    if(const auto* material=document.surface_materials.find(track.owner); material && !track.keys.empty()) {
      const auto* definition=core::find_property_definition(track.property);
      const auto property_label=definition?QString::fromUtf8(definition->label.data(),qsizetype(definition->label.size())):component_track_label(document,track);
      const auto label=QStringLiteral("'%1' %2").arg(QString::fromStdString(material->name),property_label);
      const auto users=editor_.session.displayed_document().surface_materials.users(material->id);
      if(users.empty())rows.push_back({{},track,label,true});
      else for(const auto& user:users)if(in_scope(user))rows.push_back({user,track,label,true});
      continue;
    }
    const auto* swatch = document.swatches.find_swatch(track.owner);
    if (!swatch || track.keys.empty()) continue;
    auto component = component_track_label(document, track);
    component.replace(QStringLiteral("Swatch · color"), QStringLiteral("Color"));
    // SWATCH-002 gradient swatch stops: "Stop 2 Position" / "Stop 2 Color".
    for (std::size_t index = 0; index < swatch->stops.size(); ++index) {
      const auto& stop = swatch->stops[index];
      const auto prefix = std::string(core::kSwatchStopPrefix) + stop.id.text() + '.';
      if (!track.property.starts_with(prefix)) continue;
      const auto field = std::string_view(track.property).substr(prefix.size());
      component = QStringLiteral("Stop %1 %2").arg(index + 1).arg(field == "offset" ? QStringLiteral("Position")
          : field == "color" ? QStringLiteral("Color") : QString::fromUtf8(field.data(), qsizetype(field.size())));
    }
    const auto label = QStringLiteral("'%1' %2").arg(swatch_display_name(*swatch),
        component.isEmpty() ? QStringLiteral("Color") : component);
    const auto users = core::swatch_using_objects(document, swatch->id);
    if (users.empty()) { rows.push_back({{}, track, label}); continue; }
    for (const auto& user : users)
      if (in_scope(user)) rows.push_back({user, track, label});
  }
  return rows;
}

QTreeWidgetItem* TimelinePanel::add_swatch_track_item(QTreeWidgetItem& parent, const SwatchTrackRowState& row) {
  const bool linked = !row.owner.text().empty();
  auto* item = new QTreeWidgetItem(&parent, {row.label +
      (row.track.enabled ? QString{} : QStringLiteral("  (disabled)"))});
  item->setData(0, Qt::UserRole, QString::fromStdString(row.track.id.text()));
  item->setData(0, Qt::AccessibleTextRole, (linked ? QStringLiteral("Linked swatch track %1")
                                                   : QStringLiteral("Swatch track %1")).arg(row.label));
  if (linked) item->setIcon(0, ui_icon(u"link", {12, 12}, "#D6924E"));
  item->setToolTip(0, linked ? QStringLiteral("Linked to a swatch · editing these keys edits the swatch")
                             : QStringLiteral("Swatch with no users"));
  if(row.material) {
    item->setData(0,Qt::AccessibleTextRole,(linked?QStringLiteral("Linked Material track %1"):QStringLiteral("Material track %1")).arg(row.label));
    item->setToolTip(0,attribute_tooltip(linked?QStringLiteral("surface_material.linked_track"):QStringLiteral("surface_material.unused_tracks")));
  }
  item->setSelected(std::ranges::find(editor_.timeline.timeline_selection().tracks, row.track.id) !=
                    editor_.timeline.timeline_selection().tracks.end());
  return item;
}

}  // namespace vecto::ui::windows
