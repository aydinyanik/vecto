// Animation layer rows in the Timeline tree: Mute and Solo on each row, and the transport's
// key target and Add Layer controls. Selecting a row makes that layer the key target.
#include "attribute_help.hpp"
#include "timeline_panel.hpp"
#include "timeline_track_delegate.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QStyle>
#include <QtWidgets/QToolButton>

namespace vecto::ui::windows {
namespace {

QToolButton* layer_toggle(const QString& text, const QString& name, const QString& help_id, QWidget* parent) {
  auto* toggle = new QToolButton(parent);
  toggle->setObjectName(QStringLiteral("timeline.") + help_id);
  toggle->setProperty("timelineLayerToggle", true);
  toggle->setText(text);
  bind_attribute_help(toggle, help_id);
  toggle->setAccessibleName(name);
  toggle->setAutoRaise(true);
  toggle->setFixedSize(kTimelineLayerToggleSize, kTimelineLayerToggleSize);
  return toggle;
}

void show_layer_toggle(QToolButton* toggle, bool active) {
  if (toggle->property("timelineLayerActive").toBool() == active) return;
  toggle->setProperty("timelineLayerActive", active);
  toggle->style()->unpolish(toggle);
  toggle->style()->polish(toggle);
}

}  // namespace

void TimelinePanel::rebuild_layer_rows() {
  layer_rows_.clear();
  for (QTreeWidgetItemIterator it(tracks_); *it; ++it) {
    const auto layer_text = (*it)->data(0, kTimelineLayerRole).toString();
    if (layer_text.isEmpty()) continue;
    const core::Uuid id{layer_text.toStdString()};
    auto* row = new QWidget(tracks_);
    row->setObjectName(QStringLiteral("timelineLayerRow"));
    // The panel's widget background would otherwise cover the name the tree paints.
    row->setStyleSheet(QStringLiteral("#timelineLayerRow{background:transparent;}"));
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 2, 0);
    layout->setSpacing(1);
    // The tree paints the name and selection under this widget, and clicks here reach the tree.
    layout->addStretch(1);
    auto* mute = layer_toggle(QStringLiteral("M"), QStringLiteral("Mute Layer"), QStringLiteral("animation.layer.mute"), row);
    auto* solo = layer_toggle(QStringLiteral("S"), QStringLiteral("Solo Layer"), QStringLiteral("animation.layer.solo"), row);
    layout->addWidget(mute);
    layout->addWidget(solo);
    connect(mute, &QToolButton::clicked, this, [this, id] {
      const auto& document = editor_.session.document();
      const auto* layer = document.find_animation_layer(id);
      if (!layer) return;
      command(editor_.timeline.set_animation_layer_enabled(
          id, !core::animation_layer_enabled_at(document, *layer, editor_.timeline.current_frame())));
    });
    connect(solo, &QToolButton::clicked, this, [this, id] {
      command(editor_.timeline.set_solo_layer(editor_.timeline.solo_layer() == id ? std::nullopt : std::optional{id}));
    });
    tracks_->setItemWidget(*it, 0, row);
    layer_rows_.push_back({id, mute, solo, *it});
  }
  refresh_layer_controls();
}

void TimelinePanel::refresh_layer_controls() {
  const auto& document = editor_.session.document();
  const auto frame = editor_.timeline.current_frame();
  for (const auto& row : layer_rows_) {
    const auto* layer = document.find_animation_layer(row.layer);
    if (!layer) continue;
    show_layer_toggle(row.mute, !core::animation_layer_enabled_at(document, *layer, frame));
    show_layer_toggle(row.solo, editor_.timeline.solo_layer() == row.layer);
    // The key target stays marked when the object, not the row, holds the selection.
    auto font = row.item->font(0);
    const bool target = editor_.timeline.record_layer() == row.layer;
    if (font.bold() != target) {
      font.setBold(target);
      row.item->setFont(0, font);
    }
  }
  const auto selected = editor_.timeline.record_layer();
  const auto* layer = selected ? document.find_animation_layer(*selected) : nullptr;
  // The selected layer stays the target whatever is selected: what it cannot hold is refused, not sent to Base.
  record_target_->setText(layer ? QStringLiteral("Keys: ") + QString::fromStdString(layer->name)
                                : QStringLiteral("Keys: Base"));
  record_target_->setEnabled(layer != nullptr || !editor_.timeline.visible_animation_layers().empty());
  // Edit Source: keys on the clip's channels go into its source until Back.
  const auto* clip = core::animation_clip_source_edit(document);
  source_back_->setVisible(clip != nullptr);
  if (clip) {
    const auto name = QString::fromStdString(core::animation_clip_name(document, *clip));
    source_back_->setText(QStringLiteral("◀ Source: ") + name);
    // The clip's channels key its source; everything else keeps the layer or Base target.
    record_target_->setText(record_target_->text() + QStringLiteral(" + ") + name);
  }
  add_layer_->setEnabled(editor_.session.selection().primary.has_value());
}

}  // namespace vecto::ui::windows
