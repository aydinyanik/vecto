#pragma once
#include "product_dialog.hpp"
namespace vecto::ui::windows {
// Result 1 selects STORE ZIP, 2 selects a new extracted folder, 0 cancels.
class ProjectStorageDialog final : public ProductDialog {
 public:
  explicit ProjectStorageDialog(QWidget* parent);
};
}
