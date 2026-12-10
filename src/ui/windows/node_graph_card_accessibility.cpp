#include "node_graph_card_accessibility.hpp"
#include "node_graph_canvas.hpp"
#include "node_graph_card_schema.hpp"
#include <QtWidgets/QAccessibleWidget>
#include <map>

namespace vecto::ui::windows {
namespace {
using Key = std::pair<core::Uuid, std::string>;
struct KeyLess { bool operator()(const Key& a, const Key& b) const { return std::pair(a.first.text(), a.second) < std::pair(b.first.text(), b.second); } };
class AccessibleRow final : public QAccessibleInterface, public QAccessibleActionInterface {
 public:
  AccessibleRow(NodeGraphCanvas& canvas, Key key, QAccessibleInterface& parent)
      : canvas_(&canvas), key_(std::move(key)), parent_(&parent) {}
  const NodeGraphPaintedCard* card() const { const auto* c = canvas_ ? canvas_->nodeCard(key_.first) : nullptr; return c ? c->painted : nullptr; }
  const NodeGraphPaintedCard::Row* row() const { const auto* c = card(); return c ? c->row(key_.second) : nullptr; }
  const core::GraphSocketDefinition* socket() const {
    const auto* c = card(); if (!c || !c->socketRows()) return nullptr;
    const bool input = key_.second.starts_with("@input:");
    if (!input && !key_.second.starts_with("@output:")) return nullptr;
    const auto id = key_.second.substr(input ? 7 : 8);
    for (const auto& s : input ? c->socketRows()->inputs : c->socketRows()->outputs) if (s.id.text() == id) return &s;
    return nullptr;
  }
  bool isValid() const override { return card() && (row() || socket() || key_.second == "@profiles"); }
  QObject* object() const override { return nullptr; }
  QAccessibleInterface* parent() const override { return parent_; }
  QAccessibleInterface* child(int) const override { return nullptr; }
  int childCount() const override { return 0; }
  int indexOfChild(const QAccessibleInterface*) const override { return -1; }
  QAccessibleInterface* childAt(int, int) const override { return nullptr; }
  QString text(QAccessible::Text type) const override {
    const auto* c = card(); const auto* r = row(); if (!c) return {};
    if (const auto* s = socket()) {
      if (type == QAccessible::Name) return c->title() + " · " + (key_.second.starts_with("@input:") ? "Input · " : "Output · ") + QString::fromStdString(s->name);
      if (type == QAccessible::Description) return core::graph_has_target(c->node().kind) ?
          QString::fromStdString(s->id.text()) + "\n" + c->outputType(s->id.text()) : node_graph_socket_help(*s);
      return {};
    }
    if (type == QAccessible::Name) return c->title() + " · " + (r ? QString::fromStdString(node_graph_card_field_label(c->node(), r->spec)) : QString("Profile"));
    if (type == QAccessible::Value && r) return r->mixed ? QString::fromUtf8("—") : std::visit([](const auto& value) {
      return QString::fromStdString(core::graph_value_text(core::GraphValue{value}));
    }, r->value.value_or(r->spec.initial));
    return {};
  }
  void setText(QAccessible::Text, const QString&) override {}
  QRect rect() const override {
    const auto* c = card(); if (!c || !canvas_) return {};
    if (const auto* s = socket()) {
      std::optional<QPointF> point;
      if (key_.second.starts_with("@input:")) point = c->inputPosition(static_cast<std::size_t>(s - c->socketRows()->inputs.data()));
      else point = c->outputPosition(node_graph_output_socket(c->node(), *s));
      if (!point) return {};
      return QRect(canvas_->viewport()->mapToGlobal(canvas_->mapFromScene(*point)) - QPoint(6, 6), QSize(12, 12));
    }
    const auto* r = row(); const auto local = r ? r->rect : c->profileRect();
    const auto rect = canvas_->mapFromScene(c->mapRectToScene(local)).boundingRect();
    return QRect(canvas_->viewport()->mapToGlobal(rect.topLeft()), rect.size());
  }
  QAccessible::Role role() const override {
    const auto* r = row(); if (!r) return socket() ? QAccessible::StaticText : QAccessible::Graphic;
    if (r->spec.id == "@reference" || r->spec.id == "@track" || r->spec.id == "@outputs") return QAccessible::Grouping;
    if (!r->spec.choices.empty()) return QAccessible::ComboBox;
    if (std::holds_alternative<bool>(r->spec.initial)) return QAccessible::CheckBox;
    if (std::holds_alternative<std::string>(r->spec.initial)) return QAccessible::EditableText;
    if (std::holds_alternative<core::Color>(r->spec.initial)) return QAccessible::ColorChooser;
    return QAccessible::SpinBox;
  }
  QAccessible::State state() const override {
    QAccessible::State state; const auto* r = row(); state.invalid = !isValid();
    state.disabled = r && !r->enabled; state.invisible = r && !r->visible;
    if (socket()) state.invisible = rect().isEmpty();
    state.focusable = !socket() && !state.disabled && !state.invisible;
    state.focused = canvas_ && canvas_->nativeEditor() && canvas_->nativeEditor()->node() == key_.first &&
        canvas_->nativeEditor()->property() == key_.second && canvas_->nativeEditor()->pinned();
    return state;
  }
  void* interface_cast(QAccessible::InterfaceType type) override { return type == QAccessible::ActionInterface ? static_cast<QAccessibleActionInterface*>(this) : nullptr; }
  QStringList actionNames() const override { return socket() ? QStringList{} : QStringList{setFocusAction(), pressAction()}; }
  void doAction(const QString& action) override {
    if (canvas_ && !socket() && !state().disabled && (action == setFocusAction() || action == pressAction())) canvas_->activateNativeField(key_.first, key_.second);
  }
  QStringList keyBindingsForAction(const QString& action) const override { return action == setFocusAction() ? QStringList{"Tab"} : QStringList{}; }
 private:
  QPointer<NodeGraphCanvas> canvas_;
  Key key_;
  QAccessibleInterface* parent_;
};
class AccessibleCanvas final : public QAccessibleWidget {
 public:
  explicit AccessibleCanvas(NodeGraphCanvas& canvas) : QAccessibleWidget(&canvas, QAccessible::Pane), canvas_(canvas) {}
  std::vector<Key> keys() const {
    std::vector<Key> keys;
    for (auto* item : canvas_.scene()->items(Qt::AscendingOrder)) if (auto* card = dynamic_cast<NodeGraphPaintedCard*>(item)) {
      for (const auto& row : card->rows()) if (row.visible) keys.emplace_back(card->node().id, row.spec.id);
      if (card->socketRows()) {
        for (const auto& s : card->socketRows()->inputs) keys.emplace_back(card->node().id, "@input:" + s.id.text());
        for (const auto& s : card->socketRows()->outputs) keys.emplace_back(card->node().id, "@output:" + s.id.text());
      }
      if (!card->profileRect().isEmpty()) keys.emplace_back(card->node().id, "@profiles");
    }
    std::erase_if(rows_, [&](const auto& entry) { return std::ranges::find(keys, entry.first) == keys.end(); });
    return keys;
  }
  int childCount() const override { return int(keys().size()) + QAccessibleWidget::childCount(); }
  QAccessibleInterface* child(int index) const override {
    const auto list = keys(); if (index < 0) return nullptr;
    if (index >= int(list.size())) return QAccessibleWidget::child(index-int(list.size()));
    auto& row = rows_[list[index]];
    if (!row) row = std::make_unique<AccessibleRow>(canvas_, list[index], *const_cast<AccessibleCanvas*>(this));
    return row.get();
  }
  int indexOfChild(const QAccessibleInterface* target) const override {
    const auto count = childCount(); for (int i = 0; i < count; ++i) if (child(i) == target) return i; return -1;
  }
  QAccessibleInterface* childAt(int x, int y) const override {
    const auto count = childCount(); for (int i = 0; i < count; ++i) if (auto* c = child(i); c && c->rect().contains(x,y)) return c;
    return nullptr;
  }
 private:
  NodeGraphCanvas& canvas_;
  mutable std::map<Key, std::unique_ptr<AccessibleRow>, KeyLess> rows_;
};
QAccessibleInterface* factory(const QString&, QObject* object) {
  if (auto* canvas = dynamic_cast<NodeGraphCanvas*>(object)) return new AccessibleCanvas(*canvas);
  return nullptr;
}
}
void install_node_graph_card_accessibility(NodeGraphCanvas& canvas) {
  static const bool installed = [] { QAccessible::installFactory(factory); return true; }();
  (void)installed;
  // QWidget construction/name changes may have cached the base-view interface
  // before this derived canvas and its scene existed.
  if (auto* current = QAccessible::queryAccessibleInterface(&canvas); !dynamic_cast<AccessibleCanvas*>(current)) {
    if (current) QAccessible::deleteAccessibleInterface(QAccessible::uniqueId(current));
    QAccessible::registerAccessibleInterface(new AccessibleCanvas(canvas));
  }
}
}
