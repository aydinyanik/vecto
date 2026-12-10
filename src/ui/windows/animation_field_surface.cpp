#include "animation_field_surface.hpp"
#include "authored_field_presentation.hpp"
#include "spline_profile_editor.hpp"
#include "attribute_help.hpp"
#include "ui_theme.hpp"
#include "../system_cursor.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QGraphicsOpacityEffect>
#include <QtWidgets/QStyle>
#include <QtWidgets/QTabBar>

namespace vecto::ui::windows {

AnimationFieldSurface::AnimationFieldSurface(QWidget* field)
  :QWidget(field) {
  setAttribute(Qt::WA_TransparentForMouseEvents); setAttribute(Qt::WA_NoSystemBackground);
  setFocusPolicy(Qt::NoFocus); field->installEventFilter(this);
  setGeometry(surface_rect(*field)); hide();
}

// A field may keep part of itself out of the key marking (a Fill/Stroke control's
// own Enabled toggle carries its own key): "animationSurfaceLeft" insets the left edge.
QRect AnimationFieldSurface::surface_rect(const QWidget& field) {
  const int left = std::clamp(field.property("animationSurfaceLeft").toInt(), 0, std::max(0, field.width() - 1));
  return field.rect().adjusted(left, 0, 0, 0);
}

void AnimationFieldSurface::setState(State state,bool preserve_color,bool graph_driven,bool instance_override,bool solved) {
  if(state_==state && preserve_color_==preserve_color && graph_driven_==graph_driven &&
     instance_override_==instance_override && solved_==solved) return;
  state_=state; preserve_color_=preserve_color; graph_driven_=graph_driven; instance_override_=instance_override; solved_=solved;
  // Restack only when shown: playback state changes must not reorder field children.
  const bool shown=!isHidden(); setVisible(state_!=State::none || graph_driven_ || instance_override_ || solved_);
  if(!isHidden()) {if(!shown) raise(); update();}
}

bool AnimationFieldSurface::eventFilter(QObject*,QEvent* event) {
  if(event->type()==QEvent::Resize || event->type()==QEvent::DynamicPropertyChange) {
    const auto rect=surface_rect(*parentWidget());
    if(geometry()!=rect) setGeometry(rect);
  }
  return false;
}

void AnimationFieldSurface::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  paint_authored_field(painter, rect(), *this, state_, preserve_color_, graph_driven_, instance_override_, solved_);
}

AnimationFieldInteraction::AnimationFieldInteraction(QWidget* field,MenuBuilder menu,std::function<void()> key)
  :QObject(field),field_(field),menu_(std::move(menu)),key_(std::move(key)) {
  field->setProperty("animationFieldInteraction",QVariant::fromValue<QObject*>(this));
  (void)broker();
}

AnimationFieldInteraction::~AnimationFieldInteraction() {
  if(field_ && field_->property("animationFieldInteraction").value<QObject*>()==this)
    field_->setProperty("animationFieldInteraction",QVariant{});
}

AnimationFieldInteraction* AnimationFieldInteraction::binding(QWidget* widget) {
  if(auto* label=qobject_cast<QLabel*>(widget)) if(label->buddy()) widget=label->buddy();
  for(;widget;widget=widget->parentWidget())
    if(auto* object=widget->property("animationFieldInteraction").value<QObject*>())
      return dynamic_cast<AnimationFieldInteraction*>(object);
  return nullptr;
}

AnimationFieldInteraction::Broker::Broker(QObject* parent)
:QObject(parent) {qApp->installEventFilter(this);}

void AnimationFieldInteraction::enableHelp(QWidget* scope) {
  if(scope) scope->setProperty("attributeHelpScope",true);
  (void)broker();
}

void AnimationFieldInteraction::setLinkLocked(QWidget* field,bool locked,bool dim) {
  if(!field) return;
  // Dimmed as a whole, any control (scrub field, color, blend mode) reads as disabled in every theme.
  auto* effect=field->graphicsEffect();
  const bool dimmed=effect && effect->objectName()==QStringLiteral("linkLockedDim");
  if(locked && dim && !effect) {
    auto* opacity=new QGraphicsOpacityEffect(field);
    opacity->setObjectName(QStringLiteral("linkLockedDim"));
    opacity->setOpacity(0.4);
    field->setGraphicsEffect(opacity);
  } else if(dimmed && !(locked && dim)) {
    field->setGraphicsEffect(nullptr);
  }
  if(field->property("linkLocked").toBool()==locked) return;
  // Every part shows the forbidden cursor and leaves the Tab chain; their own cursor and
  // focus policy come back on Localize.
  auto widgets=field->findChildren<QWidget*>();
  widgets.prepend(field);
  for(auto* widget : widgets) {
    widget->setProperty("linkLocked",locked); // nested scrub fields drop their own hover on it
    if(locked) {
      widget->setProperty("linkLockedFocus",static_cast<int>(widget->focusPolicy()));
      widget->setProperty("linkLockedCursor",widget->testAttribute(Qt::WA_SetCursor) ? QVariant(widget->cursor()) : QVariant{});
      widget->setFocusPolicy(Qt::NoFocus);
      widget->setCursor(system_cursor(Qt::ForbiddenCursor));
      if(widget->hasFocus()) widget->clearFocus();
      widget->setAttribute(Qt::WA_UnderMouse,false);
      widget->update();
    } else {
      if(const auto focus=widget->property("linkLockedFocus"); focus.isValid())
        widget->setFocusPolicy(static_cast<Qt::FocusPolicy>(focus.toInt()));
      if(const auto cursor=widget->property("linkLockedCursor"); cursor.isValid()) widget->setCursor(cursor.value<QCursor>());
      else widget->unsetCursor();
      widget->setProperty("linkLockedFocus",QVariant{}); widget->setProperty("linkLockedCursor",QVariant{});
    }
  }
}

bool AnimationFieldInteraction::Broker::eventFilter(QObject* object,QEvent* event) {
  if ((event->type()==QEvent::Hide || event->type()==QEvent::Destroy) && object==tooltip_field_) {
    QToolTip::hideText();
    tooltip_field_=nullptr;
  }
  // QTipLabel adds a margin on top of QSS padding. Let QSS own ordinary
  // tooltip spacing and structured HTML own its section spacing, including
  // when Qt reuses the same popup between the two kinds of tooltip.
  if(event->type()==QEvent::Show || event->type()==QEvent::UpdateRequest) {
    if(auto* popup=qobject_cast<QLabel*>(object); popup && popup->windowType()==Qt::ToolTip) {
      const bool structured=popup->text().startsWith(QStringLiteral("<qt><!--vecto-attribute-help-->"));
      if(!popup->property("vectoAttributeHelp").isValid() ||
         popup->property("vectoAttributeHelp").toBool()!=structured ||
         popup->margin()!=0 || popup->indent()!=0) {
        popup->setProperty("vectoAttributeHelp",structured);
        popup->style()->unpolish(popup); popup->style()->polish(popup);
        // Repolishing clears QSS rules, but QFrame caches its content margins.
        // StyleChange recomputes them after the padding selector changes.
        QEvent style_change(QEvent::StyleChange);
        QCoreApplication::sendEvent(popup,&style_change);
        popup->setMargin(0);
        popup->setIndent(0);
        popup->adjustSize();
      }
    }
  }
  if (event->type()==QEvent::PaletteChange && object==tooltip_field_ && QToolTip::isVisible()) {
    QTimer::singleShot(0,this,[this,field=tooltip_field_] {
      if (field && field==tooltip_field_ && field->isVisible() && QToolTip::isVisible())
        QToolTip::showText(tooltip_position_,attribute_help_tooltip(field),field->window(),
                          QRect(field->mapTo(field->window(),QPoint{}),field->size()));
    });
  }
  // A locked Instance field (linkLocked, INSTANCE-002) takes no edits and shows no hover;
  // right-click and panel scrolling still reach it, and so does its own context menu (a popup
  // parented to the field must still take clicks and keys).
  const auto locked_field=[](QWidget* widget) {
    auto* bound=widget && !qobject_cast<QMenu*>(widget->window()) ? binding(widget) : nullptr;
    return bound && bound->field_ && bound->field_->property("linkLocked").toBool();
  };
  if(event->type()==QEvent::Enter || event->type()==QEvent::HoverEnter || event->type()==QEvent::HoverMove)
    if(auto* widget=qobject_cast<QWidget*>(object))
      if(locked_field(widget)) {
        widget->setAttribute(Qt::WA_UnderMouse,false);
        return true;
      }
  if(event->type()==QEvent::MouseButtonPress || event->type()==QEvent::MouseButtonDblClick || event->type()==QEvent::KeyPress)
    if(auto* widget=qobject_cast<QWidget*>(object))
      if(locked_field(widget)) {
        if(event->type()==QEvent::KeyPress) {
          const int key=static_cast<QKeyEvent*>(event)->key();
          if(key!=Qt::Key_Tab && key!=Qt::Key_Backtab && key!=Qt::Key_Menu) return true;
        } else if(static_cast<QMouseEvent*>(event)->button()!=Qt::RightButton) {
          return true;
        }
      }
  if(event->type()!=QEvent::ContextMenu && event->type()!=QEvent::MouseButtonPress && event->type()!=QEvent::MouseButtonDblClick && event->type()!=QEvent::ToolTip && event->type()!=QEvent::Show) return false;
  auto* widget=qobject_cast<QWidget*>(object); if(!widget) return false;
  if(event->type()==QEvent::Show) {
    if(pending_) if(auto* menu=qobject_cast<QMenu*>(widget)) {
      if(!qobject_cast<QMenu*>(menu->parentWidget())) {
        auto pending=pending_; pending_=nullptr;
        if(auto* bound=binding(pending)) {
          if(!menu->actions().empty()) menu->addSeparator();
          bound->menu_(*menu);
        }
        append_attribute_help(*menu,pending); menu->adjustSize();
      }
    }
    return false;
  }
  auto* bound=binding(widget);
  if(event->type()==QEvent::ToolTip) {
    // A field's popup owns its action tooltips; do not replace them with the
    // ancestor field's help (menus can be parented to numeric editors).
    if(qobject_cast<QMenu*>(widget)) return false;
    auto* field=bound ? bound->field_.data() : attribute_help_field(widget);
    if(!field) return false;
    // A control can pause its hover help, e.g. while the pointer scrubs a Storyboard picture.
    if(field->property(attribute_help_paused_key).toBool()) {
      QToolTip::hideText();
      event->ignore();
      return true;
    }
    const auto position=static_cast<QHelpEvent*>(event)->globalPos();
    QRect help_rect=field->rect();
    QString tab_description;
    if(const auto* tabs=qobject_cast<QTabBar*>(field)) {
      const int tab=tabs->tabAt(tabs->mapFromGlobal(position));
      // Empty project-strip space belongs to title-bar dragging/maximizing.
      if(tab<0) {
        QToolTip::hideText();
        event->ignore();
        return true;
      }
      help_rect=tabs->tabRect(tab);
      if(tabs->objectName()==QStringLiteral("AttributeTabBar")) tab_description=tabs->tabToolTip(tab);
    }
    const auto description=tab_description.isEmpty() ? attribute_help_text(field) : tab_description;
    const auto text=tab_description.isEmpty() ? attribute_help_tooltip(field) : tab_description;
    if(text.isEmpty()) return false;
    // Qt 6.8's tooltip timer dereferences its target after sending this event.
    // Showing a tooltip can synchronously change focus and rebuild an inspector,
    // destroying that target. Return to Qt before entering the window/focus path.
    QTimer::singleShot(0,field,[this,field=QPointer<QWidget>(field),description,text,position,help_rect] {
      if(!field || !field->isVisible()) return;
      // An override note is temporary: stored with the tooltip it would outlive its
      // cause, and a field described only by its tooltip would gain it again per hover.
      const bool noted=!field->property(attribute_help_override_key).toString().isEmpty();
      if(!noted && !description.isEmpty() && field->toolTip()!=description) field->setToolTip(description);
      if(field) {
        tooltip_field_=field; tooltip_position_=position;
        // Qt parents its QTipLabel to this widget. Keep the popup out of the
        // authored control's child tree (and its help/animation bindings).
        // The rectangle still limits hover lifetime to the originating field.
        auto* host=field->window();
        QToolTip::showText(position,text,host,
                          QRect(field->mapTo(host,help_rect.topLeft()),help_rect.size()));
      }
    });
    return true;
  }
  if(event->type()==QEvent::MouseButtonPress || event->type()==QEvent::MouseButtonDblClick) {
    if(!bound) return false;
    auto* mouse=static_cast<QMouseEvent*>(event);
    const bool numeric_gesture=bound->field_->property("animationNumericGesture").toBool() &&
        (widget==bound->field_ || bound->field_->isAncestorOf(widget));
    const auto* profile=dynamic_cast<const SplineProfileEditor*>(bound->field_.data());
    const bool tangent_gesture=profile && profile->tangentGestureAt(profile->mapFromGlobal(mouse->globalPosition()));
    if(mouse->button()==Qt::LeftButton && mouse->modifiers()==Qt::AltModifier && !numeric_gesture && !tangent_gesture &&
        !qobject_cast<QLineEdit*>(widget) && bound->field_->isEnabled()) {
      auto key=bound->key_; key(); return true;
    }
  } else {
    if(pending_) return false; // retain the originating child on propagation
    // Widgets that open their own menus from mouse handlers opt out of context events.
    if(widget->contextMenuPolicy()==Qt::PreventContextMenu) return false;
    auto* field=bound ? bound->field_.data() : attribute_help_field(widget);
    if(!field) return false;
    // Empty project-strip space belongs to the title bar's window menu.
    if(const auto* tabs=qobject_cast<QTabBar*>(field)) {
      const auto* context=static_cast<QContextMenuEvent*>(event);
      if(context->reason()!=QContextMenuEvent::Keyboard &&
         tabs->tabAt(tabs->mapFromGlobal(context->globalPos()))<0) return false;
    }
    pending_=field;
    const auto generation=++generation_;
    const auto* context=static_cast<QContextMenuEvent*>(event);
    const auto position=context->reason()==QContextMenuEvent::Keyboard
        ? field->mapToGlobal(field->rect().center()) : context->globalPos();
    QTimer::singleShot(0,this,[this,generation,position] {
      if(!pending_ || generation!=generation_) return;
      auto pending=pending_; pending_=nullptr;
      auto* menu=new QMenu(pending); menu->setAttribute(Qt::WA_DeleteOnClose);
      if(auto* bound=binding(pending)) bound->menu_(*menu);
      append_attribute_help(*menu,pending); menu->popup(position);
    });
  }
  return false;
}

auto AnimationFieldInteraction::broker() -> Broker* {
  static QPointer<Broker> instance;
  if(!instance) instance=new Broker(qApp);
  return instance;
}

}  // namespace vecto::ui::windows
