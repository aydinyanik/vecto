#include "automation_settings_page.hpp"
#include "attribute_help.hpp"
#include <QCheckBox>
#include <QCoreApplication>
#include <QLabel>
#include <QSettings>
#include <QVBoxLayout>

namespace vecto::ui::windows {
namespace {
constexpr auto preference_key = "automation/enabled";
constexpr auto object_name = "automationPreferences";
}  // namespace

AutomationPreferences::AutomationPreferences(QObject* parent) : QObject(parent) {
  setObjectName(QString::fromLatin1(object_name));
  enabled_ = QSettings().value(QString::fromLatin1(preference_key), true).toBool();
}

bool AutomationPreferences::set_enabled(bool enabled) {
  if (enabled_ == enabled) return true;
  QSettings settings;
  settings.setValue(QString::fromLatin1(preference_key), enabled);
  settings.sync();
  if (settings.status() != QSettings::NoError) return false;
  enabled_ = enabled;
  emit changed();
  return true;
}

AutomationPreferences& automation_preferences() {
  auto* app = QCoreApplication::instance();
  Q_ASSERT(app);
  auto* preferences = app->findChild<AutomationPreferences*>(QString::fromLatin1(object_name), Qt::FindDirectChildrenOnly);
  if (!preferences) preferences = new AutomationPreferences(app);
  return *preferences;
}

AutomationSettingsPage::AutomationSettingsPage(QWidget* parent) : QWidget(parent) {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 8, 8);
  layout->setSpacing(12);
  auto* title = new QLabel(QStringLiteral("Python & MCP"), this);
  title->setObjectName(QStringLiteral("SettingsHeading")); layout->addWidget(title);
  auto* description = new QLabel(QStringLiteral(
      "Scripts using the vecto Python package and AI assistants using the vecto-mcp server control this desktop "
      "through a private endpoint that only your user account can open."), this);
  description->setWordWrap(true); layout->addWidget(description);
  enabled_ = new QCheckBox(QStringLiteral("Allow Python and MCP connections"), this);
  enabled_->setObjectName(QStringLiteral("AutomationEnabled"));
  enabled_->setChecked(automation_preferences().enabled());
  bind_attribute_help(enabled_);
  layout->addWidget(enabled_);
  auto* help = new QLabel(QStringLiteral(
      "Turning this off closes the endpoint immediately: connected clients are disconnected and running "
      "automation jobs are cancelled. Turning it on again publishes a new endpoint; clients must attach again."), this);
  help->setObjectName(QStringLiteral("SettingsHelp")); help->setWordWrap(true);
  layout->addWidget(help);
  layout->addStretch();
  connect(enabled_, &QCheckBox::toggled, this, [this] { if (changed) changed(); });
}

bool AutomationSettingsPage::dirty() const { return enabled_->isChecked() != automation_preferences().enabled(); }

QString AutomationSettingsPage::apply() {
  if (!dirty()) return {};
  return automation_preferences().set_enabled(enabled_->isChecked())
      ? QString{} : QStringLiteral("Could not save Python & MCP settings.");
}
} // namespace vecto::ui::windows
