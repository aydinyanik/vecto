#include "portal_screen_cast.hpp"
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtCore/QUuid>
#include <QtDBus/QDBusArgument>
#include <QtDBus/QDBusInterface>
#include <QtDBus/QDBusMessage>
#include <QtDBus/QDBusObjectPath>
#include <QtDBus/QDBusPendingCallWatcher>
#include <QtDBus/QDBusPendingReply>
#include <QtDBus/QDBusUnixFileDescriptor>
#include <unistd.h>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>

namespace vecto::ui::windows {
namespace {
const auto service = QStringLiteral("org.freedesktop.portal.Desktop");
const auto path = QStringLiteral("/org/freedesktop/portal/desktop");
const auto interface = QStringLiteral("org.freedesktop.portal.ScreenCast");
const auto request_interface = QStringLiteral("org.freedesktop.portal.Request");
const auto session_interface = QStringLiteral("org.freedesktop.portal.Session");

QString token() {
  return QStringLiteral("vecto_") + QUuid::createUuid().toString(QUuid::Id128);
}

void close_handle(const QDBusConnection& bus, const QString& handle, const QString& type) {
  if (!handle.isEmpty()) bus.send(QDBusMessage::createMethodCall(service, handle, type, QStringLiteral("Close")));
}
}

PortalScreenCast::PortalScreenCast(bool cursor, Ready ready, std::function<void(QString)> failed,
                                 std::function<void()> closed, unsigned source_type)
    : bus_(QDBusConnection::sessionBus()), ready_(std::move(ready)), failed_(std::move(failed)),
      closed_(std::move(closed)), cursor_(cursor), source_type_(source_type) {
  QTimer::singleShot(0, this, &PortalScreenCast::begin);
  QTimer::singleShot(120000, this, [this] {
    if (stage_ != Stage::streaming && stage_ != Stage::finished)
      fail(QStringLiteral("Screen sharing permission timed out. Try Record again."));
  });
}

PortalScreenCast::~PortalScreenCast() {
  close_handle(bus_, request_path_, request_interface);
  disconnect_request();
  close_handle(bus_, session_path_, session_interface);
}

void PortalScreenCast::begin() {
  if (!bus_.isConnected()) {
    fail(QStringLiteral("The desktop portal requires a session D-Bus connection."));
    return;
  }
  auto sender = bus_.baseService().mid(1);
  sender.replace(QLatin1Char('.'), QLatin1Char('_'));
  const auto session_token = token();
  // Remember the predicted session before CreateSession, so cancellation also
  // closes a session whose method reply has not reached us yet.
  session_path_ = path + QStringLiteral("/session/") + sender + QLatin1Char('/') + session_token;
  request(QStringLiteral("CreateSession"), {}, {{QStringLiteral("session_handle_token"), session_token}});
}

void PortalScreenCast::disconnect_request() {
  if (request_path_.isEmpty()) return;
  bus_.disconnect(service, request_path_, request_interface, QStringLiteral("Response"),
                  this, SLOT(response(uint,QVariantMap)));
  request_path_.clear();
}

void PortalScreenCast::request(const QString& method, const QVariantList& args, QVariantMap options) {
  const auto request_token = token();
  auto sender = bus_.baseService().mid(1);
  sender.replace(QLatin1Char('.'), QLatin1Char('_'));
  request_path_ = path + QStringLiteral("/request/") + sender + QLatin1Char('/') + request_token;
  if (!bus_.connect(service, request_path_, request_interface, QStringLiteral("Response"),
                    this, SLOT(response(uint,QVariantMap)))) {
    fail(QStringLiteral("Cannot receive desktop portal permission responses."));
    return;
  }
  options.insert(QStringLiteral("handle_token"), request_token);
  auto message = QDBusMessage::createMethodCall(service, path, interface, method);
  auto arguments = args;
  arguments.append(options);
  message.setArguments(arguments);
  const auto expected_path = request_path_;
  auto* watcher = new QDBusPendingCallWatcher(bus_.asyncCall(message));
  QObject::connect(watcher, &QDBusPendingCallWatcher::finished, watcher,
      [guard = QPointer<PortalScreenCast>(this), bus = bus_, expected_path,
       session = session_path_](QDBusPendingCallWatcher* pending) mutable {
    const QDBusPendingReply<QDBusObjectPath> reply = *pending;
    pending->deleteLater();
    if (!guard || guard->stage_ == Stage::finished) {
      if (!reply.isError()) close_handle(bus, reply.value().path(), request_interface);
      close_handle(bus, session, session_interface);
      return;
    }
    if (reply.isError()) {
      guard->fail(QStringLiteral("Desktop screen sharing is unavailable: ") + reply.error().message());
    } else if (guard->request_path_ == expected_path && reply.value().path() != expected_path) {
      guard->disconnect_request();
      guard->request_path_ = reply.value().path();
      if (!bus.connect(service, guard->request_path_, request_interface, QStringLiteral("Response"),
                       guard, SLOT(response(uint,QVariantMap))))
        guard->fail(QStringLiteral("Cannot receive the screen sharing response."));
    }
  });
}

void PortalScreenCast::response(uint code, const QVariantMap& results) {
  disconnect_request();
  if (code != 0) {
    fail(code == 1 ? QStringLiteral("Screen sharing cancelled.") : QStringLiteral("The desktop refused screen sharing."));
    return;
  }
  if (stage_ == Stage::create) {
    const auto handle = results.value(QStringLiteral("session_handle")).toString();
    if (!handle.startsWith(path + QStringLiteral("/session/"))) {
      fail(QStringLiteral("The desktop returned an invalid screen sharing session."));
      return;
    }
    session_path_ = handle;
    bus_.connect(service, session_path_, session_interface, QStringLiteral("Closed"), this, SLOT(session_closed(QVariantMap)));
    QDBusInterface portal(service, path, interface, bus_);
    const auto sources = portal.property("AvailableSourceTypes").toUInt() & source_type_;
    const auto modes = portal.property("AvailableCursorModes").toUInt();
    const uint cursor_mode = cursor_ ? 2u : 4u;
    if (!sources || !(modes & cursor_mode)) {
      fail(QStringLiteral("The desktop does not support the requested source or cursor mode. Change Include system cursor and try again."));
      return;
    }
    stage_ = Stage::select;
    request(QStringLiteral("SelectSources"), {QVariant::fromValue(QDBusObjectPath(session_path_))},
        {{QStringLiteral("types"), sources}, {QStringLiteral("multiple"), false},
         {QStringLiteral("cursor_mode"), cursor_mode}});
  } else if (stage_ == Stage::select) {
    stage_ = Stage::start;
    request(QStringLiteral("Start"), {QVariant::fromValue(QDBusObjectPath(session_path_)), QString{}}, {});
  } else if (stage_ == Stage::start) {
    const auto streams = qvariant_cast<QDBusArgument>(results.value(QStringLiteral("streams")));
    uint node{};
    QVariantMap properties;
    streams.beginArray();
    if (streams.atEnd()) {
      streams.endArray();
      fail(QStringLiteral("The desktop returned no recording stream."));
      return;
    }
    streams.beginStructure();
    streams >> node >> properties;
    streams.endStructure();
    const bool extra = !streams.atEnd();
    streams.endArray();
    if (!node || extra) {
      fail(QStringLiteral("Select exactly one window or display for recording."));
      return;
    }
    auto message = QDBusMessage::createMethodCall(service, path, interface, QStringLiteral("OpenPipeWireRemote"));
    message << QVariant::fromValue(QDBusObjectPath(session_path_)) << QVariantMap{};
    auto* watcher = new QDBusPendingCallWatcher(bus_.asyncCall(message), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
        [this, node, properties, serial = properties.value(QStringLiteral("pipewire-serial")).toString()](QDBusPendingCallWatcher* pending) {
      const QDBusPendingReply<QDBusUnixFileDescriptor> reply = *pending;
      pending->deleteLater();
      if (stage_ == Stage::finished) return;
      const int fd = reply.isError() ? -1 : dup(reply.value().fileDescriptor());
      if (fd < 0) {
        fail(QStringLiteral("Cannot open the portal's PipeWire connection."));
        return;
      }
      stage_ = Stage::streaming;
      application::PortalCaptureOptions options;
      options.metadata_cursor = !cursor_;
      options.source_type = properties.value("source_type").toUInt();
      const auto pair = [](const QVariant& value) {
        int a{}, b{};
        const auto argument = qvariant_cast<QDBusArgument>(value);
        argument.beginStructure();
        argument >> a >> b;
        argument.endStructure();
        return std::pair{a, b};
      };
      if (properties.contains("size")) {
        const auto size = pair(properties.value("size"));
        if (properties.contains("position")) {
          const auto position = pair(properties.value("position"));
          options.logical_source = {position.first, position.second, size.first, size.second};
        } else if (options.source_type == 1 && QGuiApplication::screens().size() == 1) {
          // KDE 6.3 omits position. A single matching monitor has one possible origin.
          const auto geometry = QGuiApplication::screens().front()->geometry();
          if (geometry.width() == size.first && geometry.height() == size.second)
            options.logical_source = {geometry.x(), geometry.y(), size.first, size.second};
        }
      }
      ready_(fd, node, serial.toStdString(), options);
    });
  }
}

void PortalScreenCast::fail(QString message) {
  if (stage_ == Stage::finished) return;
  stage_ = Stage::finished;
  close_handle(bus_, request_path_, request_interface);
  disconnect_request();
  close_handle(bus_, session_path_, session_interface);
  failed_(std::move(message));
}

void PortalScreenCast::session_closed(const QVariantMap&) {
  if (stage_ == Stage::finished) return;
  const bool recording = stage_ == Stage::streaming;
  stage_ = Stage::finished;
  session_path_.clear();
  if (recording) closed_();
  else failed_(QStringLiteral("Screen sharing ended before recording started."));
}
}
