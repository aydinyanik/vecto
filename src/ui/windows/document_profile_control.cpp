#include "document_profile_control.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include "product_dialog.hpp"

#include <QtWidgets/QPushButton>

namespace vecto::ui::windows {

DocumentProfileControl::DocumentProfileControl(core::EditorServices& editor, std::function<void(const core::ActionResult&)> applied,
                       QWidget* parent)
  : QComboBox(parent), editor_(editor), applied_(std::move(applied)) {
  setObjectName(QStringLiteral("documentColorProfile"));
  setAccessibleName(QStringLiteral("Document color profile"));
  setToolTip(QStringLiteral("Editing profile for the whole document. Color controls and new colors use it."));
  for (const auto profile : core::kColorProfiles) addItem(label(profile), static_cast<int>(profile));
  connect(this, qOverload<int>(&QComboBox::activated), this, [this](int index) {
    const auto profile = static_cast<core::ColorProfile>(itemData(index).toInt());
    if (profile == editor_.session.document().color.color_profile()) return;
    ProductDialog ask(this, QStringLiteral("Document Color Profile"),
        QStringLiteral("Change the document profile to %1?\n\nConvert keeps the artwork looking the same. Assign "
                       "keeps the RGB numbers, so colors may shift. Placed images keep their own profiles either way.")
            .arg(label(profile)),
        DialogTone::question, u"palette");
    auto* convert = ask.add_button(QStringLiteral("Convert Colors"), QDialog::Accepted, ProductDialog::ButtonRole::primary);
    auto* assign = ask.add_button(QStringLiteral("Assign Profile"), QDialog::Accepted);
    auto* keep = ask.add_button(QStringLiteral("New Colors Only"), QDialog::Accepted);
    keep->setToolTip(QStringLiteral("Leave existing colors in their current profile"));
    ask.add_cancel_button();
    ask.set_default_button(convert);
    ask.exec();
    const auto* chosen = ask.clicked_button();
    if (chosen == convert || chosen == assign)
      applied_(editor_.colors.change_document_color_profile(
          profile, chosen == convert ? core::ColorProfileChange::convert : core::ColorProfileChange::assign));
    else if (chosen == keep) applied_(editor_.colors.set_document_color_profile(profile));
    refresh();
  });
}

void DocumentProfileControl::refresh() {
  const QSignalBlocker block(this);
  setCurrentIndex(findData(static_cast<int>(editor_.session.document().color.color_profile())));
  setEnabled(!editor_.session.transaction_active() && !editor_.session.text_edit().has_value());
}

QString DocumentProfileControl::label(core::ColorProfile profile) {
  const auto text = core::color_profile_label(profile);
  return QString::fromLatin1(text.data(), static_cast<qsizetype>(text.size()));
}

}  // namespace vecto::ui::windows
