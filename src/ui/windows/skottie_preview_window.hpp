#pragma once
#include "vecto/application/lottie_export.hpp"
#include "../../renderer/skia_scene_draw.hpp"
#include <QtWidgets/QDialog>

namespace vecto::ui::windows {
class SkottiePreviewWindow final : public QDialog {
 public:
  SkottiePreviewWindow(core::EditorServices&,QWidget* parent,renderer::TransparencyBackground);
  ~SkottiePreviewWindow() override;
  // fps is the output composition rate; 0 keeps the artboard's playback FPS.
  void request(core::Uuid root,application::LottieQuality quality=application::LottieQuality::high,double fps=0);
 protected:
  void reject() override;
  void closeEvent(QCloseEvent*) override;
  void showEvent(QShowEvent*) override;
 private:
  struct State;
  std::unique_ptr<State> state_;
  void poll();
  void start();
  void display();
  void describe();
  void cancel();
  void release();
  void seek(double frame);
};
}
