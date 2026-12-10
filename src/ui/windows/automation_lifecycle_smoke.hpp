#pragma once

class QString;

namespace vecto_desktop {
class VectoWindow;

// Harness-only desktop lifecycle bridge for tests/automation_lifecycle_test.py.
class AutomationLifecycleSmoke final {
 public:
  static void start(VectoWindow& window, const QString& directory);
};
}  // namespace vecto_desktop
