#pragma once
#include <QtCore/QObject>
#include <QtCore/QJsonObject>
#include <QtCore/QPointer>
#include <QtCore/QMargins>
class QWidget;
#include <QtDBus/QDBusConnection>
#include <QtDBus/QDBusContext>

namespace vecto::ui::windows {
// All changes follow an authorized PipeWire node identity. A duplicate application
// identity is refused: KDE 6.3 does not expose a window UUID through ScreenCast.
class KWinRecordingWindow final : public QObject, protected QDBusContext {
  Q_OBJECT
  Q_CLASSINFO("D-Bus Interface", "org.vecto.RecordingWindow")
 public:
  explicit KWinRecordingWindow(QWidget* owner = nullptr);
  ~KWinRecordingWindow() override;
  static bool available();
  void configure(const QString& stream_name, int width, int height, bool hide_title_bar);
  void restore();
  QString target() const { return target_; }
 public slots:
  Q_SCRIPTABLE void Report(const QString& json);
 private:
  QJsonObject run(const QString& body);
  void save_journal();
  QDBusConnection bus_;
  QString callback_path_, journal_path_, target_;
  QJsonObject journal_, response_;
  bool received_{};
  QPointer<QWidget> owner_, own_header_;
  QMargins own_margins_;
  bool own_pinned_{};
};
}
