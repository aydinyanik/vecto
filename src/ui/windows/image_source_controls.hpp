#pragma once
// Image tab rows for an image driven by a Data Source (docs/features/data-sources.md 6.4): the
// link button, the file shown now, and Image Fit. Hidden for media without a still picture.
#include "vecto/core/editor_services.hpp"
#include "vecto/core/document_value_types.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <vector>

class QComboBox;
class QLabel;
class QPushButton;

namespace vecto::ui::windows {

class AnimationKeyButton;

class ImageSourceControls final : public QWidget {
 public:
  ImageSourceControls(core::EditorServices& editor, std::function<void()> changed, std::function<void(QString)> failed,
                      QWidget* parent = nullptr);
  void refresh();

 private:
  // The selected images Image Source can drive.
  [[nodiscard]] std::vector<core::Uuid> targets() const;
  [[nodiscard]] QString shown_file(const core::Uuid& image) const;

  core::EditorServices& editor_;
  std::function<void()> changed_;
  QPushButton* link_{};
  QLabel* shown_{};
  QWidget* fit_row_{};  // Image Fit applies to files from a Data Source, so only linked images show it.
  QComboBox* fit_{};
  AnimationKeyButton* fit_key_{};
};

}  // namespace vecto::ui::windows
