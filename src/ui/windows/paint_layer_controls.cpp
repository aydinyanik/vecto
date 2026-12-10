#include "paint_layer_controls.hpp"
#include "paint_index_controls.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "component_animation_controls.hpp"
#include "property_reset.hpp"
#include "attribute_help.hpp"
#include "mixed_value_widgets.hpp"
#include "object_context_menu.hpp"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>

#include <array>

namespace vecto::ui::windows {
namespace {
constexpr std::array<double, 4> kDensities{1.0, 2.0, 4.0, 8.0};
// Layer pixels per document unit, named by quality: 2× is twice the screen's
// pixels at 100% zoom.
constexpr std::array<const char*, 4> kDensityNames{"Draft (1×)", "Standard (2×)", "High (4×)", "Ultra (8×)"};
}

PaintLayerControls::PaintLayerControls(core::EditorServices& editor, std::function<void()> changed,
                                       std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("PaintLayerControls"));
  auto* form = new QFormLayout(this);
  form->setContentsMargins(0, 0, 0, 0);
  resolution_ = new QComboBox(this);
  resolution_->setObjectName(QStringLiteral("PaintLayerResolution"));
  resolution_->setAccessibleName(QStringLiteral("Paint Layer resolution"));
  resolution_->setToolTip(QStringLiteral(
      "Pixel detail relative to the document: Standard (2×) stays sharp on high-DPI screens and up to 200% zoom; "
      "each step up holds twice the zoom and uses four times the memory. Set before painting; clear the layer to change it."));
  for (std::size_t i = 0; i < kDensities.size(); ++i)
    resolution_->addItem(QString::fromUtf8(kDensityNames[i]), kDensities[i]);
  form->addRow(QStringLiteral("Resolution"), resolution_);
  // Structural settings share the authored-control path (defaults, mixed values,
  // context menu) without animation.
  initialize_property(resolution_, resolution_->findData(core::PaintLayerIntent{}.density));
  bind_authored_key(editor_, {.animatable = false}, changed_, failed_, resolution_, this);
  connect(resolution_, &QComboBox::activated, this, [this](int index) {
    report(editor_.paint_layers.set_paint_layer_density(selected_layers(), resolution_->itemData(index).toDouble()));
  });
  format_ = new QComboBox(this);
  format_->setObjectName(QStringLiteral("PaintLayerFormat"));
  format_->setAccessibleName(QStringLiteral("Paint Layer pixel format"));
  format_->setToolTip(QStringLiteral("8-bit sRGB pixels, or 16-bit float linear pixels for HDR and wide-gamut work"));
  format_->addItem(QStringLiteral("8-bit"), static_cast<int>(core::PaintPixelFormat::rgba8));
  format_->addItem(QStringLiteral("16-bit float"), static_cast<int>(core::PaintPixelFormat::rgba16f));
  form->addRow(QStringLiteral("Pixel Format"), format_);
  initialize_property(format_, format_->findData(static_cast<int>(core::PaintLayerIntent{}.format)));
  bind_authored_key(editor_, {.animatable = false}, changed_, failed_, format_, this);
  connect(format_, &QComboBox::activated, this, [this](int index) {
    report(editor_.paint_layers.set_paint_layer_format(selected_layers(),
        static_cast<core::PaintPixelFormat>(format_->itemData(index).toInt())));
  });
  resampling_ = new QComboBox(this);
  resampling_->setObjectName(QStringLiteral("PaintLayerResampling"));
  resampling_->setAccessibleName(QStringLiteral("Paint Layer resampling"));
  resampling_->setToolTip(QStringLiteral(
      "How pixels are resampled when shown, exported or transformed off their grid: Nearest keeps pixel art hard; "
      "Bicubic (Mitchell) is smooth; Catmull-Rom and Lanczos are sharper"));
  for (const auto& [mode, label] : {std::pair{core::PaintResampling::nearest, "Nearest Neighbor"},
                                    std::pair{core::PaintResampling::bilinear, "Bilinear"},
                                    std::pair{core::PaintResampling::bicubic, "Bicubic (Mitchell)"},
                                    std::pair{core::PaintResampling::catmull_rom, "Catmull-Rom"},
                                    std::pair{core::PaintResampling::lanczos, "Lanczos"}})
    resampling_->addItem(QString::fromLatin1(label), static_cast<int>(mode));
  form->addRow(QStringLiteral("Resampling"), resampling_);
  initialize_property(resampling_, resampling_->findData(static_cast<int>(core::PaintLayerIntent{}.resampling)));
  bind_authored_key(editor_, {.animatable = false}, changed_, failed_, resampling_, this);
  connect(resampling_, &QComboBox::activated, this, [this](int index) {
    report(editor_.paint_layers.set_paint_layer_resampling(selected_layers(),
        static_cast<core::PaintResampling>(resampling_->itemData(index).toInt())));
  });
  protect_alpha_ = new MixedStateCheckBox(QStringLiteral("Protect Alpha"), this);
  protect_alpha_->setObjectName(QStringLiteral("PaintLayerProtectAlpha"));
  protect_alpha_->setAccessibleName(QStringLiteral("Paint Layer Protect Alpha"));
  bind_attribute_help(protect_alpha_, QStringLiteral("PaintProtectAlpha"));
  form->addRow(QString{}, protect_alpha_);
  connect(protect_alpha_, &QCheckBox::clicked, this, [this] {
    // From mixed, a click turns protection on for all of them.
    const bool enabled = protect_alpha_->checkState() != Qt::Unchecked;
    report(editor_.paint_layers.set_protect_alpha(selected_layers(), enabled));
  });
  clear_ = new QPushButton(QStringLiteral("Clear Pixels"), this);
  clear_->setObjectName(QStringLiteral("PaintLayerClear"));
  connect(clear_, &QPushButton::clicked, this, [this] { report(editor_.paint_layers.clear_paint_layers(selected_layers())); });
  apply_scale_ = new QPushButton(QStringLiteral("Apply Scale"), this);
  apply_scale_->setObjectName(QStringLiteral("PaintLayerApplyScale"));
  bind_attribute_help(apply_scale_, QStringLiteral("canvas.selection.apply_scale"));
  connect(apply_scale_, &QPushButton::clicked, this, [this] { report(apply_scale(editor_)); });
  summary_ = new QLabel(this);
  summary_->setObjectName(QStringLiteral("PaintLayerSummary"));
  form->addRow(QString{}, summary_);
  // The status reads first; the command stays compact under it.
  auto* commands = new QHBoxLayout;
  commands->setContentsMargins(0, 0, 0, 0);
  commands->addWidget(clear_);
  commands->addWidget(apply_scale_);
  commands->addStretch(1);
  form->addRow(QString{}, commands);
  indexed_ = new PaintIndexControls(editor_, changed_, failed_, this);
  form->addRow(indexed_);
}

std::vector<core::Uuid> PaintLayerControls::selected_layers() const {
  std::vector<core::Uuid> layers;
  for (const auto& id : editor_.session.inspected_selection().ordered)
    if (editor_.session.document().raster.find_paint_layer(id)) layers.push_back(id);
  return layers;
}

void PaintLayerControls::report(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  changed_();
}

void PaintLayerControls::refresh() {
  const auto layers = selected_layers();
  setEnabled(!layers.empty());
  indexed_->refresh(layers);
  if (layers.empty()) return;
  const auto* first = editor_.session.document().raster.find_paint_layer(layers.front());
  bool same_density = true, same_format = true, same_resampling = true, painted = false;
  std::size_t protected_layers = 0;
  std::size_t tiles = 0;
  for (const auto& id : layers) {
    const auto* layer = editor_.session.document().raster.find_paint_layer(id);
    same_density &= layer->density == first->density;
    same_format &= layer->format == first->format;
    same_resampling &= layer->resampling == first->resampling;
    protected_layers += editor_.session.document().paint_alpha_protected(id) ? 1 : 0;
    const auto stored = layer->indexed ? layer->indexed->tiles.size() : layer->tiles.size();
    painted |= stored != 0;
    tiles += stored;
  }
  {
    const QSignalBlocker blocker(resolution_);
    const int index = resolution_->findData(first->density);
    resolution_->setCurrentIndex(same_density ? index : -1);
    if (same_density && index < 0) resolution_->setCurrentText(QString::fromUtf8("Custom (%1×)").arg(first->density));
    resolution_->setEnabled(!painted);
  }
  {
    const QSignalBlocker blocker(format_);
    format_->setCurrentIndex(same_format ? format_->findData(static_cast<int>(first->format)) : -1);
  }
  {
    const QSignalBlocker blocker(resampling_);
    resampling_->setCurrentIndex(same_resampling ? resampling_->findData(static_cast<int>(first->resampling)) : -1);
  }
  {
    const QSignalBlocker blocker(protect_alpha_);
    protect_alpha_->setCheckState(protected_layers == 0 ? Qt::Unchecked
                                  : protected_layers == layers.size() ? Qt::Checked : Qt::PartiallyChecked);
  }
  clear_->setEnabled(painted);
  apply_scale_->setEnabled(painted && selection_can_apply_scale(editor_));
  summary_->setText(QStringLiteral("%1 painted tile(s) of %2×%2 px").arg(tiles).arg(core::kPaintTileSize));
}

}  // namespace vecto::ui::windows
