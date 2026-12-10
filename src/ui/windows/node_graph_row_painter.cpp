#include "node_graph_row_painter.hpp"
#include "node_graph_noise_rows.hpp"
#include "mixed_value_widgets.hpp"
#include "color_picker_support.hpp"
#include "node_fx_controls.hpp"
#include "node_graph_fx_rows.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"
#include <QtWidgets/QLabel>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QStyleOptionComboBox>
#include <QtWidgets/QStyleOptionFrame>

namespace vecto::ui::windows {
// Fixed, unbound style probes; no widget rendering/grabs or idle row controls.
class NodeGraphRowPainter::Combo final : public QComboBox {
 public:
  using QComboBox::QComboBox;
  void paintControl(QPainter& painter) {
    QStyleOptionComboBox option; initStyleOption(&option);
    option.state &= ~(QStyle::State_HasFocus | QStyle::State_MouseOver);
    style()->drawComplexControl(QStyle::CC_ComboBox, &option, &painter, this);
    style()->drawControl(QStyle::CE_ComboBoxLabel, &option, &painter, this);
    painter.drawPixmap(dropdown_chevron_rect(*this).topLeft(), dropdown_chevron_pixmap(*this));
  }
};
class NodeGraphRowPainter::Text final : public QLineEdit {
 public:
  using QLineEdit::QLineEdit;
  void paintControl(QPainter& painter, const QString& value) {
    QStyleOptionFrame option; initStyleOption(&option);
    option.state &= ~(QStyle::State_HasFocus | QStyle::State_MouseOver);
    style()->drawPrimitive(QStyle::PE_PanelLineEdit, &option, &painter, this);
    auto contents = style()->subElementRect(QStyle::SE_LineEditContents, &option, this).adjusted(2, 0, -2, 0);
    painter.setFont(font()); painter.setPen(palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled, QPalette::Text));
    painter.drawText(contents, alignment() | Qt::AlignVCenter, fontMetrics().elidedText(value, Qt::ElideRight, contents.width()));
  }
};
NodeGraphRowPainter::NodeGraphRowPainter(QWidget& theme) : numeric_(theme), profiles_(theme),
    row_(std::make_unique<QWidget>(&theme)), combo_(std::make_unique<Combo>(row_.get())),
    boolean_(std::make_unique<MixedStateCheckBox>(QString{}, row_.get())),
    label_(std::make_unique<QLabel>(row_.get())), text_(std::make_unique<Text>(row_.get())),
    color_(std::make_unique<CompactAppearanceColorControl>(QString{}, false, AppearanceColorSampler::Callbacks{}, row_.get())),
    references_(std::make_unique<NodeGraphReferenceControls>(row_.get())), properties_(std::make_unique<NodeGraphPropertyControls>(row_.get(), true)) {
  references_->hide(); properties_->hide();
  track_ = std::make_unique<TrackReferencePicker>(TrackReferencePicker::Callbacks{{}, [this](const auto&) { return track_name_; }, {}, {}, {}}, row_.get());
  track_->setObjectName("tracking.sample.track"); track_->setLabels("Track", "Pick a track", "Pick a track", "Clear the track"); track_->hide();
  object_ = std::make_unique<ObjectReferencePicker>(ObjectReferencePicker::Callbacks{{}, [this](const auto&) { return object_name_; }, {}, {}, {}}, row_.get());
  object_->hide(); object_->setFocusPolicy(Qt::NoFocus);
  row_->hide(); row_->setObjectName("nodeGraphPrimitiveRow"); layout_ = node_graph_row_layout(*row_);
  for (auto* widget : {static_cast<QWidget*>(combo_.get()), static_cast<QWidget*>(boolean_.get()), static_cast<QWidget*>(label_.get()), static_cast<QWidget*>(text_.get()), static_cast<QWidget*>(color_.get())}) {
    widget->hide(); widget->setFocusPolicy(Qt::NoFocus);
  }
  for (auto* widget : {static_cast<QWidget*>(combo_.get()), static_cast<QWidget*>(boolean_.get()), static_cast<QWidget*>(text_.get())})
    widget->setSizePolicy(QSizePolicy::Ignored, widget->sizePolicy().verticalPolicy());
  set_themed_style_sheet(*boolean_, "QCheckBox{background:transparent;}");
}
NodeGraphRowPainter::~NodeGraphRowPainter() = default;
void NodeGraphRowPainter::paintReference(QPainter& p, QRect rect, const core::GraphObjectReference& reference, const QString& name) {
  refreshTheme(); references_->referenceName = [name](const auto&) { return name; };
  references_->resize(rect.size()); references_->refresh(reference);
  p.save(); p.translate(rect.topLeft()); references_->paintControl(p); p.restore();
}
void NodeGraphRowPainter::paintFxSource(QPainter& p, QRect rect, const NodeGraphFxRow& row) {
  refreshTheme(); references_->referenceName = [name = QString::fromStdString(row.source_name)](const auto&) { return name; };
  references_->resize(rect.size());
  references_->refreshSource(QString::fromStdString(row.spec.label), row.source_value, QString::fromStdString(row.source_resolved));
  p.save(); p.translate(rect.topLeft()); references_->paintControl(p); p.restore();
}
NodeGraphPropertyControls& NodeGraphRowPainter::propertyProbe(const core::PropertyGraphNode& node,
    const std::set<std::string>& connected, const NodeGraphPropertyView& view, int width, const std::vector<core::GraphWriteProperty>& specs) {
  refreshTheme(); properties_->refresh(specs, node, connected); properties_->restoreView(view);
  properties_->ensurePolished();
  const auto children = properties_->findChildren<QWidget*>();
  for (auto* child : children) child->ensurePolished();
  for (auto at = children.crbegin(); at != children.crend(); ++at) {
    if ((*at)->layout()) { (*at)->layout()->invalidate(); (*at)->layout()->activate(); }
    (*at)->updateGeometry();
  }
  properties_->layout()->invalidate();
  properties_->resize(width, properties_->sizeHint().height()); properties_->layout()->setGeometry(properties_->rect());
  for (auto* child : children) if (child->layout()) child->layout()->setGeometry(child->rect());
  return *properties_;
}
void NodeGraphRowPainter::paintTrack(QPainter& p, QRect rect, const std::optional<core::TrackRef>& reference, const QString& name) {
  refreshTheme(); track_name_ = name; track_->resize(rect.size());
  track_->setReference(reference && !reference->tracker.empty() ? reference : std::nullopt);
  p.save(); p.translate(rect.topLeft()); paint_node_graph_reference_picker(p, *track_); p.restore();
}
QRect NodeGraphRowPainter::paintObjectReference(QPainter& p, QRect rect, const QString& label, const std::optional<core::Uuid>& reference,
    const QString& name, bool enabled, bool mixed) {
  refreshTheme(); object_name_ = name; object_->setEnabled(enabled); label_->setEnabled(enabled);
  object_->setLabels(label, "None / inherited data", "Drop or pick a source", "Clear source");
  object_->setReference(reference); object_->setMixed(mixed); object_->ensurePolished(); label_->ensurePolished();
  const auto field = layoutField(*object_, label, rect.size(), true);
  p.save(); p.translate(rect.topLeft()); p.setFont(label_->font());
  p.setPen(label_->palette().color(enabled ? QPalette::Active : QPalette::Disabled, QPalette::WindowText));
  p.drawText(label_->geometry(), Qt::AlignLeft | Qt::AlignVCenter, label);
  p.translate(field.topLeft()); paint_node_graph_reference_picker(p, *object_); p.restore();
  return field.translated(rect.topLeft());
}
void NodeGraphRowPainter::refreshTheme() {
  if (theme_dirty_) {
    theme_dirty_ = false; layout_dirty_ = true;
    numeric_.refreshTheme(); profiles_.refreshTheme();
    refresh_themed_widget(*row_);
  }
}
QRect NodeGraphRowPainter::layoutField(QWidget& field, const QString& label, QSize size, bool caption) {
  if (active_field_ != &field || caption_visible_ != caption) {
    if (active_field_) { layout_->removeWidget(active_field_); active_field_->hide(); }
    layout_->removeWidget(label_.get()); label_->setVisible(caption);
    add_node_graph_row_field(*layout_, field, caption ? label_.get() : nullptr);
    field.show(); active_field_ = &field; caption_visible_ = caption; layout_dirty_ = true;
  }
  const auto dpr = row_->devicePixelRatioF();
  if (layout_dirty_ || layout_label_ != label || layout_size_ != size || layout_dpr_ != dpr) {
    label_->setText(label); row_->resize(size); layout_->invalidate(); layout_->setGeometry(row_->rect());
    layout_label_ = label; layout_size_ = size; layout_dpr_ = dpr; layout_dirty_ = false;
  }
  return field.geometry();
}
int NodeGraphRowPainter::profileHeight(core::PropertyGraphNodeKind kind) { refreshTheme(); return profiles_.height(kind); }
void NodeGraphRowPainter::paintLabel(QPainter& painter, QRectF rect, const QString& text) {
  refreshTheme(); label_->setEnabled(true); label_->ensurePolished(); painter.save();
  painter.setFont(label_->font()); painter.setPen(label_->palette().color(QPalette::WindowText));
  painter.drawText(rect, Qt::AlignLeft | Qt::AlignVCenter, text); painter.restore();
}
QRectF NodeGraphRowPainter::paintProfileChrome(QPainter& p, QRect rect, core::PropertyGraphNodeKind kind, int tab,
                                               const std::vector<bool>& used) {
  refreshTheme(); return profiles_.paintChrome(p, rect, kind, tab, used);
}
QRect NodeGraphRowPainter::paint(QPainter& painter, QRect rect, const core::NativeGraphProperty& spec,
    const core::AnimationValue& value, bool enabled, bool mixed, bool node_fx, ui::NumericFieldUnits units) {
  refreshTheme();
  const auto label = QString::fromStdString(spec.label);
  if (spec.choices.empty() && (std::holds_alternative<double>(value) || std::holds_alternative<std::int64_t>(value))) {
    const auto integer = std::holds_alternative<std::int64_t>(value);
    numeric_.paint(painter, rect, label, integer ? double(std::get<std::int64_t>(value)) : std::get<double>(value),
        spec.minimum, spec.maximum, node_graph_noise_reciprocal(spec.id) ? 6 : std::holds_alternative<std::int64_t>(spec.initial) ? 0 :
        node_graph_fx_decimals(spec.id, 3), enabled, mixed, node_fx, units);
    if (node_fx) paint_node_fx_indicator(painter, QRect(rect.right()-rect.height()+1, rect.top(), rect.height(), rect.height()), *label_, enabled, false);
    return rect;
  }
  const auto origin = rect.topLeft();
  painter.save(); painter.translate(origin); rect.moveTo(0, 0); QRect field_rect = rect;
  if (const auto* value_bool = std::get_if<bool>(&value); value_bool && spec.choices.empty()) {
    QSignalBlocker block(boolean_.get()); boolean_->setText(label); boolean_->setEnabled(enabled);
    boolean_->setCheckState(mixed ? Qt::PartiallyChecked : *value_bool ? Qt::Checked : Qt::Unchecked);
    boolean_->ensurePolished(); field_rect = layoutField(*boolean_, {}, rect.size(), false);
    painter.translate(field_rect.topLeft()); painter.setFont(boolean_->font()); boolean_->paintControl(painter);
  } else {
    label_->setEnabled(enabled); label_->ensurePolished(); painter.setFont(label_->font());
    painter.setPen(label_->palette().color(enabled ? QPalette::Active : QPalette::Disabled, QPalette::WindowText));
    const bool text_field = spec.choices.empty() && !std::holds_alternative<core::Color>(value);
    auto* field = text_field ? static_cast<QWidget*>(text_.get()) : std::holds_alternative<core::Color>(value) ?
        static_cast<QWidget*>(color_.get()) : static_cast<QWidget*>(combo_.get());
    field->setEnabled(enabled); field->ensurePolished();
    if (!spec.choices.empty()) {
      QSignalBlocker block(combo_.get());
      if (combo_id_ != spec.id || combo_choices_ != spec.choices) {
        combo_id_ = spec.id; combo_choices_ = spec.choices;
        combo_values_ = QString::fromStdString(spec.choices).split('|');
        combo_->clear(); combo_->addItems(native_choice_labels(spec)); combo_->setPlaceholderText("—");
        layout_dirty_ = true;
      }
      const auto* text = std::get_if<std::string>(&value);
      const int index = text ? combo_values_.indexOf(QString::fromStdString(*text)) :
          std::holds_alternative<std::int64_t>(value) ? int(std::get<std::int64_t>(value)) : int(std::get<double>(value));
      combo_->setCurrentIndex(mixed ? -1 : index);
    }
    field_rect = layoutField(*field, label, rect.size(), true);
    painter.drawText(label_->geometry(), Qt::AlignLeft | Qt::AlignVCenter, label); painter.translate(field_rect.topLeft());
    if (!spec.choices.empty()) {
      painter.setFont(combo_->font()); combo_->paintControl(painter);
    } else if (const auto* color = std::get_if<core::Color>(&value)) {
      color_->setColor(*color); color_->setMixedColor(mixed); color_->paintControl(painter);
    } else {
      const auto text = mixed ? QString::fromUtf8("—") : QString::fromStdString(std::get<std::string>(value));
      text_->paintControl(painter, text);
    }
  }
  painter.restore();
  return field_rect.translated(origin);
}
}
