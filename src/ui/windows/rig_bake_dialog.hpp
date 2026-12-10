#pragma once
#include "ui_theme.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/rig_bake.hpp"
#include <QtCore/QTimer>
#include <QtGui/QCloseEvent>
#include <QtWidgets/QDialog>
#include <QtWidgets/QLabel>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <atomic>
#include <mutex>
#include <thread>

namespace vecto::ui::windows {
// Bake Transforms samples the solved chains, Bake Deformation to Paths fits the
// bound paths; both prepare on a cancellable worker and apply as one undo step.
enum class RigBakeKind { transforms, paths };
class RigBakeDialog final : public QDialog {
 public:
  RigBakeDialog(core::EditorServices& editor, RigBakeKind kind, std::function<void()> changed, QWidget* parent = nullptr);
  void reject() override;
 protected:
  void closeEvent(QCloseEvent* event) override;
 private:
  ui::ScrubbableDoubleSpinBox* range_field(const char* id, const char* label, int value, QVBoxLayout* layout);
  core::RigBakeOptions options() const;
  void preview();
  void run();
  void poll();
  core::EditorServices& editor_; RigBakeKind kind_; std::function<void()> changed_; std::vector<core::Uuid> selection_, roots_;
  ui::ScrubbableDoubleSpinBox *first_{}, *last_{};
  QLabel *summary_{}, *status_{};
  QProgressBar* progress_{}; QPushButton *run_{}, *cancel_{}; QTimer* timer_{};
  bool running_{}, close_when_done_{};
  std::atomic<bool> completed_{}; std::atomic<int> percent_{};
  std::mutex mutex_; std::optional<core::RigBakeResult> pending_, prepared_;
  std::jthread worker_;  // Joins before worker-accessed members are destroyed.
};
void show_rig_bake(core::EditorServices& editor, RigBakeKind kind, std::function<void()> changed, QWidget* parent);
}  // namespace vecto::ui::windows
