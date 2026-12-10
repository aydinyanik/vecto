#include "inspector_refresh.hpp"
#include "paint_field_controls.hpp"
#include "attribute_group_header.hpp"
#include "property_layout.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/field_commands.hpp"

namespace vecto::ui::windows {

PaintFieldControls::PaintFieldControls(core::EditorServices& editor, std::function<void()> changed,
                   std::function<void(QString)> failed, QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("PaintFieldControls"));
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(6);
  heading_ = new QLabel(this); heading_->setObjectName(QStringLiteral("PaintFieldCount"));
  layout->addWidget(heading_);
  // Paint Fields are painted with the Paint Brush, like Paint Layers; its brush
  // settings live on the Paint bar and in the Brushes panel.
  auto* how = new QLabel(QStringLiteral("Paint it with the Paint Brush: the brush's coverage is the value, and Ctrl or "
                                        "Erase removes it. The brush color is ignored."), this);
  how->setObjectName(QStringLiteral("PaintFieldPaintHint"));
  how->setWordWrap(true);
  layout->addWidget(how);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Display"), this));
  auto* overlay_row = new QHBoxLayout; layout->addLayout(overlay_row);
  overlay_row->addWidget(new QLabel(QStringLiteral("Overlay"), this));
  overlay_ = new QComboBox(this); overlay_->setObjectName(QStringLiteral("PaintFieldOverlayColor"));
  overlay_->setToolTip(QStringLiteral("Viewport color for the selected Paint Field's values"));
  for (const auto& [name, color] : kPaintFieldOverlayColors) {
    QPixmap swatch(12, 12); swatch.fill(QColor::fromRgb(color));
    overlay_->addItem(QIcon(swatch), QString::fromLatin1(name));
  }
  overlay_row->addWidget(overlay_, 1);
  connect(overlay_, &QComboBox::activated, this, [](int index) {
    paint_field_overlay_color() = static_cast<std::size_t>(std::max(0, index));
    if (paint_field_brush_changed()) paint_field_brush_changed()();
  });
  clear_ = new QPushButton(QStringLiteral("Clear"), this); clear_->setObjectName(QStringLiteral("ClearPaintField"));
  clear_->setToolTip(QStringLiteral("Clear the painted values of the selected Paint Fields"));
  connect(clear_, &QPushButton::clicked, this, [this] {
    const auto result = editor_.fields.clear_paint_fields(owners_);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    changed_();
  });
  layout->addWidget(clear_);
  refresh();
}

void PaintFieldControls::refresh() {
  const auto& shown = editor_.session.displayed_document();
  owners_.clear();
  std::size_t tiles{};
  for (const auto& id : editor_.session.inspected_selection().ordered)
    if (const auto* field = shown.find_field(id); field && field->kind == core::FieldKind::paint) {
      owners_.push_back(id);
      for (const auto& [key, node] : field->paint_grid.sorted()) tiles += node->samples ? 1 : 0;
    }
  loading_ = true;
  const bool painted = std::ranges::any_of(owners_, [&](const auto& id) { return !shown.find_field(id)->paint_grid.empty(); });
  heading_->setText(painted ? QStringLiteral("Paint Field · %1 KB of detail").arg(
      tiles * sizeof(core::PaintFieldTile) / 1024) : QStringLiteral("Paint Field · empty"));
  { const QSignalBlocker blocker(overlay_); overlay_->setCurrentIndex(static_cast<int>(paint_field_overlay_color())); }
  clear_->setEnabled(painted && !editor_.session.transaction_active() && std::ranges::none_of(owners_, [&](const auto& id) {
    return editor_.session.document().effective_lock(id, core::LockScope::full_branch);
  }));
  loading_ = false;
}

void add_paint_field_controls(QFormLayout& form, core::EditorServices& editor, std::function<void()> changed,
                                     std::function<void(QString)> failed, InspectorRefresh* refresh) {
  auto* controls = new PaintFieldControls(editor, std::move(changed), std::move(failed), form.parentWidget());
  if (refresh) refresh->bind_sampled([controls] { controls->refresh(); });
  form.addRow(controls);
}

}  // namespace vecto::ui::windows
