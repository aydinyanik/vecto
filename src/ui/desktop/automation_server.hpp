#pragma once
#include <QtCore/QObject>
#include <memory>

namespace vecto_desktop {
class DesktopShell;
class DocumentFiles;
// One endpoint per live desktop; its editor-thread dispatcher never enters a nested event loop.
class AutomationServer final : public QObject {
 public:
  AutomationServer(DesktopShell&, DocumentFiles&);
  ~AutomationServer() override;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace vecto_desktop
