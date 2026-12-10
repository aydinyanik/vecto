#pragma once
#include <memory>
class QDir;
namespace vecto_desktop {
class VectoWindow;
class AutomationPerformanceSmoke final {
 public:
  AutomationPerformanceSmoke();
  ~AutomationPerformanceSmoke();
  bool tick(VectoWindow&, const QDir&);
 private:
  struct Impl;
  std::shared_ptr<Impl> impl_;
};
}  // namespace vecto_desktop
