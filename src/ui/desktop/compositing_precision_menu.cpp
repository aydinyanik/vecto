#include "compositing_precision_menu.hpp"
#include "../../renderer/compositing_precision_support.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtGui/QActionGroup>
#include <QtWidgets/QMenu>

namespace vecto_desktop {
namespace {
QString description(vecto::core::CompositingPrecision value) {
  return value == vecto::core::CompositingPrecision::full
      ? QStringLiteral("Exports, renders and the canvas's effects composite in 32-bit float: no banding "
                       "or drift through long effect chains, deep gradients and extreme HDR values. "
                       "Effect surfaces use twice the memory and about 2.5x the GPU time. Objects can "
                       "override it under General › Precision.")
      : QStringLiteral("Exports, renders and effects composite in 16-bit half float (about 3 decimal "
                       "digits): the fastest choice, with ample precision for most artwork. Objects "
                       "can still use 32-bit under General › Precision.");
}
// Rich text, so Qt word-wraps these long tooltips instead of one screen-wide line.
QString tooltip(vecto::core::CompositingPrecision value, bool unsupported) {
  auto text = description(value);
  if (unsupported)
    text += QStringLiteral(" This GPU cannot render 32-bit float, so Vecto renders 16-bit here.");
  return QStringLiteral("<p>") + text.toHtmlEscaped() + QStringLiteral("</p>");
}
}  // namespace

void add_compositing_precision_menu(QMenu& edit, vecto::core::EditorServices& editor,
                                    std::function<void(const vecto::core::ActionResult&)> applied) {
  using vecto::core::CompositingPrecision;
  auto* menu = edit.addMenu(QStringLiteral("Compositing Precision"));
  menu->setObjectName(QStringLiteral("CompositingPrecisionMenu"));
  menu->setToolTipsVisible(true);
  auto* group = new QActionGroup(menu);
  for (const auto value : vecto::core::kCompositingPrecisions) {
    const auto label = vecto::core::compositing_precision_label(value);
    auto* action = menu->addAction(QString::fromLatin1(label.data(), static_cast<qsizetype>(label.size())));
    action->setObjectName(QStringLiteral("CompositingPrecision_") +
                          QString::fromLatin1(vecto::core::compositing_precision_name(value).data()));
    action->setCheckable(true);
    action->setActionGroup(group);
    action->setToolTip(tooltip(value, false));
    QObject::connect(action, &QAction::triggered, menu, [&editor, applied, value] {
      applied(editor.colors.set_compositing_precision(value));
    });
  }
  QObject::connect(menu, &QMenu::aboutToShow, menu, [&editor, group] {
    const auto current = editor.session.document().color.compositing_precision();
    const auto actions = group->actions();
    const bool idle = !editor.session.transaction_active() && !editor.session.text_edit().has_value();
    for (std::size_t index = 0; index < vecto::core::kCompositingPrecisions.size(); ++index) {
      auto* action = actions[static_cast<qsizetype>(index)];
      action->setChecked(vecto::core::kCompositingPrecisions[index] == current);
      action->setEnabled(idle);
    }
    // Ganesh without RGBA_F32 surfaces renders 32-bit documents in 16-bit; only a
    // Vulkan canvas context with the patched Skia reports support.
    actions.back()->setToolTip(tooltip(CompositingPrecision::full,
                                       vecto::renderer::canvas_full_precision() != true));
  });
}
}  // namespace vecto_desktop
