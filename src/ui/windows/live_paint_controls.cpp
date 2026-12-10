#include "live_paint_controls.hpp"
#include "compact_appearance_color_control.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
namespace {
const core::LivePaintIntent* live_paint(const core::Document& document, const core::Uuid& group) {
  const auto* value = document.find_group(group);
  return value && value->live_paint ? &*value->live_paint : nullptr;
}
}  // namespace

LivePaintFillControls::LivePaintFillControls(core::EditorServices& editor, std::function<void()> changed,
                                             std::function<void()> previewed, std::function<void(QString)> failed,
                                             QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), previewed_(std::move(previewed)),
      failed_(std::move(failed)),
      gesture_(editor, failed_, [this](const core::ActionResult&) { changed_(); }) {
  setObjectName(QStringLiteral("livePaintFills"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(4);
  rows_ = new QVBoxLayout;
  rows_->setSpacing(4);
  layout->addLayout(rows_);
  expand_ = new QPushButton(QStringLiteral("Expand"), this);
  expand_->setObjectName(QStringLiteral("livePaintExpand"));
  expand_->setToolTip(QStringLiteral("Turn the fills, and the area under the Live Fill, into ordinary paths below the line art"));
  layout->addWidget(expand_);
  connect(expand_, &QPushButton::clicked, this, [this] {
    const auto result = editor_.paint_layers.expand_live_paint({group_});
    if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
  });
  hide();
}

std::size_t LivePaintFillControls::refresh() {
  const auto& selection = editor_.session.inspected_selection();
  const bool one = selection.ordered.size() == 1 && selection.primary &&
      live_paint(editor_.session.document(), *selection.primary);
  setVisible(one);
  if (!one) { group_ = {}; return 0; }
  group_ = *selection.primary;
  // Structure: the group and its fills; sampled colors refresh the same rows.
  std::vector<std::string> structure{group_.text()};
  for (const auto& fill : live_paint(editor_.session.document(), group_)->fills) structure.push_back(fill.id.text());
  // Rows survive value edits (a color drag must keep its control); adding or
  // removing a fill changes the structure and rebuilds them.
  if (!refresh_.update(editor_, {}, std::move(structure), true)) rebuild();
  return 1;
}

void LivePaintFillControls::rebuild() {
  for (auto* row : fill_rows_) row->deleteLater();
  fill_rows_.clear();
  const auto* paint = live_paint(editor_.session.document(), group_);
  if (!paint) return;
  int number = 0;
  for (const auto& fill : paint->fills) {
    auto* row = new QWidget(this);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    const auto group = group_;
    const auto property = core::live_paint_fill_color_property(fill.id);
    const auto preview = [this, group, property](core::Color color) {
      if (!gesture_ && !gesture_.begin("Edit Fill Color")) return;
      if (!gesture_.check(editor_.colors.edit_color_values({{{}, group, property, color}}, "Edit Fill Color"))) return;
      previewed_();
    };
    auto* color = new CompactAppearanceColorControl(QStringLiteral("Fill %1").arg(++number), false,
        {[this] { return bool(gesture_) || gesture_.begin("Edit Fill Color"); }, preview, [this] { gesture_.commit(); },
         [this] { gesture_.cancel(); }, {}, {}},
        row, core::Color{0, 0, 0, 255});
    color->setObjectName(QStringLiteral("livePaintFill%1").arg(number));
    color->setAccessibleName(QStringLiteral("Fill %1 color").arg(number));
    color->configureAnimation(editor_, [group, property] { return std::vector<core::AnimationPropertyAddress>{{group, property}}; },
        changed_, failed_);
    color->setSamplePreview([this, group, property, preview](core::Color sampled) {
      // Sampling replaces RGB; the fill keeps its own alpha.
      if (const auto* value = live_paint(editor_.session.document(), group))
        for (const auto& f : value->fills)
          if (core::live_paint_fill_color_property(f.id) == property) sampled.alpha = f.color.alpha;
      preview(sampled);
    });
    line->addWidget(color, 1);
    auto* remove = new QPushButton(QStringLiteral("Remove"), row);
    remove->setObjectName(QStringLiteral("livePaintRemove%1").arg(number));
    remove->setToolTip(QStringLiteral("Remove this fill; its face shows no color"));
    line->addWidget(remove);
    connect(remove, &QPushButton::clicked, this, [this, group, id = fill.id] {
      const auto result = editor_.paint_layers.remove_live_paint_fill(group, id);
      if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
    });
    refresh_.bind_sampled([this, color, group, id = fill.id] {
      if (const auto* value = live_paint(editor_.session.displayed_document(), group))
        for (const auto& f : value->fills)
          if (f.id == id) color->setColor(f.color);
    });
    rows_->addWidget(row);
    fill_rows_.push_back(row);
  }
}

}  // namespace vecto::ui::windows

#include "slice001_controls.hpp"

namespace vecto::ui::windows {
void ObjectTypePropertiesPanel::setup_live_paint_controls(QWidget* parent, QVBoxLayout* layout) {
  // Shown for Live Fill groups only: add_number hides fields no selection supports.
  add_number(layout, QStringLiteral("Gap Size"), core::kLivePaintGap, core::LivePaintIntent{}.gap, 0.0);
  if (!fields_.empty() && fields_.back().id == core::kLivePaintGap)
    fields_.back().control->editor()->setToolTip(QStringLiteral("Open line ends this close to another line close the area"));
  add_number(layout, QStringLiteral("Expand"), core::kLivePaintExpand, 0.0, 0.0);
  if (!fields_.empty() && fields_.back().id == core::kLivePaintExpand) {
    auto* field = fields_.back().control->editor();
    field->setDecimals(1);
    field->setToolTip(QStringLiteral("Grow the fills under the lines, hiding seams where no stroke covers them"));
  }
  live_paint_fills_ = new LivePaintFillControls(editor_, changed_, preview_, failed_, parent);
  layout->addWidget(live_paint_fills_);
}
}  // namespace vecto::ui::windows
