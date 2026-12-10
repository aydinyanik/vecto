#include "portal_color_picker.hpp"
#include "desktop_snapshot.hpp"

#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtCore/QUuid>
#include <QtDBus/QDBusArgument>
#include <QtDBus/QDBusMessage>
#include <QtDBus/QDBusObjectPath>
#include <QtDBus/QDBusPendingCallWatcher>
#include <QtDBus/QDBusPendingReply>
#include <QtGui/QGuiApplication>

#include <cmath>
#include <utility>

namespace vecto::ui::windows {
namespace {

const auto service = QStringLiteral("org.freedesktop.portal.Desktop");
const auto request_interface = QStringLiteral("org.freedesktop.portal.Request");

void close_request(const QDBusConnection& connection, const QString& path) {
  connection.send(QDBusMessage::createMethodCall(service, path, request_interface, QStringLiteral("Close")));
}

}  // namespace

PortalColorPicker::PortalColorPicker(Completed completed)
    : connection_(QDBusConnection::sessionBus()), completed_(std::move(completed)) {
  // Even an unavailable session bus completes after the owner installs its session.
  QTimer::singleShot(0, this, &PortalColorPicker::start);
}

PortalColorPicker::~PortalColorPicker() {
  if (!request_path_.isEmpty()) close_request(connection_, request_path_);
  disconnect_request();
}

bool PortalColorPicker::required() {
  const auto platform = QGuiApplication::platformName();
  return (platform.startsWith(QStringLiteral("wayland")) || platform == QStringLiteral("xcb")) &&
      !DesktopSnapshot::root_readable();
}

bool PortalColorPicker::subscribe(const QString& path) {
  request_path_ = path;
  return connection_.connect(service, path, request_interface, QStringLiteral("Response"),
                             this, SLOT(response(uint,QVariantMap)));
}

void PortalColorPicker::disconnect_request() {
  if (request_path_.isEmpty()) return;
  connection_.disconnect(service, request_path_, request_interface, QStringLiteral("Response"),
                         this, SLOT(response(uint,QVariantMap)));
  request_path_.clear();
}

void PortalColorPicker::start() {
  if (!connection_.isConnected()) { complete(std::nullopt); return; }
  const auto token = QStringLiteral("vecto_") + QUuid::createUuid().toString(QUuid::Id128);
  auto sender = connection_.baseService().mid(1);
  sender.replace(QLatin1Char('.'), QLatin1Char('_'));
  // Subscribe before PickColor: a fast response can precede its method reply.
  if (!subscribe(QStringLiteral("/org/freedesktop/portal/desktop/request/") + sender +
                 QLatin1Char('/') + token)) {
    complete(std::nullopt); return;
  }
  auto message = QDBusMessage::createMethodCall(service, QStringLiteral("/org/freedesktop/portal/desktop"),
      QStringLiteral("org.freedesktop.portal.Screenshot"), QStringLiteral("PickColor"));
  message << QString{} << QVariantMap{{QStringLiteral("handle_token"), token}};
  // The watcher outlives a canceled owner so it can close a request whose method
  // reply arrives after cancellation (including an alternate returned handle).
  auto* watcher = new QDBusPendingCallWatcher(connection_.asyncCall(message));
  QObject::connect(watcher, &QDBusPendingCallWatcher::finished, watcher,
      [guard = QPointer<PortalColorPicker>(this), connection = connection_](QDBusPendingCallWatcher* pending) {
    const QDBusPendingReply<QDBusObjectPath> reply = *pending;
    pending->deleteLater();
    if (!guard) {
      if (!reply.isError()) close_request(connection, reply.value().path());
      return;
    }
    if (guard->request_path_.isEmpty()) return;  // Response already completed this request.
    if (reply.isError()) { guard->complete(std::nullopt); return; }
    if (reply.value().path() != guard->request_path_) {
      guard->disconnect_request();
      if (!guard->subscribe(reply.value().path())) {
        close_request(connection, reply.value().path());
        guard->complete(std::nullopt);
      }
    }
  });
}

void PortalColorPicker::response(uint status, const QVariantMap& results) {
  if (status != 0) { complete(std::nullopt); return; }
  const auto value = results.value(QStringLiteral("color"));
  if (!value.canConvert<QDBusArgument>()) { complete(std::nullopt); return; }
  const auto argument = qvariant_cast<QDBusArgument>(value);
  if (argument.currentSignature() != QStringLiteral("(ddd)")) { complete(std::nullopt); return; }
  double red{}, green{}, blue{};
  argument.beginStructure();
  argument >> red >> green >> blue;
  argument.endStructure();
  const auto valid = [](double channel) { return std::isfinite(channel) && channel >= 0.0 && channel <= 1.0; };
  if (!valid(red) || !valid(green) || !valid(blue)) { complete(std::nullopt); return; }
  complete(core::Color{red, green, blue, 1.0, core::ColorSpace::srgb});
}

void PortalColorPicker::complete(std::optional<core::Color> color) {
  disconnect_request();
  auto completed = std::move(completed_);
  if (completed) completed(std::move(color));  // The callback may destroy this request.
}

}  // namespace vecto::ui::windows
