#pragma once
// PASS-002: Frame Rate, Missing Frames and Single Frame of the selected image sequences. The Image
// tab shows them for sequence images, a Render Passes group's Object tab for all of its images.
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"

#include <QtCore/QString>
#include <QtWidgets/QWidget>

#include <functional>
#include <string>
#include <vector>

class QComboBox;
class QLabel;
class QPushButton;

namespace vecto::ui { class ScrubbableDoubleSpinBox; }

namespace vecto::ui::windows {

// The sequence images of `selection`, looking through groups.
[[nodiscard]] std::vector<core::ImageIntent> selected_sequence_images(const core::Document& document,
                                                                      const std::vector<core::Uuid>& selection);
// The frames an image sequence holds and lacks, as its inspector states them.
[[nodiscard]] QString image_sequence_status(const core::ImageIntent& image);

class ImageSequenceControls final : public QWidget {
 public:
  struct Actions final {
    std::function<std::vector<core::ImageIntent>()> images;
    // Prepares the edited images and commits them as one step.
    std::function<void(std::vector<core::ImageIntent>, std::string label)> edit;
    std::function<void()> update;
    std::function<void()> single_frame;
    std::function<bool()> busy;
  };
  explicit ImageSequenceControls(Actions actions, QWidget* parent = nullptr);
  void refresh();

 private:
  void commit_rate();

  Actions actions_;
  ScrubbableDoubleSpinBox* rate_{};
  QComboBox* missing_{};
  QLabel* status_{};
  QPushButton* update_{};
  QPushButton* single_{};
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
