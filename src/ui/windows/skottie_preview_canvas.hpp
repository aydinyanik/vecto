#pragma once
#include "native_canvas_geometry.hpp"
#include "../../renderer/native_composition_presenter.hpp"
#include "present_retry.hpp"
#include "transparency_background_menu.hpp"
#include <QtWidgets/QWidget>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QPaintEngine>
#include <QtGui/QResizeEvent>
#include <QtGui/QWindow>

namespace vecto::ui::windows {
class SkottiePreviewCanvas final : public QWidget {
 public:
  explicit SkottiePreviewCanvas(QWidget* parent):QWidget(parent) {
    native_geometry_ = NativeCanvasGeometry::install(*this, presenter_);
    setObjectName("SkottieCanvas");setAttribute(Qt::WA_NativeWindow);setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);setFocusPolicy(Qt::StrongFocus);setMinimumSize(240,160);
    setAccessibleName(QStringLiteral("Skottie animation preview"));
  }
  ~SkottiePreviewCanvas() override {clear();}
  renderer::TransparencyBackground background{renderer::TransparencyBackground::checkerboard_dark};
  std::function<void()> background_changed;
  std::function<void(QString)> failed;
  void set_frame(std::shared_ptr<const renderer::CanvasPreview> frame) {
    overlay_.preview=std::move(frame);++scene_.generation;scene_.full_redraw=true;update();
  }
  void clear() {
    overlay_.preview.reset();(void)presenter_.shutdown();presented_extent_={};
    // Shutdown releases GPU surfaces; also release the presenter's retained frame.
    (void)presenter_.submit(scene_,{},width(),height(),devicePixelRatioF(),std::nullopt);
  }
  void populate_menu(QMenu& menu) {
    populate_transparency_choices(*menu.addMenu(QStringLiteral("Transparent Background")),background,this,[this](auto value) {
      background=value;if(background_changed)background_changed();
    });
  }
  QPaintEngine* paintEngine() const override {return nullptr;}
 protected:
  void paintEvent(QPaintEvent*) override {present();}
  void resizeEvent(QResizeEvent*) override {update();}
  // Native Wayland destroys the canvas surface on hide; release the swapchain first.
  void hideEvent(QHideEvent*) override {(void)presenter_.shutdown();presented_extent_={};}
  void contextMenuEvent(QContextMenuEvent* event) override {
    QMenu menu(this);populate_menu(menu);menu.exec(event->globalPos());event->accept();
  }
 private:
  renderer::NativeCompositionPresenter presenter_;
  // Disconnect native lifecycle callbacks before the presenter is destroyed.
  std::unique_ptr<NativeCanvasGeometry> native_geometry_;
  PresentRetry present_retry_{presenter_, [this] { failure(); }};
  core::EvaluatedScene scene_;
  renderer::CanvasOverlay overlay_;
  application::PhysicalSize presented_extent_;
  application::PhysicalSize extent() const {
    return {std::uint32_t(std::max(1,qRound(width()*devicePixelRatioF()))),std::uint32_t(std::max(1,qRound(height()*devicePixelRatioF())))};
  }
  void failure() {if(failed)failed(QString::fromStdString(presenter_.last_error()));}
  void present() {
    if(!isVisible() || !overlay_.preview || !windowHandle() || !windowHandle()->isExposed())return;
    const auto size=extent();
    // Paint runs after Qt applies the native child-window resize/reopen.
    if(presenter_.healthy() && size!=presented_extent_ && !presenter_.commit_resize(size)) {failure();return;}
    if(!presenter_.submit(scene_,{},width(),height(),devicePixelRatioF(),overlay_)) {failure();return;}
    if(!presenter_.healthy() && !presenter_.initialize(native_canvas_target(*this),size,1)) {failure();return;}
    presented_extent_=size;
  }
};
}
