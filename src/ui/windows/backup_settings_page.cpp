#include "backup_settings_page.hpp"
#include "attribute_help.hpp"
#include "file_browser_dialog.hpp"
#include "../numeric_field.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
std::filesystem::path path(const QString& text) {
  const auto utf8 = QDir::cleanPath(text.trimmed()).toUtf8();
  return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}
QString display(const std::filesystem::path& value) {
  return QDir::toNativeSeparators(QString::fromUtf8(value.generic_u8string().c_str()));
}
QLabel* help_label(const QString& text, QWidget* parent) {
  auto* label = new QLabel(text, parent);
  label->setWordWrap(true); label->setObjectName(QStringLiteral("SettingsHelp"));
  return label;
}
}  // namespace

QString default_backup_folder() {
  return QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
      .filePath(QStringLiteral("Vecto/Backups"));
}

application::BackupSettings load_backup_settings() {
  const QSettings settings;
  application::BackupSettings result;
  result.enabled = settings.value(QStringLiteral("backup/enabled"), result.enabled).toBool();
  result.interval_minutes = std::clamp(settings.value(QStringLiteral("backup/intervalMinutes"),
                                                      result.interval_minutes).toInt(), 1, 240);
  result.keep.recent = std::clamp(settings.value(QStringLiteral("backup/keepRecent"), result.keep.recent).toInt(), 1, 999);
  result.keep.hourly = std::clamp(settings.value(QStringLiteral("backup/keepHourly"), result.keep.hourly).toInt(), 0, 999);
  result.keep.daily = std::clamp(settings.value(QStringLiteral("backup/keepDaily"), result.keep.daily).toInt(), 0, 999);
  result.location = settings.value(QStringLiteral("backup/location")).toString() == QStringLiteral("document")
      ? application::BackupLocation::document_folder : application::BackupLocation::user_folder;
  const auto folder = settings.value(QStringLiteral("backup/folder")).toString().trimmed();
  result.user_folder = path(folder.isEmpty() ? default_backup_folder() : folder);
  return result;
}

BackupSettingsPage::BackupSettingsPage(QWidget* parent) : QWidget(parent) {
  const auto saved = load_backup_settings();
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 8, 8);
  layout->setSpacing(12);
  auto* title = new QLabel(QStringLiteral("Auto-save & Backups"), this);
  title->setObjectName(QStringLiteral("SettingsHeading")); layout->addWidget(title);
  auto* description = new QLabel(QStringLiteral(
      "Vecto writes timestamped backup copies of every open project. Backups never overwrite your documents; "
      "open one with File › Restore from Backup…"), this);
  description->setWordWrap(true); layout->addWidget(description);

  enabled_ = new QCheckBox(QStringLiteral("Auto-save backups"), this);
  enabled_->setObjectName(QStringLiteral("BackupAutoSave"));
  enabled_->setChecked(saved.enabled); layout->addWidget(enabled_);
  const auto count_field = [this](const QString& name, const QString& prefix, const QString& suffix,
                                  double minimum, double maximum, double fallback, double value) {
    auto* field = new ScrubbableDoubleSpinBox(this);
    field->setObjectName(name); field->setAccessibleName(prefix);
    field->setPrefix(prefix); field->setSuffix(suffix); field->setDecimals(0);
    field->setRange(minimum, maximum); field->setSingleStep(1); field->setDefaultValue(fallback);
    field->setValue(value);
    bind_attribute_help(field);
    return field;
  };
  const application::BackupSettings defaults;
  interval_ = count_field(QStringLiteral("BackupInterval"), QStringLiteral("Every"), QStringLiteral(" min"),
                          1, 240, defaults.interval_minutes, saved.interval_minutes);
  layout->addWidget(interval_);
  recent_ = count_field(QStringLiteral("BackupKeepRecent"), QStringLiteral("Recent"), QStringLiteral(" backups"),
                        1, 999, defaults.keep.recent, saved.keep.recent);
  hourly_ = count_field(QStringLiteral("BackupKeepHourly"), QStringLiteral("Hourly"), QStringLiteral(" hours"),
                        0, 999, defaults.keep.hourly, saved.keep.hourly);
  daily_ = count_field(QStringLiteral("BackupKeepDaily"), QStringLiteral("Daily"), QStringLiteral(" days"),
                       0, 999, defaults.keep.daily, saved.keep.daily);
  auto* counts = new QHBoxLayout;
  counts->addWidget(recent_, 1); counts->addWidget(hourly_, 1); counts->addWidget(daily_, 1);
  layout->addLayout(counts);
  layout->addWidget(help_label(QStringLiteral(
      "Per document, Vecto keeps the most recent backups, plus the last backup of each hour and each day you "
      "worked on it. The defaults keep the last hour in 5-minute steps, the last 24 working hours and the "
      "last 7 working days. A backup is only written when the document changed, so breaks use up no hours or days."), this));

  auto* location_row = new QHBoxLayout;
  auto* location_label = new QLabel(QStringLiteral("Location"), this);
  location_ = new QComboBox(this);
  location_->setObjectName(QStringLiteral("BackupLocation"));
  location_->setAccessibleName(location_label->text());
  location_->addItem(QStringLiteral("Backup folder"), static_cast<int>(application::BackupLocation::user_folder));
  location_->addItem(QStringLiteral("Next to the document (Backups subfolder)"),
                     static_cast<int>(application::BackupLocation::document_folder));
  location_->setCurrentIndex(location_->findData(static_cast<int>(saved.location)));
  location_label->setBuddy(location_);
  location_row->addWidget(location_label); location_row->addWidget(location_, 1);
  layout->addLayout(location_row);

  auto* folder_label = new QLabel(QStringLiteral("Backup folder"), this); layout->addWidget(folder_label);
  auto* folder_row = new QHBoxLayout;
  folder_ = new QLineEdit(display(saved.user_folder), this);
  folder_->setObjectName(QStringLiteral("BackupFolder"));
  folder_->setPlaceholderText(QDir::toNativeSeparators(default_backup_folder()));
  folder_label->setBuddy(folder_);
  browse_ = new QPushButton(QStringLiteral("Browse…"), this);
  browse_->setObjectName(QStringLiteral("BrowseBackupFolder")); browse_->setAutoDefault(false);
  reset_ = new QPushButton(QStringLiteral("Default"), this);
  reset_->setObjectName(QStringLiteral("ResetBackupFolder")); reset_->setAutoDefault(false);
  folder_row->addWidget(folder_, 1); folder_row->addWidget(browse_); folder_row->addWidget(reset_);
  layout->addLayout(folder_row);
  layout->addWidget(help_label(QStringLiteral(
      "Unsaved documents always use the backup folder. Their backups are removed after 30 days, or after the "
      "Daily period if that is longer."), this));
  layout->addStretch();
  for (QWidget* widget : {static_cast<QWidget*>(enabled_), static_cast<QWidget*>(location_), static_cast<QWidget*>(folder_),
                          static_cast<QWidget*>(browse_), static_cast<QWidget*>(reset_)})
    bind_attribute_help(widget);

  const auto update = [this] {
    for (QWidget* widget : {static_cast<QWidget*>(interval_), static_cast<QWidget*>(recent_),
                            static_cast<QWidget*>(hourly_), static_cast<QWidget*>(daily_),
                            static_cast<QWidget*>(location_)})
      widget->setEnabled(enabled_->isChecked());
    reset_->setEnabled(path(folder_->text()) != path(default_backup_folder()));
    if (changed) changed();
  };
  connect(enabled_, &QCheckBox::toggled, this, update);
  connect(interval_, &QDoubleSpinBox::valueChanged, this, update);
  for (auto* field : {recent_, hourly_, daily_}) connect(field, &QDoubleSpinBox::valueChanged, this, update);
  connect(location_, &QComboBox::currentIndexChanged, this, update);
  connect(folder_, &QLineEdit::textChanged, this, update);
  connect(reset_, &QPushButton::clicked, this, [this] { folder_->setText(QDir::toNativeSeparators(default_backup_folder())); });
  connect(browse_, &QPushButton::clicked, this, [this] {
    FileBrowserRequest request; request.mode = FileBrowserMode::folder;
    request.title = QStringLiteral("Select backup folder"); request.current_path = folder_->text();
    const auto selected = run_file_browser(this, request);
    if (!selected.isEmpty()) folder_->setText(QDir::toNativeSeparators(selected));
  });
  update();
}

application::BackupSettings BackupSettingsPage::edited() const {
  application::BackupSettings result;
  result.enabled = enabled_->isChecked();
  result.interval_minutes = static_cast<int>(std::lround(interval_->value()));
  result.keep = {static_cast<int>(std::lround(recent_->value())), static_cast<int>(std::lround(hourly_->value())),
                 static_cast<int>(std::lround(daily_->value()))};
  result.location = static_cast<application::BackupLocation>(location_->currentData().toInt());
  result.user_folder = path(folder_->text().trimmed().isEmpty() ? default_backup_folder() : folder_->text());
  return result;
}

bool BackupSettingsPage::dirty() const {
  const auto saved = load_backup_settings();
  const auto value = edited();
  return value.enabled != saved.enabled || value.interval_minutes != saved.interval_minutes ||
      value.keep.recent != saved.keep.recent || value.keep.hourly != saved.keep.hourly ||
      value.keep.daily != saved.keep.daily ||
      value.location != saved.location || value.user_folder != saved.user_folder;
}

QString BackupSettingsPage::apply() {
  if (!dirty()) return {};
  const auto value = edited();
  std::error_code error;
  std::filesystem::create_directories(value.user_folder, error);
  if (error || !QFileInfo(display(value.user_folder)).isWritable())
    return QStringLiteral("The backup folder cannot be created or is not writable.");
  QSettings settings;
  settings.setValue(QStringLiteral("backup/enabled"), value.enabled);
  settings.setValue(QStringLiteral("backup/intervalMinutes"), value.interval_minutes);
  settings.setValue(QStringLiteral("backup/keepRecent"), value.keep.recent);
  settings.setValue(QStringLiteral("backup/keepHourly"), value.keep.hourly);
  settings.setValue(QStringLiteral("backup/keepDaily"), value.keep.daily);
  settings.setValue(QStringLiteral("backup/location"), value.location == application::BackupLocation::document_folder
      ? QStringLiteral("document") : QStringLiteral("user"));
  // An empty value follows the platform default if it ever moves.
  settings.setValue(QStringLiteral("backup/folder"), value.user_folder == path(default_backup_folder())
      ? QString{} : display(value.user_folder));
  settings.sync();
  if (settings.status() != QSettings::NoError) return QStringLiteral("Could not save backup settings.");
  folder_->setText(display(value.user_folder));
  return {};
}
} // namespace vecto::ui::windows
