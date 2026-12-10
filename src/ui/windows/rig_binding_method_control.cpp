#include "rig_binding_method_control.hpp"

#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtGui/QResizeEvent>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>

#include <algorithm>
#include <optional>

namespace vecto::ui::windows {

RigBindingMethodControl::RigBindingMethodControl(core::EditorServices& editor, std::function<void()> changed,
                                                 std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  label_ = new QLabel(QStringLiteral("Method"), this);
  method_ = new QComboBox(this);
  label_->setBuddy(method_);
  method_->setAccessibleName(QStringLiteral("Rig Binding method"));
  method_->addItem(QStringLiteral("Curve Follow"), int(core::RigBindingMethod::curve_follow));
  method_->addItem(QStringLiteral("Weighted"), int(core::RigBindingMethod::weighted));
  method_->addItem(QStringLiteral("Mesh"), int(core::RigBindingMethod::mesh));
  method_->setPlaceholderText(QStringLiteral("Mixed"));
  const auto help = QStringLiteral(
      "Curve Follow bends the artwork along one parent-to-child Bone route. Weighted blends each Bone's "
      "motion by automatic weights, so branching Bones can share one part. Mesh bends a shape-keeping mesh of "
      "the artwork, captured now, with each Bone holding it along its length: no weights to paint. Switching "
      "keeps the bind pose; Rebind captures the artwork again.");
  method_->setToolTip(help);
  method_->setAccessibleDescription(help);
  connect(method_, &QComboBox::activated, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    const auto method = static_cast<core::RigBindingMethod>(method_->itemData(index).toInt());
    const auto result = editor_.drawing_layers.set_rig_binding_method(method);
    if (!result.ok && failed_) failed_(QString::fromStdString(result.message));
    if (changed_) changed_();
    refresh();
  });
}

void RigBindingMethodControl::refresh() {
  refreshing_ = true;
  const auto& doc = editor_.session.displayed_document();
  std::optional<core::RigBindingMethod> shown;
  bool any = false, mixed = false;
  for (const auto& id : editor_.session.inspected_selection().ordered) {
    const auto* bend = doc.find_bend(id);
    if (!bend || bend->kind != core::DeformerKind::rig_binding) continue;
    if (any && shown != bend->rig_binding.method) mixed = true;
    shown = bend->rig_binding.method;
    any = true;
  }
  setVisible(any);
  method_->setCurrentIndex(!any || mixed ? -1 : method_->findData(int(*shown)));
  refreshing_ = false;
}

void RigBindingMethodControl::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  label_->setGeometry(0, 0, 90, height());
  method_->setGeometry(90, 0, std::max(0, width() - 90), height());
}

}  // namespace vecto::ui::windows
