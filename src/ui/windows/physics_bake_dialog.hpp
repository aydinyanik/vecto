#pragma once
#include "mixed_value_widgets.hpp"
#include "ui_theme.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/physics_bake.hpp"
#include <QtCore/QTimer>
#include <QtGui/QCloseEvent>
#include <QtWidgets/QDialog>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <atomic>
#include <mutex>
#include <thread>

namespace vecto::ui::windows {
class PhysicsBakeDialog final : public QDialog {
 public:
  PhysicsBakeDialog(core::EditorServices& editor, std::function<void()> changed, QWidget* parent=nullptr);
  void reject() override;
 protected:
  void closeEvent(QCloseEvent* event) override;
 private:
  ui::ScrubbableDoubleSpinBox* range_field(const char* id,const char* label,int value,QVBoxLayout* layout);
  core::PhysicsBakeOptions options() const;
  void preview();
  void run();
  void poll();
  core::EditorServices& editor_; std::function<void()> changed_; std::vector<core::Uuid> selection_;
  ui::ScrubbableDoubleSpinBox *first_{},*last_{};
  MixedStateCheckBox* replace_{}; QPlainTextEdit* summary_{}; QLabel* status_{};
  QProgressBar* progress_{}; QPushButton *run_{},*cancel_{}; QTimer* timer_{};
  bool running_{},close_when_done_{};
  std::atomic<bool> completed_{}; std::atomic<int> percent_{};
  std::mutex mutex_; std::optional<core::PhysicsBakeResult> pending_,prepared_;
  std::jthread worker_; // Joins before worker-accessed members are destroyed.
};
void show_physics_bake(core::EditorServices& editor,std::function<void()> changed,QWidget* parent);
} // namespace vecto::ui::windows
