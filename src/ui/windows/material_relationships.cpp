#include "material_relationships.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QDynamicPropertyChangeEvent>
#include <QtCore/QPointer>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QTreeView>
namespace vecto::ui::windows {
namespace {
constexpr char hover_property[]="vectoHoveredMaterial";
const QWidget* relationship_host(const QWidget& widget) {
  const QWidget* host=&widget;
  while(host->parentWidget())host=host->parentWidget();
  return host;
}
class Relationships final : public QObject {
 public:
  Relationships(QTreeView& tree,core::EditorServices& editor):QObject(&tree),tree_(tree),editor_(editor) {
    tree.viewport()->installEventFilter(this);
    observe_window();
  }
 protected:
  bool eventFilter(QObject* watched,QEvent* event) override {
    if(watched==tree_.viewport()) {
      if(event->type()==QEvent::Show || event->type()==QEvent::Enter)observe_window();
      if(event->type()==QEvent::MouseMove) {
        const auto row=tree_.indexAt(static_cast<QMouseEvent*>(event)->position().toPoint());
        const auto* tag=editor_.session.document().surface_materials.find_tag(core::Uuid{row.data(Qt::UserRole).toString().toStdString()});
        hover_material(tree_,tag?tag->material:core::Uuid{});
      } else if(event->type()==QEvent::Leave || event->type()==QEvent::Hide)hover_material(tree_,{});
    } else if(event->type()==QEvent::DynamicPropertyChange && static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName()==hover_property)
      tree_.viewport()->update();
    return false;
  }
 private:
  void observe_window() {
    auto* host=const_cast<QWidget*>(relationship_host(tree_));
    if(window_==host)return;
    if(window_)window_->removeEventFilter(this);
    window_=host;window_->installEventFilter(this);
  }
  QPointer<QWidget> window_;
  QTreeView& tree_;
  core::EditorServices& editor_;
};
}
void hover_material(QWidget& widget,const core::Uuid& id) {const_cast<QWidget*>(relationship_host(widget))->setProperty(hover_property,QString::fromStdString(id.text()));}
core::Uuid hovered_material(const QWidget& widget) {return core::Uuid{relationship_host(widget)->property(hover_property).toString().toStdString()};}
void install_material_relationships(QTreeView& tree,core::EditorServices& editor) {new Relationships(tree,editor);}
}
