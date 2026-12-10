#include "backup_restore_dialog.hpp"
#include "attribute_help.hpp"
#include "product_dialog.hpp"
#include "ui_theme.hpp"
#include "window_header.hpp"
#include <QCheckBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QRegularExpression>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
QString text(const std::filesystem::path& value) {
  return QDir::toNativeSeparators(QString::fromUtf8(value.generic_u8string().c_str()));
}
QString when(const QLocale& locale, const QDateTime& time) {
  return locale.toString(time.date(), QLocale::ShortFormat) + QLatin1Char(' ') +
      locale.toString(time.time(), QLocale::ShortFormat);
}
// Unsaved documents are stored as "<name> (started YYYY-MM-DD HH-MM-SS)" so files
// sort and stay portable; show that start time in the user's format instead.
QString display_name(const QString& stored, const QLocale& locale) {
  static const QRegularExpression started(QStringLiteral("^(.*) \\(started (\\d{4}-\\d\\d-\\d\\d \\d\\d-\\d\\d-\\d\\d)\\)$"));
  const auto match = started.match(stored);
  if (!match.hasMatch()) return stored;
  const auto time = QDateTime::fromString(match.captured(2), QStringLiteral("yyyy-MM-dd HH-mm-ss"));
  return time.isValid() ? match.captured(1) + QStringLiteral(" (started ") + when(locale, time) + QLatin1Char(')') : stored;
}
QString age(std::chrono::system_clock::time_point time) {
  const auto minutes = std::chrono::duration_cast<std::chrono::minutes>(std::chrono::system_clock::now() - time).count();
  if (minutes < 1) return QStringLiteral("just now");
  if (minutes < 60) return QStringLiteral("%1 min ago").arg(minutes);
  if (minutes < 48 * 60) return QStringLiteral("%1 h ago").arg(minutes / 60);
  return QStringLiteral("%1 days ago").arg(minutes / (24 * 60));
}
}  // namespace

QString choose_backup(QWidget* parent, const std::vector<std::filesystem::path>& folders,
                      const std::function<bool(const application::BackupEntry&)>& current) {
  const auto entries = application::list_backups(folders);
  if (entries.empty()) {
    show_message(parent, DialogTone::info, QStringLiteral("Restore from Backup"),
                 QStringLiteral("No backups were found. Turn on auto-save in Settings › Auto-save & Backups."));
    return {};
  }
  QDialog dialog(parent);
  dialog.setObjectName(QStringLiteral("BackupRestoreDialog"));
  dialog.setWindowTitle(QStringLiteral("Restore from Backup"));
  dialog.setPalette(product_palette());
  dialog.setStyleSheet(product_theme());
  dialog.resize(720, 420);
  dialog.setMinimumSize(480, 280);
  auto* layout = new QVBoxLayout(&dialog);
  layout->setContentsMargins(16, 12, 16, 16);
  layout->setSpacing(10);
  auto* help = new QLabel(QStringLiteral(
      "A backup opens as a new unsaved project. Save it to replace or keep your document."), &dialog);
  help->setObjectName(QStringLiteral("SettingsHelp"));
  help->setWordWrap(true);
  layout->addWidget(help);
  auto* filter = new QCheckBox(QStringLiteral("Only this document"), &dialog);
  filter->setObjectName(QStringLiteral("BackupFilterCurrent"));
  const bool has_current = std::ranges::any_of(entries, current);
  filter->setChecked(has_current); filter->setEnabled(has_current);
  bind_attribute_help(filter);
  layout->addWidget(filter);
  auto* list = new QTreeWidget(&dialog);
  list->setObjectName(QStringLiteral("BackupList"));
  list->setAccessibleName(QStringLiteral("Backups"));
  list->setHeaderLabels({QStringLiteral("Document"), QStringLiteral("Backed up"), QStringLiteral("Size")});
  list->setRootIsDecorated(false); list->setUniformRowHeights(true);
  list->header()->setStretchLastSection(false);
  list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  list->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
  bind_attribute_help(list);
  // The system locale, not the application default, so dates and the 12/24-hour
  // clock follow the user's regional format settings.
  const auto locale = QLocale::system();
  for (const auto& entry : entries) {
    const auto time = QDateTime::fromSecsSinceEpoch(
        std::chrono::duration_cast<std::chrono::seconds>(entry.time.time_since_epoch()).count());
    const auto name = display_name(QString::fromUtf8(entry.document.c_str()), locale);
    auto* item = new QTreeWidgetItem(list, {name, when(locale, time) + QStringLiteral(" · ") + age(entry.time),
        locale.formattedDataSize(static_cast<qint64>(entry.size))});
    item->setData(0, Qt::UserRole, text(entry.path));
    item->setData(0, Qt::UserRole + 1, current(entry));
    item->setToolTip(0, name + QLatin1Char('\n') + text(entry.path));
    item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
  }
  layout->addWidget(list, 1);

  auto* buttons = new QHBoxLayout;
  buttons->setSpacing(8);
  buttons->addStretch();
  const auto button = [&](const QString& label, const QString& name) {
    auto* result = new QPushButton(label, &dialog);
    result->setObjectName(name); result->setAutoDefault(false);
    bind_attribute_help(result);
    buttons->addWidget(result);
    return result;
  };
  auto* reveal = button(QStringLiteral("Show in Folder"), QStringLiteral("ShowBackupFolder"));
  auto* cancel = new QPushButton(QStringLiteral("Cancel"), &dialog);
  cancel->setAutoDefault(false);
  buttons->addWidget(cancel);
  auto* open = button(QStringLiteral("Open Backup"), QStringLiteral("OpenBackup"));
  open->setDefault(true);
  layout->addLayout(buttons);

  const auto refresh = [filter, list, open, reveal] {
    QTreeWidgetItem* first = nullptr;
    for (int i = 0; i < list->topLevelItemCount(); ++i) {
      auto* item = list->topLevelItem(i);
      item->setHidden(filter->isChecked() && !item->data(0, Qt::UserRole + 1).toBool());
      if (!item->isHidden() && !first) first = item;
    }
    if (!list->currentItem() || list->currentItem()->isHidden()) list->setCurrentItem(first);
    open->setEnabled(list->currentItem()); reveal->setEnabled(list->currentItem());
  };
  QObject::connect(filter, &QCheckBox::toggled, &dialog, refresh);
  QObject::connect(list, &QTreeWidget::currentItemChanged, &dialog, refresh);
  QObject::connect(list, &QTreeWidget::itemDoubleClicked, &dialog, [&dialog] { dialog.accept(); });
  QObject::connect(open, &QPushButton::clicked, &dialog, &QDialog::accept);
  QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
  QObject::connect(reveal, &QPushButton::clicked, &dialog, [list] {
    if (auto* item = list->currentItem())
      QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(item->data(0, Qt::UserRole).toString()).absolutePath()));
  });
  refresh();
  list->setFocus();
  install_scrollbar_hover_cursors(dialog);
  install_title_bar(dialog, dialog.windowTitle(), true);
  if (dialog.exec() != QDialog::Accepted || !list->currentItem()) return {};
  return list->currentItem()->data(0, Qt::UserRole).toString();
}
} // namespace vecto::ui::windows
