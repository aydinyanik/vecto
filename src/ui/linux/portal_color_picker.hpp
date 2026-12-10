#pragma once

#include "vecto/core/color.hpp"
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QVariantMap>
#include <QtDBus/QDBusConnection>

#include <functional>
#include <optional>

namespace vecto::ui::windows {

// One asynchronous PickColor request. Destruction cancels the portal request;
// cancellation, service errors and rejected requests complete without a color.
class PortalColorPicker final : public QObject {
  Q_OBJECT

 public:
  using Completed = std::function<void(std::optional<core::Color>)>;
  explicit PortalColorPicker(Completed completed);
  ~PortalColorPicker() override;
  static bool required();

 private slots:
  void response(uint status, const QVariantMap& results);

 private:
  void start();
  bool subscribe(const QString& path);
  void disconnect_request();
  void complete(std::optional<core::Color> color);

  QDBusConnection connection_;
  QString request_path_;
  Completed completed_;
};

}  // namespace vecto::ui::windows
