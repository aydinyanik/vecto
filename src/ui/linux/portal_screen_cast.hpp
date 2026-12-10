#pragma once
#include <QtCore/QObject>
#include <QtCore/QVariantMap>
#include <QtDBus/QDBusConnection>
#include <functional>
#include <cstdint>
#include <string>
#include "../../application/recording_pipewire.hpp"

namespace vecto::ui::windows {
// UI-thread permission/session adapter. The caller owns the duplicated descriptor
// delivered to Ready; destroying this object closes pending permission and sharing.
class PortalScreenCast final : public QObject {
  Q_OBJECT
 public:
  using Ready = std::function<void(int, std::uint32_t, std::string, application::PortalCaptureOptions)>;
  PortalScreenCast(bool cursor, Ready ready, std::function<void(QString)> failed,
                   std::function<void()> closed, unsigned source_type = 3);
  ~PortalScreenCast() override;

 private slots:
  void response(uint code, const QVariantMap& results);
  void session_closed(const QVariantMap&);

 private:
  void begin();
  void request(const QString& method, const QVariantList& args, QVariantMap options);
  void disconnect_request();
  void fail(QString message);
  QDBusConnection bus_;
  Ready ready_;
  std::function<void(QString)> failed_;
  std::function<void()> closed_;
  QString request_path_, session_path_;
  bool cursor_{};
  unsigned source_type_{};
  enum class Stage { create, select, start, streaming, finished } stage_{Stage::create};
};
}
