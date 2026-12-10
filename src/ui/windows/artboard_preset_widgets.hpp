#pragma once

#include "artboard_presets.hpp"
#include "ui_icons.hpp"
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {

QString artboard_preset_theme();

class ArtboardPresetThumbnail final : public QWidget {
 public:
  ArtboardPresetThumbnail(double width, double height, QWidget* parent);
 protected:
  void paintEvent(QPaintEvent*) override;
 private:
  double aspect_{};
};

class ArtboardPresetCard final : public QPushButton {
 public:
  ArtboardPresetCard(const ArtboardPreset& preset, bool favorite, QWidget* parent);

  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;
  bool hasHeightForWidth() const override;
  int heightForWidth(int width) const override;
  QToolButton* favoriteButton() const;

 private:
  QToolButton* favorite_{};
};

class ArtboardPresetPreview final : public QWidget {
 public:
  explicit ArtboardPresetPreview(QWidget* parent);
  QSize sizeHint() const override;
  void refresh(const core::ArtboardIntent& board);
 protected:
  void paintEvent(QPaintEvent*) override;
 private:
  core::ArtboardIntent board_;
};
}  // namespace vecto::ui::windows
