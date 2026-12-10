#include "artistic_text_bar.hpp"

#include "../system_cursor.hpp"
#include "../numeric_field.hpp"
#include "../windows/component_animation_controls.hpp"
#include "../windows/inspector_refresh.hpp"
#include "../windows/mixed_value_widgets.hpp"
#include "../windows/product_canvas.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>

#include <algorithm>
#include <array>

namespace vecto_desktop {

using namespace vecto::ui::windows;
using vecto::ui::system_cursor;

ArtisticTextBar::ArtisticTextBar(DesktopShell& shell, QWidget* parent)
    : QFrame(parent), shell_(shell), editor_(shell.editor()), canvas_(&shell.canvas()) {
  setObjectName(QStringLiteral("ArtisticTextQuickSettings"));
  setAttribute(Qt::WA_StyledBackground, true);
  setAttribute(Qt::WA_NoMousePropagation, true);
  setCursor(system_cursor(Qt::ArrowCursor));
  auto* artistic_row = new QHBoxLayout(this);
  artistic_row->setContentsMargins(8, 2, 8, 2);
  artistic_row->setSpacing(8);
  artistic_row->addWidget(new QLabel(QStringLiteral("Artistic Text"),
                                     this));
  artistic_text_flip_ = new MixedStateCheckBox(QStringLiteral("Flip direction"),
                                       this);
  artistic_text_flip_->setObjectName(QStringLiteral("ArtisticTextFlipDirection"));
  artistic_text_flip_->setAccessibleName(QStringLiteral("Flip Artistic Text direction"));
  artistic_row->addWidget(artistic_text_flip_);
  artistic_text_offset_ = new vecto::ui::ScrubbableDoubleSpinBox(
      this);
  artistic_text_offset_->setObjectName(QStringLiteral("ArtisticTextNormalOffset"));
  artistic_text_offset_->setAccessibleName(QStringLiteral("Artistic Text normal offset"));
  artistic_text_offset_->setFieldLabel(QStringLiteral("Normal Offset"));
  artistic_text_offset_->setRange(-1000000.0, 1000000.0);
  artistic_text_offset_->setDecimals(2);
  artistic_text_offset_->setSingleStep(1.0);
  artistic_text_offset_->setScrubStep(0.25);
  artistic_text_offset_->setDefaultValue(0.0);
  artistic_text_offset_->setMinimumWidth(138);
  artistic_row->addWidget(artistic_text_offset_);
  artistic_text_deform_ = new MixedStateCheckBox(QStringLiteral("Deform text"),
                                         this);
  artistic_text_deform_->setObjectName(QStringLiteral("ArtisticTextDeform"));
  artistic_text_deform_->setAccessibleName(
      QStringLiteral("Bend glyph outlines continuously along the curve"));
  artistic_row->addWidget(artistic_text_deform_);
  hide();
  const auto set_artistic_boolean = [this](std::string_view property,
                                           Qt::CheckState state) {
    if (shell_.syncing() || state == Qt::PartiallyChecked) return;
    const auto result = editor_.properties.set_properties(
        {{std::string(property), state == Qt::Checked}},
        property == vecto::core::kTextPathDeform
            ? "Set Artistic Text Deformation" : "Flip Artistic Text Direction");
    if (!result.ok) command_failed(QString::fromStdString(result.message));
    else { canvas_->submit_scene(); sync_panels(); }
  };
  connect(artistic_text_flip_, &QCheckBox::checkStateChanged, this,
          [set_artistic_boolean](Qt::CheckState state) {
            set_artistic_boolean(vecto::core::kTextPathFlipDirection, state);
          });
  connect(artistic_text_deform_, &QCheckBox::checkStateChanged, this,
          [set_artistic_boolean](Qt::CheckState state) {
            set_artistic_boolean(vecto::core::kTextPathDeform, state);
          });
  connect(artistic_text_offset_, qOverload<double>(&QDoubleSpinBox::valueChanged),
          this, [this](double value) {
    if (shell_.syncing()) return;
    if (!editor_.session.transaction_active() &&
        !editor_.session.begin_transaction("Set Artistic Text Normal Offset").ok) return;
    const auto result = editor_.properties.stream_properties(
        {{std::string(vecto::core::kTextPathNormalOffset), value}});
    if (!result.ok) command_failed(QString::fromStdString(result.message));
    else canvas_->submit_scene();
  });
  connect(artistic_text_offset_, &QDoubleSpinBox::editingFinished, this, [this] {
    if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
    sync_panels();
  });
  artistic_text_offset_->setEditingCanceledCallback([this] {
    if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
    canvas_->submit_scene(); sync_panels();
  });
  for (const auto& [field, property] : std::array<std::pair<QWidget*, std::string_view>, 3>{{
           {artistic_text_flip_, vecto::core::kTextPathFlipDirection},
           {artistic_text_offset_, vecto::core::kTextPathNormalOffset},
           {artistic_text_deform_, vecto::core::kTextPathDeform}}})
    (void)authored_property_key(editor_, std::string(property),
        [this] { canvas_->submit_scene(); sync_panels(); },
        [this](QString error) { command_failed(error); }, field, this);
}

void ArtisticTextBar::refresh(bool tool_active) {
  const auto common_property = [this](std::string_view id)
      -> std::optional<vecto::core::PropertyDescriptor> {
    const std::string_view prefixes[]{id};
    const auto values = editor_.properties.common_properties({}, prefixes);
    const auto found = std::ranges::find(values, std::string(id),
                                         &vecto::core::PropertyDescriptor::id);
    return found == values.end() ? std::nullopt : std::optional{*found};
  };
  const auto artistic_offset = common_property(
      vecto::core::kTextPathNormalOffset);
  const auto artistic_flip = common_property(
      vecto::core::kTextPathFlipDirection);
  const auto artistic_deform = common_property(
      vecto::core::kTextPathDeform);
  const bool artistic_text_selected =
      artistic_offset && artistic_offset->eligible > 0;
  setVisible(
      tool_active || artistic_text_selected);
  artistic_text_offset_->setEnabled(artistic_offset.has_value());
  artistic_text_flip_->setEnabled(artistic_flip.has_value());
  artistic_text_deform_->setEnabled(artistic_deform.has_value());
  {
    const QSignalBlocker offset_blocker(artistic_text_offset_);
    const QSignalBlocker flip_blocker(artistic_text_flip_);
    const QSignalBlocker deform_blocker(artistic_text_deform_);
    set_numeric_mixed(*artistic_text_offset_,
        artistic_offset && artistic_offset->mixed,
        artistic_offset && artistic_offset->common_value
            ? std::optional{std::get<double>(*artistic_offset->common_value)}
            : std::optional<double>{});
    const auto checkbox_state = [](const auto& property) {
      if (property && property->mixed) return Qt::PartiallyChecked;
      return property && property->common_value && !property->mixed &&
                     std::get<bool>(*property->common_value)
                 ? Qt::Checked
                 : Qt::Unchecked;
    };
    artistic_text_flip_->setProperty(
        "mixed", artistic_flip && artistic_flip->mixed);
    artistic_text_deform_->setProperty(
        "mixed", artistic_deform && artistic_deform->mixed);
    artistic_text_flip_->setCheckState(checkbox_state(artistic_flip));
    artistic_text_deform_->setCheckState(checkbox_state(artistic_deform));
  }
  InspectorRefresh::refresh_animation(this);
  if (tool_active || artistic_text_selected)
    raise();
}

void ArtisticTextBar::sync_panels() { shell_.sync_panels({}); }

void ArtisticTextBar::command_failed(const QString& error) { shell_.show_warning(error); }

}  // namespace vecto_desktop
