#include "shape_builder_bar.hpp"

#include "../windows/product_canvas.hpp"
#include "../windows/ui_icons.hpp"

#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>

#include <algorithm>

namespace vecto_desktop {

using namespace vecto::ui::windows;

ShapeBuilderBar::ShapeBuilderBar(DesktopShell& shell, QWidget* parent) : QFrame(parent), shell_(shell) {

  setObjectName(QStringLiteral("shapeBuilderContext"));
  shape_builder_label_ = new QLabel(QStringLiteral("Shape Builder"), this);
  shape_builder_label_->setObjectName(QStringLiteral("shapeBuilderLabel"));
  shape_builder_summary_ = new QLabel(this);
  shape_builder_summary_->setObjectName(QStringLiteral("shapeBuilderSummary"));
  static constexpr std::array<const char*, 3> names{"Intersect", "Create", "Erase"};
  static constexpr std::array<const char16_t*, 3> icons{
      u"squares-intersect", u"combine", u"squares-subtract"};
  static constexpr std::array<const char*, 3> tooltips{
      "Extract painted regions from the sources into one new shape",
      "Keep the source curves and create one new shape from painted regions",
      "Delete painted regions from the source curves"};
  for (std::size_t index = 0; index < shape_builder_modes_.size(); ++index) {
    auto* mode = new QPushButton(QString::fromLatin1(names[index]), this);
    mode->setObjectName(QStringLiteral("ShapeBuilder%1Mode")
                            .arg(QString::fromLatin1(names[index])));
    mode->setCheckable(true); mode->setAutoExclusive(true);
    mode->setIcon(ui_icon(QStringView(icons[index]), {18, 18}));
    mode->setIconSize({18, 18});
    mode->setAccessibleName(QString::fromLatin1(names[index]) +
                            QStringLiteral(" Shape Builder mode"));
    mode->setToolTip(QString::fromLatin1(tooltips[index]));
    const auto value = static_cast<vecto::core::ShapeBuilderMode>(index);
    connect(mode, &QPushButton::clicked, this, [this, value] {
      canvas().set_shape_builder_mode(value);
      canvas().setFocus(Qt::ShortcutFocusReason);
    });
    shape_builder_modes_[index] = mode;
  }
  shape_builder_modes_[0]->setChecked(true);
}

void ShapeBuilderBar::place(int context_width) {

  setGeometry(8, 8, std::min(620, context_width - 16), 48);
  shape_builder_label_->setGeometry(0, 0, 128, 48);
  for (std::size_t index = 0; index < shape_builder_modes_.size(); ++index)
    shape_builder_modes_[index]->setGeometry(128 + static_cast<int>(index) * 104,
                                             7, 104, 34);
  shape_builder_summary_->setGeometry(450, 0,
      std::max(0, width() - 450), 48);
}

void ShapeBuilderBar::refresh() {

  if (!canvas().shape_builder_tool_active()) return;
  const auto mode = static_cast<std::size_t>(canvas().shape_builder_mode());
  for (std::size_t index = 0; index < shape_builder_modes_.size(); ++index)
    shape_builder_modes_[index]->setChecked(index == mode);
  shape_builder_summary_->setText(QStringLiteral("%1 source%2 · %3 painted")
      .arg(canvas().shape_builder_source_count())
      .arg(canvas().shape_builder_source_count() == 1 ? QString{} : QStringLiteral("s"))
      .arg(canvas().shape_builder_region_count()));
}

}  // namespace vecto_desktop
