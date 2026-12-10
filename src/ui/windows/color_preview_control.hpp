#pragma once
#include "../numeric_field_factory.hpp"
#include "ui_theme.hpp"
#include "../../renderer/hdr_display_mapping.hpp"
#include <QtWidgets/QComboBox>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <functional>
#include <optional>

namespace vecto::ui::windows {
// Per-window viewing state. No document command or history transaction is opened.
struct HdrPreviewBinding {
  renderer::HdrPreference initial{renderer::HdrPreference::automatic};
  std::function<void(renderer::HdrPreference)> set;
  std::function<renderer::HdrOutputStatus()> status;
  // The current monitor's peak override in cd/m²; none returns to detection.
  std::function<bool(std::optional<double>)> set_peak;
};

class ColorPreviewControl final : public QWidget {
 public:
  ColorPreviewControl(double initial, std::function<void(double)> preview,
                       HdrPreviewBinding hdr, QWidget* parent = nullptr);
 protected:
  void showEvent(QShowEvent* event) override;
 private:
  void refresh_status();
  void sync_peak();
  void set_peak(std::optional<double> nits);
  double accepted_{};
  std::optional<double> accepted_peak_;
  std::function<void(double)> preview_;
  HdrPreviewBinding hdr_;
  QLabel* view_{};
  QComboBox* output_{};
  ScrubbableDoubleSpinBox* exposure_{};
  ScrubbableDoubleSpinBox* peak_{};
  QPushButton* reset_peak_{};
};
}  // namespace vecto::ui::windows
