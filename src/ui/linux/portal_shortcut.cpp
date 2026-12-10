#include "portal_shortcut.hpp"
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtCore/QUuid>
#include <QtDBus/QDBusArgument>
#include <QtDBus/QDBusMetaType>
#include <QtDBus/QDBusError>
#include <QtDBus/QDBusPendingCallWatcher>
#include <QtDBus/QDBusPendingReply>

namespace vecto::ui::windows {
QDBusArgument& operator<<(QDBusArgument& argument, const PortalShortcutEntry& entry) {
  argument.beginStructure();
  argument << entry.id << entry.properties;
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, PortalShortcutEntry& entry) {
  argument.beginStructure();
  argument >> entry.id >> entry.properties;
  argument.endStructure();
  return argument;
}
namespace {
const QString service = QStringLiteral("org.freedesktop.portal.Desktop");
const QString path = QStringLiteral("/org/freedesktop/portal/desktop");
const QString interface = QStringLiteral("org.freedesktop.portal.GlobalShortcuts");
const QString request_interface = QStringLiteral("org.freedesktop.portal.Request");
const QString session_interface = QStringLiteral("org.freedesktop.portal.Session");
QString token() { return QStringLiteral("vecto_stop_") + QUuid::createUuid().toString(QUuid::Id128); }
QString handle(const QDBusConnection& bus, const QString& kind, const QString& token) {
  auto sender = bus.baseService().mid(1);
  sender.replace('.', '_');
  return path + '/' + kind + '/' + sender + '/' + token;
}
void close(const QDBusConnection& bus, const QString& path, const QString& type) {
  if (!path.isEmpty()) bus.send(QDBusMessage::createMethodCall(service, path, type, "Close"));
}
}

PortalShortcut::PortalShortcut(std::function<void()> activated, std::function<void(QString)> status)
    : bus_(QDBusConnection::sessionBus()), activated_(std::move(activated)), status_(std::move(status)) {
  qDBusRegisterMetaType<PortalShortcutEntry>();
  qDBusRegisterMetaType<QList<PortalShortcutEntry>>();
  bus_.connect(service, path, interface, "ShortcutsChanged", this,
      SLOT(changed(QDBusObjectPath,QList<PortalShortcutEntry>)));
  bus_.connect(service, path, interface, "Activated", this,
      SLOT(activated(QDBusObjectPath,QString,qulonglong,QVariantMap)));
  QTimer::singleShot(0, this, [this] {
    const auto session_token = token();
    session_ = handle(bus_, "session", session_token);
    request("CreateSession", {}, {{"session_handle_token", session_token}});
  });
}
PortalShortcut::~PortalShortcut() {
  close(bus_, request_, request_interface);
  disconnect_request();
  close(bus_, session_, session_interface);
}
void PortalShortcut::disconnect_request() {
  if (!request_.isEmpty()) bus_.disconnect(service, request_, request_interface, "Response",
      this, SLOT(response(uint,QVariantMap)));
  request_.clear();
}
void PortalShortcut::request(const QString& method, QVariantList args, QVariantMap options) {
  const auto request_token = token();
  request_ = handle(bus_, "request", request_token);
  bus_.connect(service, request_, request_interface, "Response", this, SLOT(response(uint,QVariantMap)));
  options.insert("handle_token", request_token);
  args.append(options);
  auto message = QDBusMessage::createMethodCall(service, path, interface, method);
  message.setArguments(args);
  const auto expected_path = request_;
  auto* watcher = new QDBusPendingCallWatcher(bus_.asyncCall(message));
  connect(watcher, &QDBusPendingCallWatcher::finished, watcher,
      [guard = QPointer<PortalShortcut>(this), bus = bus_, session = session_,
       expected_path](QDBusPendingCallWatcher* pending) mutable {
    const QDBusPendingReply<QDBusObjectPath> reply = *pending;
    pending->deleteLater();
    if (!guard) {
      if (!reply.isError()) close(bus, reply.value().path(), request_interface);
      close(bus, session, session_interface);
    } else if (reply.isError()) {
      const auto type = reply.error().type();
      const bool missing = type == QDBusError::ServiceUnknown || type == QDBusError::UnknownInterface ||
          type == QDBusError::UnknownMethod || type == QDBusError::UnknownObject;
      guard->fail("Global stop shortcut unavailable: " + reply.error().message(), missing);
    } else if (guard->request_ == expected_path && reply.value().path() != expected_path) {
      guard->disconnect_request();
      guard->request_ = reply.value().path();
      bus.connect(service, guard->request_, request_interface, "Response", guard, SLOT(response(uint,QVariantMap)));
    }
  });
}
void PortalShortcut::response(uint code, const QVariantMap& results) {
  disconnect_request();
  if (code) {
    fail(code == 1 ? "Global stop shortcut declined." : "Global stop shortcut binding failed.", code == 1);
    return;
  }
  if (!binding_) {
    const auto session = results.value("session_handle").toString();
    if (!session.startsWith(path + "/session/")) {
      fail("Invalid global shortcut session.");
      return;
    }
    session_ = session;
    bus_.connect(service, session_, session_interface, "Closed", this, SLOT(closed(QVariantMap)));
    binding_ = true;
    const QList<PortalShortcutEntry> shortcuts{{"stop-recording", {
        {"description", "Stop Vecto screen recording"}, {"preferred_trigger", "CTRL+SHIFT+F12"}}}};
    request("BindShortcuts", {QVariant::fromValue(QDBusObjectPath(session_)),
        QVariant::fromValue(shortcuts), QString{}}, {});
    return;
  }
  const auto shortcuts = qvariant_cast<QDBusArgument>(results.value("shortcuts"));
  shortcuts.beginArray();
  while (!shortcuts.atEnd()) {
    QString id;
    QVariantMap properties;
    shortcuts.beginStructure();
    shortcuts >> id >> properties;
    shortcuts.endStructure();
    if (id == "stop-recording") trigger_ = properties.value("trigger_description").toString();
  }
  shortcuts.endArray();
  bound_ = !trigger_.isEmpty();
  pending_ = false;
  if (bound_) status_("Stop from any application: " + trigger_);
  else fail("The desktop did not bind the stop shortcut.");
}
void PortalShortcut::activated(const QDBusObjectPath& session, const QString& id, qulonglong,
                                const QVariantMap&) {
  if (bound_ && session.path() == session_ && id == "stop-recording") activated_();
}
void PortalShortcut::changed(const QDBusObjectPath& session, const QList<PortalShortcutEntry>& entries) {
  if (session.path() != session_) return;
  for (const auto& entry : entries) {
    if (entry.id != "stop-recording") continue;
    trigger_ = entry.properties.value("trigger_description").toString();
    bound_ = !trigger_.isEmpty();
    if (bound_) status_("Stop from any application: " + trigger_);
    else fail("The desktop removed the stop shortcut binding.", true);
  }
}
void PortalShortcut::closed(const QVariantMap&) { fail("Global stop shortcut permission was revoked.", true); }
void PortalShortcut::fail(const QString& reason, bool fallback) {
  pending_ = false;
  bound_ = false;
  fallback_ = fallback;
  close(bus_, request_, request_interface);
  disconnect_request();
  status_(reason + (fallback ? " Stop using the tray icon or File > Screen Recording > Record Screen." :
      " Recording is disabled; reopen the recorder after resolving the portal error."));
}
}
