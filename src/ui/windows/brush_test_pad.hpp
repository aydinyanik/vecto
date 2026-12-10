#pragma once
#include "brush_preview.hpp"
#include "brush_input_sample.hpp"
#include "vecto/core/pen_input_filter.hpp"
#include "transparency_background_menu.hpp"
#include "ui_icons.hpp"
#include <QtWidgets/QToolButton>
#include <QtGui/QTabletEvent>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QResizeEvent>
#include <QtCore/QSettings>
#include <QtCore/QPointer>
#include <QtCore/QThreadPool>
#include <atomic>
#include <memory>
#include <QtWidgets/QGridLayout>

namespace vecto::ui::windows {
// Transient input and bounded coverage caches; test marks never enter the document.
// Brush edits re-render the test strokes on worker threads (newest edit wins) and
// keep showing the previous images meanwhile, so editing never waits for them.
class BrushTestPad final : public QWidget {
 public:
  explicit BrushTestPad(QWidget* parent);
  ~BrushTestPad() override;
  void setBrush(const core::AppearanceEntry& brush);
  void resetPreview();
  std::size_t strokeCount() const;
  void populateContextMenu(QMenu& menu);
 protected:
  void resizeEvent(QResizeEvent*) override;
  void contextMenuEvent(QContextMenuEvent* event) override;
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void tabletEvent(QTabletEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
 private:
  using Background=renderer::TransparencyBackground;
  void showContextMenu(QPoint global);
  // A null image renders on the UI thread when painted (the stroke being drawn);
  // `rendered` is the brush generation its image shows.
  struct Stroke {std::vector<geometry::PencilSample> samples;core::CanonicalPath path;std::vector<core::PathPressureKnot> input;QImage image;double seed_offset{};
      std::uint64_t id{},rendered{};};
  struct Render;
  void invalidate();
  void scheduleRender();
  void applyRender(const Render& render);
  void begin(QPointF p,double pressure,bool available,core::Point tilt,double roll=0);
  void append(QPointF p,double pressure,bool available,core::Point tilt,double roll=0);
  void finishStroke();
  static QImage renderStroke(const core::AppearanceEntry& brush,const Stroke& stroke,QSize size,qreal dpr);
  std::optional<core::AppearanceEntry> brush_;core::PenInputFilter pen_filter_;core::BrushVelocity speed_;std::vector<Stroke> strokes_;QImage sample_;
  std::uint64_t generation_{1},sample_generation_{},next_stroke_id_{};bool render_pending_{};
  std::shared_ptr<std::atomic<bool>> closing_{std::make_shared<std::atomic<bool>>(false)};
  QThreadPool pool_;
  Background background_{Background::checkerboard_dark};
  bool drawing_{},tablet_{},show_sample_{true};std::uint32_t sequence_{};QPointer<QMenu> menu_;
};

class BrushPreviewResetButton final : public QToolButton {
 public:
  explicit BrushPreviewResetButton(QWidget* parent);
 protected:
  void tabletEvent(QTabletEvent* event) override;
 private:
  bool pen_pressed_{};
};

class BrushPreviewPanel final : public QWidget {
 public:
  explicit BrushPreviewPanel(QWidget* parent);
  BrushTestPad* pad() const;
 private:
  BrushTestPad* pad_{};
};
}
