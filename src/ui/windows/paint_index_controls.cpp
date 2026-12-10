#include "paint_index_controls.hpp"
#include "compact_appearance_color_control.hpp"
#include "product_dialog.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/paint_indexed.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QLocale>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>

namespace vecto::ui::windows {
namespace {
constexpr std::size_t kShownEntries = 64;

const core::PaintIndexedColor* indexed(const core::Document& document, const core::Uuid& layer) {
  const auto* value = document.raster.find_paint_layer(layer);
  return value && value->indexed ? &*value->indexed : nullptr;
}
}  // namespace

PaintIndexControls::PaintIndexControls(core::EditorServices& editor, std::function<void()> changed,
                                       std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)),
      gesture_(editor, failed_, [this](const core::ActionResult&) { changed_(); }) {
  setObjectName(QStringLiteral("PaintIndexControls"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(4);
  auto* title = new QLabel(QStringLiteral("Indexed Color"), this);
  title->setObjectName(QStringLiteral("PaintIndexTitle"));
  layout->addWidget(title);
  convert_ = new QPushButton(QStringLiteral("Convert to Indexed Color…"), this);
  convert_->setObjectName(QStringLiteral("PaintIndexConvert"));
  convert_->setToolTip(QStringLiteral(
      "Store one color entry per pixel: fills can link to Global swatches, and recoloring an entry recolors every "
      "pixel using it. Fill and eraser only; Flatten to paint freely."));
  layout->addWidget(convert_);
  connect(convert_, &QPushButton::clicked, this, [this] { convert(); });
  summary_ = new QLabel(this);
  summary_->setObjectName(QStringLiteral("PaintIndexSummary"));
  summary_->setWordWrap(true);
  layout->addWidget(summary_);
  rows_ = new QVBoxLayout;
  rows_->setSpacing(4);
  layout->addLayout(rows_);
  flatten_ = new QPushButton(QStringLiteral("Flatten Indexed Color"), this);
  flatten_->setObjectName(QStringLiteral("PaintIndexFlatten"));
  flatten_->setToolTip(QStringLiteral(
      "Turn the pixels, as shown now, back into ordinary pixels. Swatch links and color keys are removed."));
  layout->addWidget(flatten_);
  connect(flatten_, &QPushButton::clicked, this, [this] { report(editor_.paint_layers.flatten_indexed(layer_)); });
  hide();
}

void PaintIndexControls::report(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  changed_();
}

void PaintIndexControls::convert() {
  const auto summary = editor_.paint_layers.indexed_conversion_summary(layer_);
  if (!summary) return;
  if (summary->colors > core::kMaximumPaintColorEntries) {
    failed_(QStringLiteral("This layer has more than %1 colors. Indexed Color suits flat fills; keep soft painting on "
                           "an ordinary layer.").arg(core::kMaximumPaintColorEntries));
    return;
  }
  const QLocale locale;
  auto message = QStringLiteral("%1 color(s) become entries that fills and swatches can share.")
                     .arg(locale.toString(qulonglong(summary->colors)));
  if (summary->soft_pixels)
    message += QStringLiteral(" %1 partly transparent pixel(s) keep their alpha as coverage; soft blends between two "
                              "colors become the nearer one's entry.").arg(locale.toString(qulonglong(summary->soft_pixels)));
  message += QStringLiteral(" Brushes other than the eraser are unavailable until you flatten.");
  if (!confirm_action(window(), QStringLiteral("Convert to Indexed Color"), message, QStringLiteral("Convert"),
                      ProductDialog::ButtonRole::primary, QStringLiteral("PaintIndexConvertDialog")))
    return;
  report(editor_.paint_layers.convert_to_indexed(layer_));
}

void PaintIndexControls::refresh(const std::vector<core::Uuid>& layers) {
  const bool one = layers.size() == 1;
  setVisible(one);
  if (!one) { layer_ = {}; return; }
  layer_ = layers.front();
  const auto* table = indexed(editor_.session.document(), layer_);
  convert_->setVisible(!table);
  flatten_->setVisible(table);
  if (!table) {
    summary_->setText({});
    summary_->hide();
    for (auto* row : entry_rows_) row->deleteLater();
    entry_rows_.clear();
    counts_.clear();
    refresh_.reset();
    return;
  }
  summary_->show();
  // Structure: the layer and its entries; sampled colors refresh the same rows.
  std::vector<std::string> structure{layer_.text()};
  for (const auto& entry : table->entries) structure.push_back(entry.id.text());
  if (!refresh_.update(editor_, {}, std::move(structure), true)) {
    rebuild();
    counted_tiles_.clear();
  }
  // Pixel counts change with fills, not with colors: count when the tiles change.
  std::vector<const void*> tiles;
  for (const auto& [key, tile] : table->tiles) tiles.push_back(tile.get());
  if (tiles != counted_tiles_) {
    counted_tiles_ = std::move(tiles);
    const auto counts = core::paint_index_use_counts(*table);
    const QLocale locale;
    for (std::size_t i = 0; i < rows_entries_.size() && i < counts_.size(); ++i)
      if (rows_entries_[i] < counts.size())
        counts_[i]->setText(QStringLiteral("%1 px").arg(locale.toString(qulonglong(counts[rows_entries_[i]]))));
  }
  summary_->setText(table->entries.size() > kShownEntries
      ? QStringLiteral("%1 colors; the %2 most used are listed").arg(table->entries.size()).arg(kShownEntries)
      : QStringLiteral("%1 color(s)").arg(table->entries.size()));
}

void PaintIndexControls::rebuild() {
  for (auto* row : entry_rows_) row->deleteLater();
  entry_rows_.clear();
  counts_.clear();
  rows_entries_.clear();
  const auto* table = indexed(editor_.session.document(), layer_);
  if (!table) return;
  // The most used colors first; a converted layer may hold thousands.
  const auto counts = core::paint_index_use_counts(*table);
  std::vector<std::size_t> order(table->entries.size());
  for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) { return counts[a] > counts[b]; });
  if (order.size() > kShownEntries) order.resize(kShownEntries);
  int number = 0;
  for (const auto index : order) {
    const auto& entry = table->entries[index];
    rows_entries_.push_back(index);
    auto* row = new QWidget(this);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    const auto layer = layer_;
    const auto property = core::paint_index_color_property(entry.id);
    const auto preview = [this, layer, property](core::Color color) {
      if (!gesture_ && !gesture_.begin("Edit Color")) return;
      (void)gesture_.check(editor_.colors.edit_color_values({{{}, layer, property, color}}, "Edit Color"));
    };
    auto* color = new CompactAppearanceColorControl(QStringLiteral("Color %1").arg(++number), false,
        {[this] { return bool(gesture_) || gesture_.begin("Edit Color"); }, preview, [this] { gesture_.commit(); },
         [this] { gesture_.cancel(); }, {}, {}},
        row, entry.color);
    color->setObjectName(QStringLiteral("PaintIndexColor%1").arg(number));
    color->setAccessibleName(QStringLiteral("Indexed color %1").arg(number));
    color->configureAnimation(editor_, [layer, property] { return std::vector<core::AnimationPropertyAddress>{{layer, property}}; },
        changed_, failed_);
    line->addWidget(color, 1);
    auto* count = new QLabel(row);
    count->setObjectName(QStringLiteral("PaintIndexCount%1").arg(number));
    line->addWidget(count);
    counts_.push_back(count);
    auto* select = new QPushButton(QStringLiteral("Select"), row);
    select->setObjectName(QStringLiteral("PaintIndexSelect%1").arg(number));
    select->setToolTip(QStringLiteral("Select the pixels using this color"));
    line->addWidget(select);
    connect(select, &QPushButton::clicked, this, [this, layer, id = entry.id] {
      report(editor_.paint_layers.select_index_entry(layer, id));
    });
    refresh_.bind_sampled([this, color, layer, id = entry.id] {
      if (const auto* value = indexed(editor_.session.displayed_document(), layer))
        for (const auto& e : value->entries)
          if (e.id == id) color->setColor(e.color);
    });
    rows_->addWidget(row);
    entry_rows_.push_back(row);
  }
}

}  // namespace vecto::ui::windows
