#pragma once
#include "histogram_view.hpp"
#include "menu_button.hpp"
#include "ui_theme.hpp"
#include <QActionGroup>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>
#include <functional>
#include <optional>

namespace vecto::ui::windows {
struct HistogramOwner {
  application::HistogramSource source;
  QString label;
  application::HistogramDomain domain{application::HistogramDomain::encoded_srgb};
  friend bool operator==(const HistogramOwner&, const HistogramOwner&) = default;
};
class HistogramControls final : public QWidget {
 public:
  using SourceClock = std::function<std::pair<double, std::uint64_t>()>;
  HistogramControls(SourceClock clock, std::function<void()> repaint_scene,
                    std::function<void(HistogramPresentation)> changed, QWidget* parent,
                    const QString& name = QStringLiteral("EffectHistogram"));
  ~HistogramControls() override;
  void setOwners(std::vector<HistogramOwner> owners);
  void setSelectedChannel(unsigned channel);
 protected:
  void showEvent(QShowEvent* event) override;
  void hideEvent(QHideEvent* event) override;
 private:
  int selectedIndex() const;
  void release();
  void sync();
  void publish();
  // The 100 ms poll republishes only when the presentation actually changed.
  void publish_changed();
  SourceClock clock_;
  std::function<void()> repaint_scene_;
  std::function<void(HistogramPresentation)> changed_;
  QComboBox* owner_{};
  QLabel* status_{};
  QTimer timer_;
  std::optional<HistogramPresentation> published_;
  std::vector<HistogramOwner> owners_;
  std::optional<application::HistogramRequest> request_;
  HistogramPresentation view_;
  std::uint64_t subscription_{};
  bool off_{};
};
} // namespace vecto::ui::windows
