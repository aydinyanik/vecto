#pragma once

#include "product_dialog.hpp"

namespace vecto::ui::windows {

// Presentation only: callers own saving, document changes and file replacement.
class FileConfirmationDialog final : public ProductDialog {
 public:
  enum class Action { Close, CloseProject, New, Open, Replace };
  enum Choice { Cancel = QDialog::Rejected, Confirm = QDialog::Accepted, Discard = 2 };

  explicit FileConfirmationDialog(Action action, QWidget* parent = nullptr,
                                  const QString& file_name = {});
};

}  // namespace vecto::ui::windows
