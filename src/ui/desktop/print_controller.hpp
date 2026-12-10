#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QObject>
#include <QtGui/QImage>
#include <memory>

class QWidget;
namespace vecto::core { struct EditorServices; }
namespace vecto_desktop {
struct PrintPreview final {
  QString job;
  int page{};
  int pages{};
  QJsonObject media;
  QImage image;
};
// One window-owned service, shared by the dialog and automation. Dismissal does
// not abandon output. All methods run on the editor thread; workers own captures.
class PrintController final : public QObject {
 public:
  PrintController(vecto::core::EditorServices&, QWidget& owner);
  ~PrintController() override;
  QJsonObject request(const QString& operation, const QJsonObject& parameters = {});
  QImage preview() const;
  // Immutable worker publication, available before PDF preflight finishes.
  std::shared_ptr<const PrintPreview> preview_frame() const;
  void supersede_preparation();
  // Unsubmitted window state survives dismissal, scoped to this document session.
  QJsonObject window_draft() const;
  void set_window_draft(QJsonObject settings);
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
PrintController& print_controller(vecto::core::EditorServices&, QWidget& owner);
void show_print_window(vecto::core::EditorServices&, QWidget& owner);
}  // namespace vecto_desktop
