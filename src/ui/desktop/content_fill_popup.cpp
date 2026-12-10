#include "content_fill_popup.hpp"
#include "../numeric_field.hpp"
#include "../windows/ui_theme_colors.hpp"

#include <QtGui/QGuiApplication>
#include <QtGui/QPainter>
#include <QtGui/QScreen>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace vecto_desktop {
namespace {
using vecto::core::ContentFillOptions;

class ContentFillPopup final : public QDialog {
 public:
  ContentFillPopup(QWidget& anchor, const ContentFillOptions& initial, std::function<void(const ContentFillOptions&)> fill)
      : QDialog(anchor.window(), Qt::Popup), options_(initial), fill_(std::move(fill)) {
    setObjectName(QStringLiteral("ContentFillPopup"));
    setWindowTitle(QStringLiteral("Content-Aware Fill"));
    setAttribute(Qt::WA_DeleteOnClose);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 8, 10, 8); layout->setSpacing(6);
    auto* title = new QLabel(windowTitle(), this);
    auto font = title->font(); font.setBold(true); title->setFont(font); layout->addWidget(title);
    auto* form = new QFormLayout;
    form->setContentsMargins(0, 0, 0, 0); form->setSpacing(6);
    layout->addLayout(form);

    const auto combo = [&](const QString& label, const QString& name, const QStringList& items, int index, const QString& tip) {
      auto* box = new QComboBox(this);
      box->setObjectName(name); box->setAccessibleName(label); box->setToolTip(tip);
      box->addItems(items); box->setCurrentIndex(index); box->setMinimumWidth(150);
      form->addRow(label, box);
      return box;
    };
    auto* output = combo(QStringLiteral("Output"), QStringLiteral("ContentFillOutput"),
        {QStringLiteral("New Layer Above"), QStringLiteral("Current Layer")}, int(options_.output),
        QStringLiteral("New Layer Above keeps the original pixels; Current Layer replaces the selected pixels"));
    connect(output, &QComboBox::currentIndexChanged, this, [this](int index) {
      options_.output = static_cast<vecto::core::ContentFillOutput>(index);
    });
    auto* sample_all = new QCheckBox(QStringLiteral("Sample All Layers"), this);
    sample_all->setObjectName(QStringLiteral("ContentFillSampleAll"));
    sample_all->setToolTip(QStringLiteral("Copy from the visible artwork of every layer, not only this layer"));
    sample_all->setChecked(options_.sample_all_layers);
    form->addRow(sample_all);
    connect(sample_all, &QCheckBox::toggled, this, [this](bool on) { options_.sample_all_layers = on; });

    auto* patch = new vecto::ui::ScrubbableDoubleSpinBox(this);
    patch->setObjectName(QStringLiteral("ContentFillPatchSize"));
    patch->setFieldLabel(QStringLiteral("Patch Size")); patch->setAccessibleName(patch->fieldLabel());
    patch->setToolTip(QStringLiteral("Width of the compared pieces. Larger keeps bigger structures together; smaller follows fine detail"));
    patch->setRange(vecto::core::kMinimumContentFillPatch, vecto::core::kMaximumContentFillPatch);
    patch->setDecimals(0); patch->setSuffix(QStringLiteral(" px"));
    patch->setSingleStep(2); patch->setScrubStep(2); patch->setScrubSnapsToStep(true);
    patch->setDefaultValue(ContentFillOptions{}.patch_size); patch->setValue(options_.patch_size);
    form->addRow(patch);
    connect(patch, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
      options_.patch_size = int(std::lround(value)) | 1;
    });
    patch->setEditingCanceledCallback([this] { reject(); });

    auto* structure = new vecto::ui::ScrubbableDoubleSpinBox(this);
    structure->setObjectName(QStringLiteral("ContentFillStructure"));
    structure->setFieldLabel(QStringLiteral("Structure")); structure->setAccessibleName(structure->fieldLabel());
    structure->setToolTip(QStringLiteral("How strongly the fill copies whole regions intact instead of mixing small pieces"));
    structure->setRange(0, 100); structure->setDecimals(1); structure->setSuffix(QStringLiteral("%"));
    structure->setDefaultValue(ContentFillOptions{}.structure * 100); structure->setValue(options_.structure * 100);
    form->addRow(structure);
    connect(structure, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
      options_.structure = value / 100;
    });
    structure->setEditingCanceledCallback([this] { reject(); });

    auto* color = combo(QStringLiteral("Color"), QStringLiteral("ContentFillColor"),
        {QStringLiteral("None"), QStringLiteral("Default"), QStringLiteral("High")}, int(options_.color),
        QStringLiteral("How far the fill adapts to the tone around the selection. None keeps the tone of what it copies; High adapts it fully"));
    connect(color, &QComboBox::currentIndexChanged, this, [this](int index) {
      options_.color = static_cast<vecto::core::ContentFillColor>(index);
    });
    auto* rotation = combo(QStringLiteral("Rotation"), QStringLiteral("ContentFillRotation"),
        {QStringLiteral("None"), QStringLiteral("Low"), QStringLiteral("Medium"), QStringLiteral("High"), QStringLiteral("Full")},
        int(options_.rotation),
        QStringLiteral("How far copied pieces may rotate: helps curved or radial patterns, slower"));
    connect(rotation, &QComboBox::currentIndexChanged, this, [this](int index) {
      options_.rotation = static_cast<vecto::core::ContentFillRotation>(index);
    });

    auto* buttons = new QDialogButtonBox(this);
    auto* run = buttons->addButton(QStringLiteral("Fill"), QDialogButtonBox::AcceptRole);
    run->setObjectName(QStringLiteral("ContentFillRun")); run->setDefault(true);
    buttons->addButton(QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    setMinimumWidth(260);
    adjustSize();

    QPoint point = anchor.mapToGlobal(QPoint(0, anchor.height()));
    if (const auto* screen = QGuiApplication::screenAt(point)) {
      const auto area = screen->availableGeometry();
      point.setX(std::clamp(point.x(), area.left(), std::max(area.left(), area.right() - width() + 1)));
      point.setY(std::clamp(point.y(), area.top(), std::max(area.top(), area.bottom() - height() + 1)));
    }
    move(point);
  }

  void accept() override {
    auto fill = std::move(fill_);
    const auto options = options_;
    QDialog::accept();
    if (fill) fill(options);
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    p.fillRect(rect(), vecto::ui::windows::neutral_theme_color(QColor(QStringLiteral("#202428"))));
    p.setPen(vecto::ui::windows::neutral_theme_color(QColor(QStringLiteral("#51565d"))));
    p.drawRect(rect().adjusted(0, 0, -1, -1));
  }

 private:
  ContentFillOptions options_;
  std::function<void(const ContentFillOptions&)> fill_;
};
}  // namespace

void show_content_fill_popup(QWidget& anchor, const ContentFillOptions& initial,
                             std::function<void(const ContentFillOptions&)> fill) {
  auto* popup = new ContentFillPopup(anchor, initial, std::move(fill));
  popup->show();
  popup->raise();
  popup->activateWindow();
}

}  // namespace vecto_desktop
