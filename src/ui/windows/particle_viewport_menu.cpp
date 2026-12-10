#include "particle_viewport_menu.hpp"
#include "product_canvas.hpp"
#include "attribute_help.hpp"
#include "../numeric_field_factory.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QWidgetAction>
#include <cmath>

namespace vecto::ui::windows {
void populate_particle_viewport_menu(QMenu& menu,ProductCanvas& canvas) {
  auto* body=new QWidget(&menu);body->setMinimumWidth(280);
  auto* layout=new QFormLayout(body);layout->setContentsMargins(12,12,12,12);
  auto* mode=new QComboBox(body);mode->setObjectName(QStringLiteral("ParticleViewportMode"));
  mode->setAccessibleName(QStringLiteral("Particle display"));
  mode->addItems({QStringLiteral("Full"),QStringLiteral("Points"),QStringLiteral("Preview fraction")});
  mode->setCurrentIndex(int(canvas.particle_viewport().mode));
  bind_attribute_help(mode,QStringLiteral("particles3d.viewport.mode"));
  menu.setToolTipsVisible(true);menu.menuAction()->setToolTip(attribute_help_text(mode));
  layout->addRow(QStringLiteral("Display"),mode);
  NumericFieldSpec spec;spec.object_name=QStringLiteral("ParticleViewportFraction");
  spec.minimum=1;spec.maximum=100;spec.decimals=2;spec.suffix=QStringLiteral(" %");
  auto* fraction=make_numeric_field(QStringLiteral("Preview fraction"),25,spec,body);
  fraction->setObjectName(QStringLiteral("ParticleViewportFractionRow"));
  fraction->editor()->setValue(double(canvas.particle_viewport().fraction)*100/16777216.);
  bind_attribute_help(fraction,QStringLiteral("particles3d.viewport.fraction"));
  layout->addRow(fraction);
  QObject::connect(mode,&QComboBox::currentIndexChanged,&canvas,[&canvas](int index) {
    auto value=canvas.particle_viewport();value.mode=renderer::ParticleViewport::Mode(index);
    canvas.set_particle_viewport(value);
  });
  QObject::connect(fraction->editor(),&QDoubleSpinBox::valueChanged,&canvas,[&canvas](double percent) {
    auto value=canvas.particle_viewport();value.fraction=std::uint32_t(std::llround(percent*16777216./100));
    canvas.set_particle_viewport(value);
  });
  auto* action=new QWidgetAction(&menu);action->setDefaultWidget(body);menu.addAction(action);
}
}
