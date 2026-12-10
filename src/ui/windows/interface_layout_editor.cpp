#include "interface_layout_editor.hpp"
#include "appearance_quick_control.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "ui_theme_colors.hpp"
#include "ui_icons.hpp"
#include "../numeric_field.hpp"
#include "../tablet_input.hpp"
#include <QtGui/QContextMenuEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QScrollArea>
#include <algorithm>
#include <iterator>

namespace vecto::ui::windows {
namespace {
QString text(const std::string& value) { return QString::fromStdString(value); }
QWidget* preview(const core::CustomProperty& property, QWidget* parent) {
  QWidget* result{};
  switch (property.type) {
    case core::CustomPropertyType::number: {
      auto* field = new NumericField(text(property.name), std::get<double>(property.neutral), parent);
      field->editor()->setRange(core::custom_property_minimum(property), core::custom_property_maximum(property));
      field->editor()->setScrubRange(property.minimum, property.maximum);
      field->editor()->setDecimals(int(property.decimals));
      field->editor()->setValue(std::get<double>(property.neutral));
      result = field;
      break;
    }
    case core::CustomPropertyType::boolean: {
      auto* field = new QCheckBox(text(property.name), parent);
      field->setChecked(std::get<bool>(property.neutral));
      result = field;
      break;
    }
    case core::CustomPropertyType::choice: {
      result = new QWidget(parent);
      auto* row = new QHBoxLayout(result);
      row->setContentsMargins(0, 0, 0, 0);
      row->addWidget(new QLabel(text(property.name), result));
      auto* field = new QComboBox(result);
      for (const auto& option : property.options) field->addItem(text(option));
      field->setCurrentText(text(std::get<std::string>(property.neutral)));
      row->addWidget(field, 1);
      break;
    }
    case core::CustomPropertyType::path: {
      result = new QWidget(parent);
      auto* row = new QHBoxLayout(result);
      row->setContentsMargins(0, 0, 0, 0);
      row->addWidget(new QLabel(text(property.name), result));
      auto* field = new QLineEdit(text(std::get<std::string>(property.neutral)), result);
      field->setReadOnly(true);
      row->addWidget(field, 1);
      break;
    }
    case core::CustomPropertyType::color: {
      result = new QWidget(parent);
      auto* row = new QHBoxLayout(result);
      row->setContentsMargins(0, 0, 0, 0);
      row->addWidget(new QLabel(text(property.name), result));
      auto* field = new AppearanceColorSampler(false, {}, result);
      field->setColor(std::get<core::Color>(property.neutral));
      field->setMinimumSize(50, 30);
      row->addWidget(field, 1);
      break;
    }
  }
  result->setAttribute(Qt::WA_TransparentForMouseEvents);
  result->setStyleSheet(QStringLiteral("QWidget{background:transparent;}"));
  result->setFocusPolicy(Qt::NoFocus);
  for (auto* child : result->findChildren<QWidget*>()) child->setFocusPolicy(Qt::NoFocus);
  result->setAccessibleName(text(property.name));
  return result;
}
}  // namespace

InterfaceLayoutEditor::InterfaceLayoutEditor(QWidget* parent) : QWidget(parent) {
  setObjectName(QStringLiteral("InterfaceLayoutEditor"));
  setAccessibleName(QStringLiteral("Controls layout"));
  setFocusPolicy(Qt::StrongFocus);
  setMouseTracking(true);
  setMinimumWidth(180);
  bind_attribute_help(this, QStringLiteral("library.setup_preset.interface"));
  TabletInput::enable_mouse_capture(*this);
}

bool InterfaceLayoutEditor::selected_group() const {
  return selected_ && std::ranges::any_of(controls_.groups, [&](const auto& group) { return group.id == *selected_; });
}

void InterfaceLayoutEditor::set_controls(application::SetupInterface controls) {
  controls_ = std::move(controls);
  selected_ = controls_.widgets.empty() ? std::nullopt : std::optional(controls_.widgets.front().property.id);
  normalize_rows();
  rebuild();
}

void InterfaceLayoutEditor::select(std::optional<core::Uuid> id) {
  if (selected_ == id) return;
  selected_ = std::move(id);
  update();
  if (changed_selection) changed_selection();
}

void InterfaceLayoutEditor::normalize_rows() {
  // Keep ungrouped runs where authored; gather each group's controls at its first
  // occurrence rather than moving every loose control to the top.
  std::vector<application::SetupWidget> ordered;
  std::vector<core::Uuid> groups;
  for (const auto& widget : controls_.widgets) {
    if (!widget.property.group) { ordered.push_back(widget); continue; }
    if (std::ranges::find(groups, *widget.property.group) != groups.end()) continue;
    groups.push_back(*widget.property.group);
    for (const auto& member : controls_.widgets)
      if (member.property.group == widget.property.group) ordered.push_back(member);
  }
  controls_.widgets = std::move(ordered);
  for (std::size_t i = 0; i < controls_.widgets.size(); ++i) {
    auto& property = controls_.widgets[i].property;
    if (!property.row) continue;
    if (i + 1 < controls_.widgets.size()) {
      auto& next = controls_.widgets[i + 1].property;
      if (next.row == property.row && next.group == property.group) { ++i; continue; }
    }
    property.row.reset();
  }
}

void InterfaceLayoutEditor::rebuild() {
  for (auto& card : cards_) delete card.preview;
  cards_.clear();
  std::vector<core::Uuid> placed;
  for (const auto& widget : controls_.widgets) {
    if (widget.property.group && std::ranges::find(placed, *widget.property.group) == placed.end()) {
      cards_.push_back({*widget.property.group, true, {}, nullptr});
      placed.push_back(*widget.property.group);
    }
    cards_.push_back({widget.property.id, false, {}, preview(widget.property, this)});
    cards_.back().preview->show();
  }
  for (const auto& group : controls_.groups) {
    if (std::ranges::find(placed, group.id) == placed.end()) cards_.push_back({group.id, true, {}, nullptr});
  }
  arrange();
}

void InterfaceLayoutEditor::arrange() {
  constexpr int margin = 8, gap = 6, height = 48;
  int y = margin;
  const int available = std::max(100, width() - 2 * margin);
  for (std::size_t i = 0; i < cards_.size(); ++i) {
    auto& card = cards_[i];
    if (card.group) {
      card.rect = {margin, y, available, 34};
      y += 40;
      continue;
    }
    const auto widget = std::ranges::find(controls_.widgets, card.id, [](const auto& value) { return value.property.id; });
    const int indent = widget != controls_.widgets.end() && widget->property.group ? 16 : 0;
    const int row_width = available - indent;
    bool pair = false;
    if (widget != controls_.widgets.end() && widget->property.row && i + 1 < cards_.size() && !cards_[i + 1].group) {
      const auto next = std::ranges::find(controls_.widgets, cards_[i + 1].id, [](const auto& value) { return value.property.id; });
      pair = next != controls_.widgets.end() && next->property.row == widget->property.row && row_width >= 420;
    }
    const int card_width = pair ? (row_width - gap) / 2 : row_width;
    card.rect = {margin + indent, y, card_width, height};
    card.preview->setGeometry(card.rect.adjusted(18, 7, -7, -7));
    if (pair) {
      auto& next = cards_[++i];
      next.rect = {margin + indent + card_width + gap, y, row_width - card_width - gap, height};
      next.preview->setGeometry(next.rect.adjusted(18, 7, -7, -7));
    }
    y += height + gap;
  }
  setMinimumHeight(std::max(150, y + 40));
  updateGeometry();
  update();
}

void InterfaceLayoutEditor::resizeEvent(QResizeEvent* event) { QWidget::resizeEvent(event); arrange(); }

void InterfaceLayoutEditor::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  // Match Object Manager branches: a one-pixel themed stem ending at the last child.
  painter.setPen(QPen(theme_color(QColor("#41443F"), this), 1));
  const Card* group_header = nullptr;
  int previous_y = 0;
  for (const auto& card : cards_) {
    if (card.group) {
      group_header = &card;
      previous_y = card.rect.bottom() + 1;
      continue;
    }
    const auto widget = std::ranges::find(controls_.widgets, card.id,
        [](const auto& value) { return value.property.id; });
    if (!group_header || widget == controls_.widgets.end() ||
        widget->property.group != group_header->id) continue;
    const int y = card.rect.center().y();
    if (y == previous_y) continue;  // Paired controls share one branch.
    const int x = group_header->rect.left() + 9;
    painter.drawLine(x, previous_y, x, y);
    painter.drawLine(x, y, card.rect.left() - 3, y);
    previous_y = y;
  }
  painter.setRenderHint(QPainter::Antialiasing);
  const auto grip = ui_icon_pixmap(QStringLiteral("grip-vertical"), {14, 18},
      theme_color(QColor("#adadad"), this).name().toUtf8(), devicePixelRatioF());
  const qreal card_radius = ui_corner_radius(4, this);
  for (const auto& card : cards_) {
    const bool selected = selected_ == card.id;
    painter.setBrush(theme_color(QColor("#191A18"), this));
    painter.setPen(selected ? QPen(theme_color(QColor("#727272"), this), 1) : QPen(Qt::NoPen));
    painter.drawRoundedRect(card.rect.adjusted(0, 0, -1, -1), card_radius, card_radius);
    painter.setPen(theme_color(QColor("#adadad"), this));
    painter.drawPixmap(QRect(card.rect.left() + 2, card.rect.center().y() - 9, 14, 18), grip);
    if (card.group) {
      const auto group = std::ranges::find(controls_.groups, card.id, &core::CustomPropertyGroup::id);
      if (group != controls_.groups.end())
        painter.drawText(card.rect.adjusted(23, 0, -4, 0), Qt::AlignVCenter, text(group->title));
    }
  }
  if (dragging_) {
    painter.setPen(QPen(palette().color(QPalette::Highlight), 2));
    auto fill = palette().color(QPalette::Highlight); fill.setAlpha(45);
    painter.setBrush(fill);
    const qreal marker_radius = ui_corner_radius(3, this);
    painter.drawRoundedRect(drop_.marker, marker_radius, marker_radius);
  }
}

const InterfaceLayoutEditor::Card* InterfaceLayoutEditor::card_at(QPoint point) const {
  for (const auto& card : cards_) if (card.rect.contains(point)) return &card;
  return nullptr;
}

InterfaceLayoutEditor::Drop InterfaceLayoutEditor::drop_at(QPoint point) const {
  const auto* target = card_at(point);
  if (!target) {
    for (const auto& card : cards_) {
      if (point.y() < card.rect.top()) return {card.id, Placement::before, {8, card.rect.top() - 3, width() - 16, 3}};
    }
    const int y = cards_.empty() ? 8 : cards_.back().rect.bottom() + 3;
    return {std::nullopt, Placement::end, {8, y, width() - 16, 3}};
  }
  const auto rect = target->rect;
  if (selected_group())
    return {target->id, point.y() < rect.center().y() ? Placement::before : Placement::after,
            {8, point.y() < rect.center().y() ? rect.top() - 2 : rect.bottom() + 2, width() - 16, 3}};
  if (target->group) {
    if (point.y() < rect.top() + 7) return {target->id, Placement::before, {8, rect.top() - 2, width() - 16, 3}};
    return {target->id, Placement::inside, rect.adjusted(1, 1, -1, -1)};
  }
  if (point.y() < rect.top() + 12) return {target->id, Placement::before, {rect.left(), rect.top() - 2, rect.width(), 3}};
  if (point.y() > rect.bottom() - 12) return {target->id, Placement::after, {rect.left(), rect.bottom() + 2, rect.width(), 3}};
  const bool left = point.x() < rect.center().x();
  return {target->id, left ? Placement::left : Placement::right,
          {left ? rect.left() : rect.center().x(), rect.top(), rect.width() / 2, rect.height()}};
}

void InterfaceLayoutEditor::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton || TabletInput::parked_pointer(*event)) return;
  setFocus(Qt::MouseFocusReason);
  const auto* card = card_at(event->position().toPoint());
  select(card ? std::optional(card->id) : std::nullopt);
  pressed_ = event->position().toPoint();
  pressed_active_ = card != nullptr;
  event->accept();
}

void InterfaceLayoutEditor::mouseMoveEvent(QMouseEvent* event) {
  if (!pressed_active_ || TabletInput::parked_pointer(*event)) return;
  if (!dragging_ && (event->position().toPoint() - pressed_).manhattanLength() >= QApplication::startDragDistance()) {
    dragging_ = true;
    if (isVisible()) grabMouse();
  }
  if (dragging_) {
    drop_ = drop_at(event->position().toPoint());
    // Scroll the owning surface while dragging near its edges.
    for (auto* ancestor = parentWidget(); ancestor; ancestor = ancestor->parentWidget()) {
      if (auto* scroll = qobject_cast<QScrollArea*>(ancestor)) {
        scroll->ensureVisible(event->position().toPoint().x(), event->position().toPoint().y(), 20, 35);
        break;
      }
    }
    update();
  }
  event->accept();
}

void InterfaceLayoutEditor::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) return;
  pressed_active_ = false;
  if (dragging_) {
    dragging_ = false;
    if (mouseGrabber() == this) releaseMouse();
    apply_drop(drop_at(event->position().toPoint()));
    update();
  }
  event->accept();
}

void InterfaceLayoutEditor::changed() {
  normalize_rows();
  rebuild();
  if (layout_changed) layout_changed();
}

void InterfaceLayoutEditor::apply_drop(const Drop& drop) {
  if (!selected_ || drop.target == selected_) return;
  if (selected_group()) {
    if (drop.target && std::ranges::any_of(controls_.widgets, [&](const auto& widget) {
          return widget.property.id == *drop.target && widget.property.group == selected_;
        })) return;
    const auto from = std::ranges::find(controls_.groups, *selected_, &core::CustomPropertyGroup::id);
    auto group = *from;
    controls_.groups.erase(from);
    auto target_id = drop.target;
    if (target_id) {
      const auto widget = std::ranges::find(controls_.widgets, *target_id, [](const auto& value) { return value.property.id; });
      if (widget != controls_.widgets.end()) target_id = widget->property.group;
    }
    auto to = target_id ? std::ranges::find(controls_.groups, *target_id, &core::CustomPropertyGroup::id) : controls_.groups.end();
    if (to != controls_.groups.end() && drop.placement == Placement::after) ++to;
    controls_.groups.insert(to, std::move(group));
    std::vector<application::SetupWidget> members;
    for (const auto& widget : controls_.widgets)
      if (widget.property.group == selected_) members.push_back(widget);
    std::erase_if(controls_.widgets, [&](const auto& widget) { return widget.property.group == selected_; });
    auto position = controls_.widgets.end();
    if (drop.target) {
      position = std::ranges::find_if(controls_.widgets, [&](const auto& widget) {
        return widget.property.id == *drop.target || (target_id && widget.property.group == target_id);
      });
      if (drop.placement == Placement::after && position != controls_.widgets.end()) {
        const auto group_id = position->property.group;
        ++position;
        if (group_id) while (position != controls_.widgets.end() && position->property.group == group_id) ++position;
      }
    }
    controls_.widgets.insert(position, members.begin(), members.end());
    changed();
    return;
  }
  auto& widgets = controls_.widgets;
  const auto from = std::ranges::find(widgets, *selected_, [](const auto& value) { return value.property.id; });
  if (from == widgets.end()) return;
  auto moving = *from;
  const auto destination = drop.target ? std::ranges::find(widgets, *drop.target, [](const auto& value) { return value.property.id; }) : widgets.end();
  const bool pair = drop.placement == Placement::left || drop.placement == Placement::right;
  if (pair && destination != widgets.end() && destination->property.row) {
    const auto row = destination->property.row;
    const auto count = std::ranges::count_if(widgets, [&](const auto& value) {
      return value.property.row == row && value.property.id != moving.property.id;
    });
    if (count >= 2) return;
  }
  widgets.erase(from);
  moving.property.row.reset();
  auto to = drop.target ? std::ranges::find(widgets, *drop.target, [](const auto& value) { return value.property.id; }) : widgets.end();
  if (to != widgets.end()) {
    moving.property.group = to->property.group;
    if (pair) {
      to->property.row = core::make_uuid_v7();
      moving.property.row = to->property.row;
    }
    if (drop.placement == Placement::after || drop.placement == Placement::right) ++to;
  } else if (drop.target && std::ranges::any_of(controls_.groups, [&](const auto& group) { return group.id == *drop.target; })) {
    moving.property.group = drop.placement == Placement::inside ? drop.target : std::nullopt;
    to = std::ranges::find_if(widgets, [&](const auto& value) { return value.property.group == drop.target; });
    if (drop.placement == Placement::inside || drop.placement == Placement::after)
      while (to != widgets.end() && to->property.group == drop.target) ++to;
  } else {
    moving.property.group.reset();
    to = widgets.end();
  }
  widgets.insert(to, std::move(moving));
  changed();
}

void InterfaceLayoutEditor::add_widget(application::SetupWidget widget) {
  if (selected_group()) widget.property.group = selected_;
  else if (selected_) {
    const auto found = std::ranges::find(controls_.widgets, *selected_, [](const auto& value) { return value.property.id; });
    if (found != controls_.widgets.end()) widget.property.group = found->property.group;
  }
  const auto id = widget.property.id;
  controls_.widgets.push_back(std::move(widget));
  changed();
  select(id);
}

void InterfaceLayoutEditor::add_group(core::CustomPropertyGroup group) {
  const auto id = group.id;
  controls_.groups.push_back(std::move(group));
  changed();
  select(id);
}

void InterfaceLayoutEditor::update_widget(application::SetupWidget widget) {
  const auto found = std::ranges::find(controls_.widgets, widget.property.id, [](const auto& value) { return value.property.id; });
  if (found == controls_.widgets.end()) return;
  *found = std::move(widget);
  rebuild();
}

void InterfaceLayoutEditor::update_group(core::CustomPropertyGroup group) {
  const auto found = std::ranges::find(controls_.groups, group.id, &core::CustomPropertyGroup::id);
  if (found == controls_.groups.end()) return;
  *found = std::move(group);
  rebuild();
}

void InterfaceLayoutEditor::remove_selected() {
  if (!selected_) return;
  if (selected_group()) {
    std::erase_if(controls_.groups, [&](const auto& group) { return group.id == *selected_; });
    for (auto& widget : controls_.widgets) if (widget.property.group == selected_) widget.property.group.reset();
  } else std::erase_if(controls_.widgets, [&](const auto& widget) { return widget.property.id == *selected_; });
  select(std::nullopt);
  changed();
}

void InterfaceLayoutEditor::move_selected(int direction) {
  if (!selected_) return;
  const auto found = std::ranges::find(cards_, *selected_, &Card::id);
  if (found == cards_.end()) return;
  auto index = std::distance(cards_.begin(), found) + direction;
  while (index >= 0 && index < std::ssize(cards_)) {
    const auto& target = cards_[std::size_t(index)];
    if (!selected_group() || target.group) {
      apply_drop({target.id, direction < 0 ? Placement::before : Placement::after, {}});
      return;
    }
    index += direction;
  }
}

void InterfaceLayoutEditor::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape && dragging_) {
    dragging_ = pressed_active_ = false;
    if (mouseGrabber() == this) releaseMouse();
    update(); event->accept();
  } else if (event->key() == Qt::Key_Delete) { remove_selected(); event->accept(); }
  else if (event->key() == Qt::Key_Up && event->modifiers().testFlag(Qt::AltModifier)) { move_selected(-1); event->accept(); }
  else if (event->key() == Qt::Key_Down && event->modifiers().testFlag(Qt::AltModifier)) { move_selected(1); event->accept(); }
  else if (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) {
    if (!cards_.empty()) {
      const auto found = selected_ ? std::ranges::find(cards_, *selected_, &Card::id) : cards_.end();
      const auto old = found == cards_.end() ? std::ptrdiff_t(-1) : std::distance(cards_.begin(), found);
      const auto index = std::clamp(old + (event->key() == Qt::Key_Up ? -1 : 1), std::ptrdiff_t{}, std::ssize(cards_) - 1);
      select(cards_[std::size_t(index)].id);
    }
    event->accept();
  }
  else QWidget::keyPressEvent(event);
}

void InterfaceLayoutEditor::contextMenuEvent(QContextMenuEvent* event) {
  if (const auto* card = card_at(event->pos())) select(card->id);
  if (!selected_) return;
  QMenu menu(this);
  menu.setToolTipsVisible(true);
  menu.addAction(QStringLiteral("Move Up"), this, [this] { move_selected(-1); })
      ->setToolTip(attribute_tooltip(QStringLiteral("library.setup_preset.move_up")));
  menu.addAction(QStringLiteral("Move Down"), this, [this] { move_selected(1); })
      ->setToolTip(attribute_tooltip(QStringLiteral("library.setup_preset.move_down")));
  if (!selected_group()) {
    const auto found = std::ranges::find(cards_, *selected_, &Card::id);
    if (found != cards_.begin() && found != cards_.end() && !std::prev(found)->group) {
      const auto previous = std::prev(found)->id;
      menu.addAction(QStringLiteral("Share Row with Previous"), this,
                     [this, previous] { apply_drop({previous, Placement::right, {}}); })
          ->setToolTip(attribute_tooltip(QStringLiteral("library.setup_preset.share_row")));
    }
    menu.addAction(QStringLiteral("Use Separate Row"), this, [this] {
      const auto widget = std::ranges::find(controls_.widgets, *selected_, [](const auto& value) { return value.property.id; });
      if (widget != controls_.widgets.end()) { widget->property.row.reset(); changed(); }
    })->setToolTip(attribute_tooltip(QStringLiteral("library.setup_preset.separate_row")));
  }
  menu.addAction(QStringLiteral("Remove"), this, [this] { remove_selected(); })
      ->setToolTip(attribute_tooltip(QStringLiteral("library.setup_preset.remove")));
  menu.exec(event->globalPos());
}
}  // namespace vecto::ui::windows
