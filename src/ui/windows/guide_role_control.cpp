#include "guide_role_control.hpp"

#include "attribute_help.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/property_commands.hpp"

#include <QtWidgets/QHBoxLayout>

#include <variant>

namespace vecto::ui::windows {

GuideRoleControl::GuideRoleControl(core::EditorServices& editor, std::function<void()> changed,
                                   std::function<void(QString)> failed, int indent, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("GuideRoleControl"));
  auto* layout = new QHBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  guide_ = new MixedStateCheckBox(QStringLiteral("Guide"), this);
  guide_->setObjectName(QStringLiteral("attributeGuide"));
  guide_->setAccessibleName(QStringLiteral("Guide"));
  bind_attribute_help(guide_, QString::fromLatin1(core::kNodeGuide.data(), qsizetype(core::kNodeGuide.size())));
  bind_check_default(guide_, false);
  // No key button: the role is not keyable. The indent lines it up with Clip children.
  layout->addSpacing(indent);
  layout->addWidget(guide_);
  layout->addStretch(1);
  connect(guide_, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
    if (refreshing_ || state == Qt::PartiallyChecked) return;
    const auto result =
        editor_.properties.set_properties({{std::string(core::kNodeGuide), state == Qt::Checked}}, "Set Guide");
    if (!result.ok && failed_) failed_(QString::fromStdString(result.message));
    if (changed_) changed_();
  });
}

void GuideRoleControl::refresh() {
  refreshing_ = true;
  const QSignalBlocker block(guide_);
  const auto properties = editor_.properties.common_properties(core::kNodeGuide);
  const auto* guide = properties.empty() ? nullptr : &properties.front();
  setVisible(guide != nullptr);
  guide_->setEnabled(guide != nullptr);
  const bool on = guide && !guide->mixed && guide->common_value && std::get<bool>(*guide->common_value);
  guide_->setCheckState(!guide || guide->mixed ? Qt::PartiallyChecked : on ? Qt::Checked : Qt::Unchecked);
  refreshing_ = false;
}

}  // namespace vecto::ui::windows
