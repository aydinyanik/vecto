#include "color_mixer_relight.hpp"

#include "../numeric_field.hpp"
#include "../system_cursor.hpp"
#include "../windows/compact_appearance_color_control.hpp"

#include <QtGui/QKeyEvent>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>

namespace vecto_desktop {

using namespace vecto::ui::windows;

ColorMixerRelightBar::ColorMixerRelightBar(Callbacks callbacks, QWidget* parent)
    : QFrame(parent), callbacks_(std::move(callbacks)) {
  setObjectName(QStringLiteral("ColorMixerRelight"));
  setAccessibleName(QStringLiteral("Relight Mixer"));
  setAttribute(Qt::WA_StyledBackground, true);
  setAttribute(Qt::WA_NoMousePropagation, true);
  setCursor(vecto::ui::system_cursor(Qt::ArrowCursor));
  hide();
  auto* row = new QHBoxLayout(this);
  row->setContentsMargins(8, 2, 8, 2);
  row->setSpacing(6);
  row->addWidget(new QLabel(QStringLiteral("Relight"), this));
  const auto number = [&](const QString& label, double minimum, double maximum, int decimals, double step,
                          const QString& suffix, const QString& tooltip) {
    auto* field = new vecto::ui::ScrubbableDoubleSpinBox(this);
    field->setFieldLabel(label);
    field->setAccessibleName(label);
    field->setObjectName(QStringLiteral("ColorMixerRelight") + QString(label).remove(QLatin1Char(' ')));
    field->setToolTip(tooltip);
    field->setRange(minimum, maximum);
    field->setDecimals(decimals);
    field->setSingleStep(step);
    field->setScrubStep(step);
    field->setSuffix(suffix);
    field->setDefaultValue(0);
    field->setFixedWidth(136);
    connect(field, &QDoubleSpinBox::valueChanged, this, [this] { changed(); });
    row->addWidget(field);
    return field;
  };
  temperature_ = number(QStringLiteral("Temperature"), -100, 100, 1, 1, QStringLiteral("%"),
                        QStringLiteral("Warmer (positive) or cooler (negative) light on the whole mixer"));
  exposure_ = number(QStringLiteral("Exposure"), -3, 3, 2, .05, QStringLiteral(" st"),
                     QStringLiteral("Lighter or darker, in stops"));
  saturation_ = number(QStringLiteral("Saturation"), -100, 100, 1, 1, QStringLiteral("%"),
                       QStringLiteral("More or less colorful"));
  light_strength_ = number(QStringLiteral("Light"), 0, 100, 1, 1, QStringLiteral("%"),
                           QStringLiteral("How strongly the light color (the swatch beside it) tints the mixer"));
  AppearanceColorSampler::Callbacks light;
  light.begin_sampling = [this] {
    light_start_ = light_color_;
    light_strength_start_ = light_strength_->value();
    return true;
  };
  light.preview = [this](vecto::core::Color color) {
    light_color_ = color;
    // The color tints only by Light; choosing one at 0% would show nothing.
    if (light_strength_->value() == 0) {
      const QSignalBlocker blocker(light_strength_);
      light_strength_->setValue(50);
    }
    changed();
  };
  light.commit = [this] { changed(); };
  light.cancel = [this] {
    light_color_ = light_start_;
    light_->setColor(light_start_);
    const QSignalBlocker blocker(light_strength_);
    light_strength_->setValue(light_strength_start_);
    changed();
  };
  light_ = new CompactAppearanceColorControl(QStringLiteral("Light"), true, std::move(light), this,
                                             vecto::application::ColorMixerRelight{}.light);
  light_->setObjectName(QStringLiteral("ColorMixerRelightLight"));
  light_->setAccessibleName(QStringLiteral("Relight light color"));
  light_->setHexVisible(false);
  light_->setToolTip(QStringLiteral("Light color: colored light on the whole mixer, by the Light amount"));
  light_->setColor(vecto::application::ColorMixerRelight{}.light);
  row->addWidget(light_);
  const auto button = [&](const QString& text, const QString& name, const QString& tooltip, std::function<void()> action) {
    auto* result = new QPushButton(text, this);
    result->setObjectName(name);
    result->setToolTip(tooltip);
    result->setAutoDefault(false);
    connect(result, &QPushButton::clicked, this, [action = std::move(action)] { if (action) action(); });
    row->addWidget(result);
  };
  button(QStringLiteral("Apply"), QStringLiteral("ColorMixerRelightApply"), QStringLiteral("Keep the relit mixer"),
         [this] { if (callbacks_.apply) callbacks_.apply(); });
  button(QStringLiteral("Save as New…"), QStringLiteral("ColorMixerRelightSave"),
         QStringLiteral("Save the relit mixer under a new name and keep the original"),
         [this] { if (callbacks_.save_new) callbacks_.save_new(); });
  button(QStringLiteral("Cancel"), QStringLiteral("ColorMixerRelightCancel"), QStringLiteral("Restore the mixer · Esc"),
         [this] { if (callbacks_.cancel) callbacks_.cancel(); });
}

void ColorMixerRelightBar::reset() {
  for (auto* field : {temperature_, exposure_, saturation_, light_strength_}) {
    const QSignalBlocker blocker(field);
    field->setValue(0);
  }
  light_color_ = vecto::application::ColorMixerRelight{}.light;
  light_->setColor(light_color_);
}

vecto::application::ColorMixerRelight ColorMixerRelightBar::settings() const {
  return {temperature_->value() / 100, exposure_->value(), saturation_->value() / 100, light_strength_->value() / 100,
          light_color_};
}

void ColorMixerRelightBar::changed() {
  if (callbacks_.preview) callbacks_.preview(settings());
}

void ColorMixerRelightBar::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape) {
    if (callbacks_.cancel) callbacks_.cancel();
    event->accept();
    return;
  }
  QFrame::keyPressEvent(event);
}

}  // namespace vecto_desktop
