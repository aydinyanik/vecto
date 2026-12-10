#pragma once
#include "property_reset.hpp"
#include "attribute_help.hpp"
#include "../field_menu_command.hpp"
#include <QtWidgets/QMenu>
#include <QtCore/QPointer>
#include "../system_cursor.hpp"
#include "../tablet_input.hpp"

#include "ui_icons.hpp"
#include "vecto/core/document_primitives.hpp"

#include <QtCore/QMimeData>
#include <QtGui/QCursor>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QTabletEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QTreeView>
#include <QtWidgets/QWidget>

#include <functional>
#include <optional>
#include <type_traits>
#include <utility>

namespace vecto::ui::windows {

using ObjectReferenceSample = std::function<std::optional<core::Uuid>(QPoint)>;
void set_object_reference_canvas_picker(QWidget* scope, ObjectReferenceSample sample);
// Consume the cancelling right click, including the following context-menu event.
void suppress_reference_cancel_click();
std::optional<core::Uuid> object_reference_at_canvas(QWidget* field, QPoint global);
// Double-clicking a reference field's object name selects that object in the Object
// Manager and inspector. The window installs the selector; fields only request it.
using ObjectReferenceSelect = std::function<void(const core::Uuid&)>;
void set_object_reference_selector(QWidget* scope, ObjectReferenceSelect select);
void select_referenced_object(QWidget* field, const core::Uuid& id);

inline constexpr auto kObjectReferenceMime =
    "application/x-vecto-object-reference";

std::optional<core::Uuid> object_reference_from_mime(
    const QMimeData* mime);

// Every object of an Object Manager drag (one or several rows), in row order.
inline constexpr auto kObjectReferencesMime = "application/x-vecto-object-references";
// Every artboard row of an Object Manager drag, in row order (Storyboard drops).
inline constexpr auto kArtboardsMime = "application/x-vecto-artboards";
std::vector<core::Uuid> object_references_from_mime(const QMimeData* mime);

// An Object Manager tag drag: the tag (a physics tag is its owner object), its kind
// ("style", "constraint", "physics" or "graph") and the source document. An FX row drag
// (kEffectReferenceMime) is kind "effect" and names the object row it sits under.
inline constexpr auto kOwnerTagMime = "application/x-vecto-owner-tag";
inline constexpr auto kEffectReferenceMime = "application/x-vecto-effect-reference";
struct OwnerTagDrag final {
  core::Uuid id;
  QString kind;
  core::Uuid document;
  core::Uuid owner;
  std::vector<core::Uuid> more;  // further items of a multi-row drag (Tracks list rows, comma-separated ids)
};
std::optional<OwnerTagDrag> owner_tag_from_mime(const QMimeData* mime);

// A document-reference field with Object Manager drag/drop and an eyedropper
// mode. The widget stores presentation only; edits are committed by callbacks.
template<class Reference>
class TypedReferencePicker final : public QWidget {
 public:
  struct Callbacks final {
    std::function<void(std::optional<Reference>)> changed;
    std::function<QString(const Reference&)> display_name;
    std::function<std::optional<Reference>(QPoint)> object_at_global;
    std::function<std::optional<Reference>(const QMimeData*)> from_mime;
    std::function<std::optional<Reference>(const QModelIndex&)> from_tree;
  };

  explicit TypedReferencePicker(Callbacks callbacks, QWidget* parent = nullptr)
      : QWidget(parent), callbacks_(std::move(callbacks)) {
    setAcceptDrops(true);
    setObjectName(QStringLiteral("SdfObjectReferencePicker"));
    // Owners may rename the picker; this marker keeps its own background clear.
    setProperty("referencePicker", true);
    setAccessibleName(QStringLiteral("SDF source object"));
    setAccessibleDescription(QStringLiteral(
        "Drop an Object Manager row or activate the picker and choose any nested object; clear uses self"));
    setStyleSheet(styleRules());
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(5);
    value_ = new QLabel(QStringLiteral("Self"), this);
    value_->setObjectName(QStringLiteral("SdfObjectReferenceValue"));
    value_->setFrameShape(QFrame::StyledPanel);
    value_->setMinimumHeight(32);
    value_->setMinimumWidth(0);
    value_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    value_->setTextInteractionFlags(Qt::NoTextInteraction);
    layout->addWidget(value_, 1);
    pick_ = new QToolButton(this);
    pick_->setCheckable(true);
    set_icon_button(pick_, u"pipette",
                    QStringLiteral("Pick source from canvas or Object Manager"), {16, 16});
    pick_->setObjectName(QStringLiteral("SdfObjectReferenceSample"));
    pick_->setAccessibleName(QStringLiteral("Pick SDF source object"));
    pick_->installEventFilter(this);
    // Keep a pen drag on the sampler while it crosses onto the native canvas surface.
    TabletInput::enable_mouse_capture(*pick_);
    clear_ = new QToolButton(this);
    set_icon_button(clear_, u"x", QStringLiteral("Clear source and use self"), {16, 16});
    clear_->setObjectName(QStringLiteral("SdfObjectReferenceClear"));
    clear_->setAccessibleName(QStringLiteral("Use fill object as SDF source"));
    layout->addWidget(pick_); layout->addWidget(clear_);
    connect(pick_, &QToolButton::clicked, this, [this](bool checked) { setPicking(checked); });
    connect(clear_, &QToolButton::clicked, this, [this] {
      editValue(std::nullopt);
    });
    setDefaultValue(std::nullopt);
  }

  static QString styleRules() {
    return QStringLiteral(
        "QWidget[referencePicker=\"true\"]{background:transparent;}"
        "QLabel#SdfObjectReferenceValue{background:#191A18;color:#CCCCCC;"
        "border:1px solid #3A3A3A;border-radius:6px;padding:4px 7px;}"
        "QToolButton#SdfObjectReferenceSample,QToolButton#SdfObjectReferenceClear,QToolButton#SdfObjectReferenceCreate{"
        "background:#191A18;color:#D9DBD4;border:1px solid #3A3A3A;"
        "border-radius:6px;padding:4px;}"
        "QToolButton#SdfObjectReferenceSample:hover,QToolButton#SdfObjectReferenceClear:hover,"
        "QToolButton#SdfObjectReferenceCreate:hover{"
        "background:#30302D;border-color:#555650;}"
        "QToolButton#SdfObjectReferenceSample:pressed,"
        "QToolButton#SdfObjectReferenceSample:checked,"
        "QToolButton#SdfObjectReferenceClear:pressed,QToolButton#SdfObjectReferenceCreate:pressed{"
        "background:#3B3027;}"
        "QToolButton#SdfObjectReferenceSample:disabled,"
        "QToolButton#SdfObjectReferenceClear:disabled,QToolButton#SdfObjectReferenceCreate:disabled{"
        "background:#1D1E1C;color:#5F615C;border-color:#2B2C29;}");
  }

  void setDefaultValue(std::optional<Reference> value) {
    const auto submit = [self = QPointer<TypedReferencePicker>(this)](const auto& next) {
      if (self) self->editValue(next);
    };
    bind_property_default(this, value, submit);
    bind_property_default(value_, value, submit);
    bind_property_default(pick_, value, submit);
  }
  void editValue(std::optional<Reference> value) {
    setPicking(false);
    const auto changed = callbacks_.changed;
    if (changed) changed(std::move(value));
  }

  ~TypedReferencePicker() override { setPicking(false); }

  // Observes the sampler arming and disarming (e.g. a canvas mode that shows pickable items).
  // Resource providers reuse the reference row with a bounded choice menu instead of canvas sampling.
  using Choices = std::vector<std::pair<QString, std::optional<Reference>>>;
  void setChoices(std::function<Choices()> provider) { choices_ = std::move(provider); }
  // Bind the reference's catalog help to every interactive part, including a
  // Create button added later. Do not recursively bind transient popup widgets.
  void setAttributeHelp(QString property) {
    help_property_ = std::move(property);
    for (QWidget* field : {static_cast<QWidget*>(this), static_cast<QWidget*>(value_),
                          static_cast<QWidget*>(pick_), static_cast<QWidget*>(clear_),
                          static_cast<QWidget*>(create_)})
      bind_attribute_help(field, help_property_);
  }
  void setPickingChanged(std::function<void(bool)> changed) { picking_changed_ = std::move(changed); }
  // Arms (or keeps armed) the sampler, e.g. after a dropped container still needs a pick inside it.
  void arm() { setPicking(true); }
  Qt::KeyboardModifiers samplingModifiers() const { return sampling_modifiers_; }
  void setPreview(std::function<void(std::optional<Reference>)> preview) { preview_ = std::move(preview); }

  // An optional Create button before the pick button: `create` makes a new object and
  // assigns it through the owner's own command (the picker holds no document state).
  void setCreate(std::function<void()> create, const QString& hint) {
    if (!create_) {
      create_ = new QToolButton(this);
      create_->setObjectName(QStringLiteral("SdfObjectReferenceCreate"));
      static_cast<QHBoxLayout*>(layout())->insertWidget(1, create_);
      connect(create_, &QToolButton::clicked, this, [this] {
        setPicking(false);
        if (create_action_) create_action_();
      });
    }
    set_icon_button(create_, u"plus", hint, {16, 16});
    create_->setAccessibleName(hint);
    if (!help_property_.isEmpty()) bind_attribute_help(create_, help_property_);
    create_action_ = std::move(create);
  }

  void setLabels(QString name, QString empty, QString pick_hint, QString clear_hint) {
    empty_label_ = std::move(empty); pick_hint_ = std::move(pick_hint);
    clear_hint_ = std::move(clear_hint);
    setAccessibleName(name); value_->setAccessibleName(name);
    pick_->setAccessibleName(QStringLiteral("Pick ") + name);
    clear_->setAccessibleName(clear_hint_); clear_->setToolTip(clear_hint_);
    pick_->setToolTip(pick_hint_); setAccessibleDescription(pick_hint_);
    setReference(reference_);
  }

  void setMixed(bool mixed) {
    setProperty("vectoMixed", mixed);
    clear_->setEnabled(mixed || reference_.has_value() || clear_when_empty_);
    if (mixed) { value_->setText(QString(QChar(0x2014))); value_->setToolTip(QStringLiteral("Mixed object references")); }
  }

  // List-entry pickers can dismiss an unassigned draft via their clear callback.
  void setClearWhenEmpty(bool enabled) {
    clear_when_empty_ = enabled;
    clear_->setEnabled(reference_.has_value() || clear_when_empty_);
  }

  void setReference(std::optional<Reference> reference) {
    reference_ = std::move(reference);
    QString text = empty_label_;
    if (reference_) {
      text = callbacks_.display_name ? callbacks_.display_name(*reference_) : QString{};
      if constexpr (std::is_same_v<Reference, core::Uuid>)
        if (text.isEmpty()) text = QString::fromStdString(reference_->text());
    }
    value_->setText(text);
    QString hint = clear_hint_;
    if (reference_) {
      hint = QStringLiteral("Referenced object: %1").arg(text);
      if (referencedObject(*reference_)) hint += QStringLiteral("\nDouble-click to select it");
    }
    value_->setToolTip(hint);
    clear_->setEnabled(reference_.has_value() || clear_when_empty_);
  }

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (watched == pick_ && choices_) return QWidget::eventFilter(watched,event);
    if (watched == pick_) {
      if (event->type() == QEvent::MouseButtonPress) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() != Qt::LeftButton) return false;
        pick_was_armed_ = picking_;
        pick_dragging_ = false;
        pick_press_ = mouse->globalPosition().toPoint();
        if (!picking_) setPicking(true);
        pick_->grabMouse(system_cursor(Qt::CrossCursor));
        return true;
      }
      if (event->type() == QEvent::MouseMove && pick_->mouseGrabber() == pick_) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        pick_dragging_ = pick_dragging_ ||
            (mouse->globalPosition().toPoint() - pick_press_).manhattanLength() >=
                QApplication::startDragDistance();
        return true;
      }
      if (event->type() == QEvent::MouseButtonRelease && pick_->mouseGrabber() == pick_) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        pick_->releaseMouse();
        const bool dragged = std::exchange(pick_dragging_, false);
        if (dragged) {
          sampling_modifiers_ = mouse->modifiers();
          commitReference(referenceAt(mouse->globalPosition().toPoint()));
        } else if (pick_was_armed_) {
          setPicking(false);
        }
        return true;
      }
    }
    if (!picking_) return false;
    if (preview_ && (event->type() == QEvent::MouseMove || event->type() == QEvent::TabletMove)) {
      const auto global = event->type() == QEvent::MouseMove
          ? static_cast<QMouseEvent*>(event)->globalPosition().toPoint()
          : static_cast<QTabletEvent*>(event)->globalPosition().toPoint();
      sampling_modifiers_ = event->type() == QEvent::MouseMove
          ? static_cast<QMouseEvent*>(event)->modifiers() : static_cast<QTabletEvent*>(event)->modifiers();
      preview_reference_ = referenceAt(global);
      preview_(preview_reference_);
    }
    if (preview_ && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)) {
      const auto* key = static_cast<QKeyEvent*>(event);
      sampling_modifiers_ = key->modifiers();
      if (key->key() == Qt::Key_Control) {
        sampling_modifiers_.setFlag(Qt::ControlModifier, event->type() == QEvent::KeyPress);
        preview_(preview_reference_);
        return true;
      }
    }
    if (event->type() == QEvent::KeyPress) {
      const auto* key = static_cast<QKeyEvent*>(event);
      if (key->key() == Qt::Key_Escape) {
        setPicking(false);
        return true;
      }
      if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
        for (auto* cursor = QApplication::focusWidget(); cursor; cursor = cursor->parentWidget())
          if (auto* tree = qobject_cast<QTreeView*>(cursor);
              tree && tree->objectName() == QStringLiteral("objectManagerRows")) {
            commitReference(treeReference(tree->currentIndex()));
            return true;
          }
      }
    }
    // Resolve on press. The appearance popover also watches outside presses and
    // would otherwise hide before an Object Manager release reaches this picker.
    // A pen resolves on its tablet press: the canvas accepts those in some modes
    // (camera navigation, freeform gradients), and then no mouse press follows.
    if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::TabletPress) return false;
    const auto* pointer = static_cast<QSinglePointEvent*>(event);
    const auto consume = [event] {
      event->accept();
      return true;
    };
    if (preview_ && pointer->button() == Qt::RightButton) {
      suppress_reference_cancel_click();
      setPicking(false);
      return consume();
    }
    if (pointer->button() != Qt::LeftButton) return false;
    const QPoint global = pointer->globalPosition().toPoint();
    QWidget* hit = QApplication::widgetAt(global);
    if (hit == this || (hit && isAncestorOf(hit))) return false;
    sampling_modifiers_ = pointer->modifiers();
    const auto reference = referenceAt(global);
    if (!reference) {
      bool sampling_surface = false;
      for (QWidget* cursor = hit; cursor; cursor = cursor->parentWidget())
        sampling_surface = sampling_surface ||
            cursor->objectName() == QStringLiteral("skiaCanvas") ||
            cursor->objectName() == QStringLiteral("objectManagerRows");
      setPicking(false);
      return sampling_surface && consume();
    }
    commitReference(reference);
    return consume();
  }

  void mouseDoubleClickEvent(QMouseEvent* event) override {
    const auto object = reference_ && !property("vectoMixed").toBool()
        ? referencedObject(*reference_) : std::nullopt;
    const bool on_name = value_->geometry().contains(event->position().toPoint());
    if (event->button() != Qt::LeftButton || picking_ || !object || !on_name) {
      QWidget::mouseDoubleClickEvent(event);
      return;
    }
    event->accept();
    select_referenced_object(this, *object);
  }

  void dragEnterEvent(QDragEnterEvent* event) override {
    if (mimeReference(event->mimeData())) {
      event->setDropAction(Qt::CopyAction);
      event->accept();
      return;
    }
    event->ignore();
  }

  void dropEvent(QDropEvent* event) override {
    const auto reference = mimeReference(event->mimeData());
    if (!reference) { event->ignore(); return; }
    event->setDropAction(Qt::CopyAction);
    event->accept();
    editValue(reference);
  }

  void dragMoveEvent(QDragMoveEvent* event) override {
    if (!mimeReference(event->mimeData())) { event->ignore(); return; }
    event->setDropAction(Qt::CopyAction);
    event->accept();
  }

 private:
  std::optional<Reference> mimeReference(const QMimeData* mime) const {
    if (callbacks_.from_mime) return callbacks_.from_mime(mime);
    if constexpr (std::is_same_v<Reference, core::Uuid>) return object_reference_from_mime(mime);
    return {};
  }
  std::optional<Reference> treeReference(const QModelIndex& row) const {
    if (callbacks_.from_tree) return callbacks_.from_tree(row);
    if constexpr (std::is_same_v<Reference, core::Uuid>) return objectReference(row);
    return {};
  }
  std::optional<Reference> referenceAt(QPoint global) const {
    // Ask the canvas directly first. Native composition hosts and mouse grabs
    // can make QApplication::widgetAt report the sampler even while the pointer
    // is visibly over the viewport.
    if (callbacks_.object_at_global)
      if (const auto canvas_object = callbacks_.object_at_global(global))
        return canvas_object;
    if constexpr (std::is_same_v<Reference, core::Uuid>)
      if (const auto canvas_object = object_reference_at_canvas(const_cast<TypedReferencePicker*>(this), global))
        return canvas_object;
    QWidget* hit = QApplication::widgetAt(global);
    for (QWidget* cursor = hit; cursor; cursor = cursor->parentWidget()) {
      if (cursor->objectName() == QStringLiteral("objectManagerRows")) {
        const auto* tree = qobject_cast<QTreeView*>(cursor);
        return tree ? treeReference(tree->indexAt(tree->viewport()->mapFromGlobal(global)))
                    : std::nullopt;
      }
    }
    return std::nullopt;
  }

  // The document object a reference names: the object itself, a selection set's
  // owner or a track's Motion Tracker. Resource references name no object.
  static std::optional<core::Uuid> referencedObject([[maybe_unused]] const Reference& reference) {
    if constexpr (std::is_same_v<Reference, core::Uuid>) {
      return reference;
    } else if constexpr (requires { reference.owner; }) {
      return reference.owner;
    } else if constexpr (requires { reference.tracker; }) {
      return reference.tracker;
    } else {
      return std::nullopt;
    }
  }

  void commitReference(std::optional<Reference> reference) {
    if (!reference) {
      setPicking(false);
      return;
    }
    editValue(reference);
  }

  static std::optional<core::Uuid> objectReference(const QModelIndex& row) {
    if (!row.isValid()) return std::nullopt;
    const auto kind = row.data(Qt::UserRole + 1).toString();
    if (kind == QStringLiteral("artboard") || kind == QStringLiteral("style-tag") ||
        kind.startsWith(QStringLiteral("appearance-"))) return std::nullopt;
    const auto id = row.data((kind == QStringLiteral("point-selection-tag") || kind == QStringLiteral("attachment-tag") ||
        kind == QStringLiteral("constraint-tag") ||
        kind == QStringLiteral("selection-set-output") || kind == QStringLiteral("member-selection-set"))
        ? Qt::UserRole + 2 : Qt::UserRole).toString();
    return id.isEmpty() ? std::nullopt
                        : std::optional<core::Uuid>{core::Uuid{id.toStdString()}};
  }

  void setPicking(bool enabled) {
    if(enabled && choices_) {
      pick_->setChecked(false);
      const auto choices=choices_();
      QMenu menu(this);menu.setToolTipsVisible(true);
      std::vector<QAction*> actions;
      for(const auto& choice:choices) {
        auto* action=menu.addAction(choice.first);
        action->setToolTip(toolTip());actions.push_back(action);
      }
      QPointer<TypedReferencePicker> guard(this);
      auto* selected=menu.exec(pick_->mapToGlobal(QPoint(0,pick_->height())));
      if(!guard || !selected)return;
      const auto it=std::find(actions.begin(),actions.end(),selected);
      if(it!=actions.end()) {
        const auto value=choices[std::size_t(it-actions.begin())].second;
        ui::run_field_menu_command(this,this,[guard,value]{if(guard)guard->editValue(value);});
      }
      return;
    }
    if (picking_ == enabled) return;
    picking_ = enabled;
    pick_->setChecked(enabled);
    if (enabled) {
      qApp->installEventFilter(this);
      QApplication::setOverrideCursor(Qt::CrossCursor);
      override_cursor_ = true;
      pick_->setToolTip(pick_hint_ + QStringLiteral("; Escape cancels"));
      setAccessibleDescription(pick_hint_ + QStringLiteral("; Escape cancels"));
    } else {
      qApp->removeEventFilter(this);
      if (override_cursor_) {
        QApplication::restoreOverrideCursor();
        override_cursor_ = false;
      }
      pick_->setToolTip(pick_hint_);
      setAccessibleDescription(pick_hint_);
    }
    if (picking_changed_) picking_changed_(enabled);
  }

  Callbacks callbacks_;
  std::function<Choices()> choices_;
  QString empty_label_{QStringLiteral("Self")};
  QString pick_hint_{QStringLiteral("Pick source from canvas or Object Manager")};
  QString clear_hint_{QStringLiteral("Clear source and use self")};
  QString help_property_;
  QLabel* value_{};
  QToolButton *pick_{}, *clear_{}, *create_{};
  std::function<void()> create_action_;
  std::function<void(bool)> picking_changed_;
  std::function<void(std::optional<Reference>)> preview_;
  std::optional<Reference> reference_;
  std::optional<Reference> preview_reference_;
  Qt::KeyboardModifiers sampling_modifiers_{};
  bool clear_when_empty_{};
  QPoint pick_press_;
  bool picking_{}, pick_was_armed_{}, pick_dragging_{}, override_cursor_{};
};

using ObjectReferencePicker = TypedReferencePicker<core::Uuid>;

}  // namespace vecto::ui::windows

namespace vecto::core { struct EditorServices; }

namespace vecto::ui::windows {
ObjectReferencePicker* make_object_reference_picker(core::EditorServices& editor, QWidget* parent,
    QString name, QString label, std::function<void(std::optional<core::Uuid>)> changed);

}  // namespace vecto::ui::windows
