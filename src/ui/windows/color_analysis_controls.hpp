#pragma once
#include "histogram_controls.hpp"
#include <QtCore/QTimer>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QPushButton>

namespace vecto::ui::windows {
class ColorScopeView;
// Shared input-stage analysis UI: distributions, broadcast scopes and an explicit
// area picker. The service owns admission and stale-generation rejection.
class ColorAnalysisControls final : public QWidget {
 public:
  ColorAnalysisControls(HistogramControls::SourceClock,std::function<void()> repaint,
      std::function<void(HistogramPresentation)> histogram,
      std::function<void(std::array<double,3>,double,bool)> sampled,QWidget* parent);
  ~ColorAnalysisControls() override;
  void setOwners(std::vector<HistogramOwner>);
  void setComponent(unsigned component,double rotation=0);
 protected:
  void showEvent(QShowEvent*) override;
  void hideEvent(QHideEvent*) override;
  bool eventFilter(QObject*,QEvent*) override;
 private:
  void release();void sync();void arm(bool);void publish();
  HistogramControls::SourceClock clock_;std::function<void()> repaint_;
  std::function<void(HistogramPresentation)> histogram_;
  std::function<void(std::array<double,3>,double,bool)> sampled_;
  std::vector<HistogramOwner> owners_;QComboBox *owner_{},*area_{},*mode_{};
  QPushButton* pick_{};QLabel* status_{};ColorScopeView* scopes_{};
  QTimer timer_;std::uint64_t subscription_{};
  std::optional<application::HistogramRequest> request_;
  std::optional<application::HistogramRequest::Pick> pick_position_;
  HistogramPresentation view_;bool armed_{},insert_{},swallow_release_{};
};
} // namespace vecto::ui::windows
