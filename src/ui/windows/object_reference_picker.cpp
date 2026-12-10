#include "object_reference_picker.hpp"
#include "canvas_image_region.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtWidgets/QGraphicsProxyWidget>
#include <QtWidgets/QGraphicsScene>
#include <QtWidgets/QGraphicsView>
#include <QtCore/QTimer>

namespace vecto::ui::windows {

namespace {
// Window-owned canvas access also serves reference fields in nested inspector/FX panels.
class ReferenceCanvas final : public QObject {
 public:
  explicit ReferenceCanvas(QWidget* parent) : QObject(parent) {}
  ObjectReferenceSample sample;
  ObjectReferenceSelect select;
  CanvasImageSample image;
  CanvasPointProbe probe;
};
ReferenceCanvas& reference_canvas(QWidget* scope) {
  for (auto* child : scope->children())
    if (auto* context = dynamic_cast<ReferenceCanvas*>(child)) return *context;
  return *new ReferenceCanvas(scope);
}
template <class Result, class Read>
std::optional<Result> from_canvas(QWidget* field, const Read& read) {
  for (auto* scope = field; scope; scope = scope->parentWidget()) {
    for (auto* child : scope->children())
      if (auto* context = dynamic_cast<ReferenceCanvas*>(child)) return read(*context);
    if (auto* proxy = scope->graphicsProxyWidget(); proxy && proxy->scene())
      for (auto* view : proxy->scene()->views())
        if (auto result = from_canvas<Result>(view, read)) return result;
  }
  return {};
}
}

void suppress_reference_cancel_click() {
  class CancelClick final : public QObject {
   public:
    CancelClick() : QObject(qApp) { qApp->installEventFilter(this); }
   protected:
    bool eventFilter(QObject*, QEvent* event) override {
      if (event->type() == QEvent::ContextMenu) { event->accept(); return true; }
      if (event->type() == QEvent::MouseButtonRelease &&
          static_cast<QMouseEvent*>(event)->button() == Qt::RightButton) {
        // Qt may deliver the context menu immediately after the release.
        QTimer::singleShot(0, this, &QObject::deleteLater);
        event->accept(); return true;
      }
      if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::ApplicationDeactivate) {
        qApp->removeEventFilter(this); deleteLater();
      }
      return false;
    }
  };
  new CancelClick;
}

void set_object_reference_canvas_picker(QWidget* scope, ObjectReferenceSample sample) {
  reference_canvas(scope).sample = std::move(sample);
}

std::optional<core::Uuid> object_reference_at_canvas(QWidget* field, QPoint global) {
  return from_canvas<core::Uuid>(field, [global](const ReferenceCanvas& canvas) {
    return canvas.sample ? canvas.sample(global) : std::nullopt;
  });
}

void set_object_reference_selector(QWidget* scope, ObjectReferenceSelect select) {
  reference_canvas(scope).select = std::move(select);
}

void select_referenced_object(QWidget* field, const core::Uuid& id) {
  (void)from_canvas<bool>(field, [&id](ReferenceCanvas& canvas) {
    // Selecting rebuilds the inspector that owns the field, so run after its event returns.
    QTimer::singleShot(0, &canvas, [&canvas, id] {
      if (canvas.select) canvas.select(id);
    });
    return std::optional{true};
  });
}

void set_canvas_image_sampler(QWidget* scope, CanvasImageSample sample) {
  reference_canvas(scope).image = std::move(sample);
}

std::optional<CanvasImageRegion> canvas_image_at(QWidget* field, QPoint global, int size) {
  return from_canvas<CanvasImageRegion>(field, [global, size](const ReferenceCanvas& canvas) {
    return canvas.image ? canvas.image(global, size) : std::nullopt;
  });
}

void set_canvas_point_probe(QWidget* scope, CanvasPointProbe probe) {
  reference_canvas(scope).probe = std::move(probe);
}

std::optional<core::Point> canvas_point_at(QWidget* field, QPoint global) {
  return from_canvas<core::Point>(field, [global](const ReferenceCanvas& canvas) {
    return canvas.probe.point ? canvas.probe.point(global) : std::nullopt;
  });
}

void show_canvas_probe_label(QWidget* field, std::optional<core::Point> at, const QString& text) {
  (void)from_canvas<bool>(field, [&](const ReferenceCanvas& canvas) {
    if (canvas.probe.label) canvas.probe.label(at, text);
    return std::optional{true};
  });
}

ObjectReferencePicker* make_object_reference_picker(core::EditorServices& editor, QWidget* parent,
    QString name, QString label, std::function<void(std::optional<core::Uuid>)> changed) {
  auto* field = new ObjectReferencePicker({std::move(changed), [&editor](const core::Uuid& id) {
    return QString::fromStdString(std::string(editor.session.displayed_document().name_of(id)));
  }, {}, {}, {}}, parent);
  field->setObjectName(std::move(name));
  field->setLabels(std::move(label), QStringLiteral("None"),
      QStringLiteral("Drop an object here or pick from the canvas or Object Manager"), QStringLiteral("Clear reference"));
  return field;
}

std::optional<core::Uuid> object_reference_from_mime(
    const QMimeData* mime) {
  if (!mime || !mime->hasFormat(kObjectReferenceMime)) return std::nullopt;
  const auto value = QString::fromUtf8(mime->data(kObjectReferenceMime)).trimmed();
  if (value.isEmpty()) return std::nullopt;
  return core::Uuid{value.toStdString()};
}

std::vector<core::Uuid> object_references_from_mime(const QMimeData* mime) {
  std::vector<core::Uuid> ids;
  if (mime && mime->hasFormat(kObjectReferencesMime)) {
    for (const auto& line : QString::fromUtf8(mime->data(kObjectReferencesMime)).split('\n', Qt::SkipEmptyParts))
      ids.push_back(core::Uuid{line.trimmed().toStdString()});
  } else if (const auto single = object_reference_from_mime(mime)) {
    ids.push_back(*single);
  }
  return ids;
}

std::optional<OwnerTagDrag> owner_tag_from_mime(const QMimeData* mime) {
  if (!mime) return std::nullopt;
  // Effect payload: effect, owner object, document.
  if (const auto effect = mime->data(kEffectReferenceMime).split('\n'); effect.size() == 3)
    return OwnerTagDrag{core::Uuid{effect[0].toStdString()}, QStringLiteral("effect"), core::Uuid{effect[2].toStdString()},
                        core::Uuid{effect[1].toStdString()}, {}};
  const auto payload = mime->data(kOwnerTagMime).split('\n');
  if (payload.size() != 3) return std::nullopt;
  const auto ids = payload[0].split(',');
  OwnerTagDrag drag{core::Uuid{ids.front().toStdString()}, QString::fromUtf8(payload[1]), core::Uuid{payload[2].toStdString()}, {}, {}};
  for (qsizetype i = 1; i < ids.size(); ++i) drag.more.emplace_back(ids[i].toStdString());
  return drag;
}

}  // namespace vecto::ui::windows
