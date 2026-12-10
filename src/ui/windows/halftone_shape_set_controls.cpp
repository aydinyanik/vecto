#include "halftone_shape_set_controls.hpp"
#include "attribute_help.hpp"
#include "object_reference_picker.hpp"
#include "ui_icons.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/halftone_marks.hpp"
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <optional>

namespace vecto::ui::windows {
namespace {
// Replaces `from` with `to` in a list, keeping the list unique: a shape already
// listed elsewhere only drops the replaced entry.
HalftoneShapeSetControls::Shapes replaced(HalftoneShapeSetControls::Shapes shapes, const core::Uuid& from,
                                          const std::optional<core::Uuid>& to) {
  const auto found = std::ranges::find(shapes, from);
  if (found == shapes.end()) return shapes;
  if (!to || std::ranges::find(shapes, *to) != shapes.end()) {
    shapes.erase(found);
    return shapes;
  }
  *found = *to;
  return shapes;
}
} // namespace

HalftoneShapeSetControls::HalftoneShapeSetControls(core::EditorServices& editor,
    std::function<void(const Edit&)> apply, QWidget* parent)
    : editor_(editor), apply_(std::move(apply)) {
  root_ = new QWidget(parent);
  root_->setObjectName(QStringLiteral("HalftoneShapeSet"));
  auto* layout = new QVBoxLayout(root_);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  caption_ = new QLabel(QStringLiteral("Shape Set"), root_);
  caption_->setObjectName(QStringLiteral("HalftoneShapeSetCaption"));
  bind_attribute_help(caption_, QStringLiteral("effect.item.halftone.shapes"));
  layout->addWidget(caption_);
}

void HalftoneShapeSetControls::add_row(const core::Uuid& shape, std::size_t index) {
  auto* picker = make_object_reference_picker(editor_, rows_, QStringLiteral("halftone.shapes"),
      QStringLiteral("Shape %1").arg(index + 1), [this, shape](std::optional<core::Uuid> value) {
        apply_([shape, value](Shapes shapes) { return replaced(std::move(shapes), shape, value); });
      });
  picker->setReference(shape);
  bind_attribute_help(picker, QStringLiteral("effect.item.halftone.shapes"));
  auto* up = new QToolButton(rows_);
  up->setObjectName(QStringLiteral("HalftoneMoveShapeUp"));
  set_icon_button(up, u"arrow-up", QStringLiteral("Move Shape Up"), {16, 16});
  bind_attribute_help(up, QStringLiteral("effect.item.halftone.move_shape_up"));
  up->setEnabled(index > 0);
  QObject::connect(up, &QToolButton::clicked, rows_, [this, shape] {
    apply_([shape](Shapes shapes) {
      const auto found = std::ranges::find(shapes, shape);
      if (found != shapes.end() && found != shapes.begin()) std::iter_swap(found, found - 1);
      return shapes;
    });
  });
  auto* remove = new QToolButton(rows_);
  remove->setObjectName(QStringLiteral("HalftoneRemoveShape"));
  set_icon_button(remove, u"trash-2", QStringLiteral("Remove Shape"), {16, 16});
  bind_attribute_help(remove, QStringLiteral("effect.item.halftone.remove_shape"));
  QObject::connect(remove, &QToolButton::clicked, rows_, [this, shape] {
    apply_([shape](Shapes shapes) { return replaced(std::move(shapes), shape, std::nullopt); });
  });
  auto* row = new QWidget(rows_);
  auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  layout->addWidget(picker, 1);
  layout->addWidget(up);
  layout->addWidget(remove);
  rows_layout_->addWidget(row);
}

void HalftoneShapeSetControls::rebuild(const Shapes& shapes) {
  if (rows_) rows_->deleteLater();
  rows_ = new QWidget(root_);
  rows_->setObjectName(QStringLiteral("HalftoneShapeSetRows"));
  rows_layout_ = new QVBoxLayout(rows_);
  rows_layout_->setContentsMargins(0, 0, 0, 0);
  rows_layout_->setSpacing(5);
  for (std::size_t index = 0; index < shapes.size(); ++index) add_row(shapes[index], index);
  if (shapes.size() < core::kHalftoneMaxGlyphs) {
    auto* add = make_object_reference_picker(editor_, rows_, QStringLiteral("HalftoneAddShape"),
        QStringLiteral("Add Shape"), [this](std::optional<core::Uuid> value) {
          if (!value) return;
          const auto shape = *value;
          apply_([shape](Shapes shapes) {
            if (std::ranges::find(shapes, shape) == shapes.end()) shapes.push_back(shape);
            return shapes;
          });
        });
    add->setReference(std::nullopt);
    bind_attribute_help(add, QStringLiteral("effect.item.halftone.add_shape"));
    rows_layout_->addWidget(add);
  }
  root_->layout()->addWidget(rows_);
  shown_ = shapes;
  built_ = true;
}

void HalftoneShapeSetControls::refresh(const Shapes& first, bool mixed) {
  if (!built_ || first != shown_) rebuild(first);
  // A mixed selection shows the first FX's list; the caption marks it as mixed.
  caption_->setText(mixed ? QStringLiteral("Shape Set %1").arg(QChar(0x2014)) : QStringLiteral("Shape Set"));
  root_->setAccessibleDescription(mixed ? QStringLiteral("Selected Halftone FX use different Shape Sets")
                                        : QStringLiteral("%1 shapes").arg(first.size()));
}
} // namespace vecto::ui::windows
