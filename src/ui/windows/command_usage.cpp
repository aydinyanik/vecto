#include "command_usage.hpp"

#include <QtCore/QDateTime>
#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QSettings>
#include <QtCore/QVariantMap>
#include <QtGui/QAction>

namespace vecto::ui::windows {
namespace {

const QString kCountsSetting = QStringLiteral("commandSearch/toolUsageCounts");
const QString kLastUsedSetting = QStringLiteral("commandSearch/toolLastUsed");

struct UsageStore {
  QHash<QString, qulonglong> counts;
  QHash<QString, qlonglong> last_used;
};

UsageStore load_store() {
  UsageStore store;
  const QSettings settings;
  const QVariantMap counts = settings.value(kCountsSetting).toMap();
  for (auto item = counts.cbegin(); item != counts.cend(); ++item)
    store.counts.insert(item.key(), item.value().toULongLong());
  const QVariantMap last_used = settings.value(kLastUsedSetting).toMap();
  for (auto item = last_used.cbegin(); item != last_used.cend(); ++item)
    store.last_used.insert(item.key(), item.value().toLongLong());
  return store;
}

// Loaded on first use, once the application's settings identity is set. Searches
// read this copy, so ranking results never touches the settings file while typing.
UsageStore& usage_store() {
  static UsageStore store = load_store();
  return store;
}

}  // namespace

QString command_usage_key(const QAction& action) {
  if (!action.objectName().isEmpty()) return QStringLiteral("tool:") + action.objectName();
  return QStringLiteral("tool:action:") + QString(action.text()).remove(QLatin1Char('&'));
}

qulonglong command_usage_count(const QString& key) {
  return usage_store().counts.value(key);
}

qlonglong command_last_used(const QString& key) {
  return usage_store().last_used.value(key);
}

void record_command_usage(const QString& key) {
  auto& store = usage_store();
  store.counts[key] += 1;
  store.last_used[key] = QDateTime::currentMSecsSinceEpoch();
  QVariantMap counts;
  QVariantMap last_used;
  for (auto item = store.counts.cbegin(); item != store.counts.cend(); ++item)
    counts.insert(item.key(), QVariant::fromValue<qulonglong>(item.value()));
  for (auto item = store.last_used.cbegin(); item != store.last_used.cend(); ++item)
    last_used.insert(item.key(), item.value());
  QSettings settings;
  settings.setValue(kCountsSetting, counts);
  settings.setValue(kLastUsedSetting, last_used);
}

void track_command_usage(QAction& action) {
  if (action.property("commandSearchUsageConnected").toBool()) return;
  action.setProperty("commandSearchUsageConnected", true);
  QObject::connect(&action, &QAction::triggered, &action,
                   [key = command_usage_key(action)] { record_command_usage(key); });
}

}  // namespace vecto::ui::windows
