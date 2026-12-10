#pragma once
#include <QtCore/QObject>
#include <QtCore/QVariantMap>
#include <QtDBus/QDBusConnection>
#include <QtDBus/QDBusObjectPath>
#include <QtDBus/QDBusArgument>
#include <functional>

namespace vecto::ui::windows {
struct PortalShortcutEntry {
  QString id;
  QVariantMap properties;
};
QDBusArgument& operator<<(QDBusArgument&, const PortalShortcutEntry&);
const QDBusArgument& operator>>(const QDBusArgument&, PortalShortcutEntry&);
class PortalShortcut final : public QObject {
  Q_OBJECT
 public:
  PortalShortcut(std::function<void()> activated, std::function<void(QString)> status);
  ~PortalShortcut() override;
  bool bound() const { return bound_; }
  bool can_start() const { return bound_ || fallback_; }
  bool pending() const { return pending_; }
  QString trigger() const { return trigger_; }
 private slots:
  void response(uint, const QVariantMap&);
  void activated(const QDBusObjectPath&, const QString&, qulonglong, const QVariantMap&);
  void changed(const QDBusObjectPath&, const QList<PortalShortcutEntry>&);
  void closed(const QVariantMap&);
 private:
  void request(const QString&, QVariantList, QVariantMap);
  void fail(const QString&, bool fallback = false);
  void disconnect_request();
  QDBusConnection bus_;
  std::function<void()> activated_;
  std::function<void(QString)> status_;
  QString session_, request_, trigger_;
  bool binding_{}, bound_{}, fallback_{};
  bool pending_{true};
};
}

Q_DECLARE_METATYPE(vecto::ui::windows::PortalShortcutEntry)
