#include "crash_notice.hpp"
#include "attribute_help.hpp"
#include "product_dialog.hpp"

#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>
#include <QtWidgets/QPushButton>
#include <algorithm>

namespace vecto::ui::windows {

void show_crash_notice(QWidget* parent, const std::vector<CrashReporter::Ending>& endings, const QString& directory,
                       const std::function<void()>& restore_backup) {
  if (endings.empty()) return;
  const auto& last = endings.back();
  QString informative;
  const auto shown = std::min<std::size_t>(last.actions.size(), 8);
  for (auto action = last.actions.end() - std::ptrdiff_t(shown); action != last.actions.end(); ++action)
    informative += QString::fromStdString(*action) + QLatin1Char('\n');
  if (!informative.isEmpty()) informative.prepend(QStringLiteral("Last actions:\n"));
  if (endings.size() > 1) informative += QStringLiteral("\n%1 earlier sessions also ended unexpectedly.").arg(endings.size() - 1);
  ProductDialog box(parent, QStringLiteral("Vecto closed unexpectedly"),
                    last.crashed ? QStringLiteral("Vecto crashed last time. A crash report was saved.")
                                 : QStringLiteral("Vecto ended last time without closing normally or writing a crash report. The "
                                                  "system may have stopped it, for example when memory ran out. Its last actions were saved."),
                    DialogTone::warning);
  if (!informative.trimmed().isEmpty()) box.add_detail(informative.trimmed());
  if (!last.report.empty()) box.add_detail(QString::fromStdString(last.report.string()));
  auto* open = box.add_button(QStringLiteral("Open Report Folder"), 2, ProductDialog::ButtonRole::secondary, u"folder-open");
  QPushButton* restore = nullptr;
  if (restore_backup) {
    restore = box.add_button(QStringLiteral("Restore from Backup…"), 3, ProductDialog::ButtonRole::secondary, u"history");
    restore->setObjectName(QStringLiteral("CrashRestoreBackup"));
    bind_attribute_help(restore);
  }
  box.set_default_button(box.add_button(QStringLiteral("Close"), QDialog::Accepted, ProductDialog::ButtonRole::primary));
  box.exec();
  if (box.clicked_button() == open) QDesktopServices::openUrl(QUrl::fromLocalFile(directory));
  if (restore && box.clicked_button() == restore) restore_backup();
}

}  // namespace vecto::ui::windows
