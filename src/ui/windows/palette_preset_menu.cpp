#include "palette_preset_menu.hpp"
#include "attribute_help.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/swatch_exchange.hpp"
#include "vecto/core/swatch_presets.hpp"
#include <QtCore/QFile>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>
#include <QtWidgets/QWidgetAction>
#include <stdexcept>

namespace vecto::ui::windows {
namespace {
class PaletteRow final : public QWidget {
 public:
  PaletteRow(QMenu& menu, QWidgetAction& action, std::vector<core::Color> colors)
      : QWidget(&menu), menu_(menu), action_(action), colors_(std::move(colors)) {
    setFixedSize(410,32); setFocusPolicy(Qt::NoFocus);
    setAccessibleName(action.text());
    bind_attribute_help(this,"ColorPalettePresets");
    connect(&menu,&QMenu::hovered,this,[this] { update(); });
  }
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    if (menu_.activeAction()==&action_)
      painter.fillRect(rect(),theme_color(QColor("#3B3126")));
    painter.setPen(theme_color(QColor("#CCCCCC")));
    painter.drawText(QRect(8,0,200,height()),Qt::AlignVCenter,action_.text());
    const int count=static_cast<int>(colors_.size());
    for (int i=0;i<count;++i) {
      const auto c=core::color_in_space(colors_[static_cast<std::size_t>(i)],core::ColorSpace::srgb);
      painter.fillRect(QRect(210+i*192/count,6,(i+1)*192/count-i*192/count,20),
          QColor::fromRgbF(c.red,c.green,c.blue));
    }
  }
  void enterEvent(QEnterEvent*) override { menu_.setActiveAction(&action_); }
  void mouseReleaseEvent(QMouseEvent* event) override {
    if (event->button()!=Qt::LeftButton || !rect().contains(event->position().toPoint())) return;
    action_.trigger();
    while (auto* popup=QApplication::activePopupWidget()) popup->close();
  }
 private:
  QMenu& menu_;
  QWidgetAction& action_;
  std::vector<core::Color> colors_;
};
}

core::PalettePatch palette_color_patch(const std::vector<core::Color>& colors) {
  if (colors.size()<2 || colors.size()>core::palette_capacity)
    throw std::runtime_error("A Color Palette must contain 2 to 256 colors.");
  core::PalettePatch patch; patch.count=static_cast<int>(colors.size());
#define PALETTE_COLOR(INDEX, DEFAULT) if (INDEX < colors.size()) patch.color##INDEX=colors[INDEX];
#include "vecto/core/palette_color_fields.inc"
#undef PALETTE_COLOR
  return patch;
}

std::vector<core::Color> read_palette_ase(const QString& file) {
  QFile input(file);
  if (!input.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read the palette file.");
  if (input.size()>16*1024*1024) throw std::runtime_error("ASE palette files must be smaller than 16 MB.");
  const auto bytes=input.readAll();
  std::string error;
  const auto decoded=core::decode_ase(
      {reinterpret_cast<const std::uint8_t*>(bytes.constData()),static_cast<std::size_t>(bytes.size())},error);
  if (!decoded) throw std::runtime_error("Import ASE failed: "+error);
  std::vector<core::Color> colors;
  for (const auto& swatch:decoded->swatches.swatches.swatches().swatches)
    if (swatch.kind==core::SwatchKind::color) colors.push_back(swatch.color);
  (void)palette_color_patch(colors);
  return colors;
}

void populate_palette_presets(QMenu& menu,
    std::function<void(const core::PalettePatch&)> preview,
    std::function<void(const core::PalettePatch&)> accept) {
  QString category; QMenu* submenu{};
  for (const auto& preset:core::swatch_presets()) {
    if (!preset.category.starts_with("Game / ")) continue;
    const auto next=QString::fromUtf8(preset.category.substr(7).data(),
        static_cast<qsizetype>(preset.category.size()-7));
    if (category!=next) { category=next; submenu=menu.addMenu(category); }
    const auto document=core::build_swatch_preset(preset.name);
    std::vector<core::Color> colors;
    for (const auto& swatch:document.swatches.swatches().swatches) colors.push_back(swatch.color);
    auto* action=new QWidgetAction(submenu);
    action->setText(QString::fromUtf8(preset.name.data(),static_cast<qsizetype>(preset.name.size())));
    action->setObjectName("PalettePreset_"+action->text());
    action->setDefaultWidget(new PaletteRow(*submenu,*action,colors)); submenu->addAction(action);
    const auto patch=palette_color_patch(colors);
    QObject::connect(action,&QAction::hovered,&menu,[preview,patch] { preview(patch); });
    QObject::connect(action,&QAction::triggered,&menu,[accept,patch] { accept(patch); });
  }
}
}
