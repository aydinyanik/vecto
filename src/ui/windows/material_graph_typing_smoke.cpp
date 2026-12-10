// Typing into a Material graph's settings through the real window's key routing: a
// Surface Output card field, and Tab between its Attributes fields after an edit.
#include "desktop_harness_window.hpp"
#include "node_fx_controls.hpp"
#include "node_graph_canvas.hpp"
#include "node_graph_native_row.hpp"
#include "node_graph_node.hpp"
#include "node_graph_panel.hpp"
#include "vecto/core/graph_shader.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QElapsedTimer>
#include <QtCore/QPointer>
#include <QtGui/private/qhighdpiscaling_p.h>
#include <QtGui/qpa/qwindowsysteminterface.h>
#include <QtWidgets/QGraphicsProxyWidget>
#include <QtWidgets/QLineEdit>

#include <cmath>

namespace vecto_desktop {
namespace {
using namespace vecto::core;
namespace ui = vecto::ui::windows;

void settle() {
  QWindowSystemInterface::flushWindowSystemEvents();
  QElapsedTimer timer;
  timer.start();
  while (timer.elapsed() < 30) QApplication::processEvents();
}

// A row shown on `root` (a card or the Attributes page) for one Surface Output setting.
ui::NodeGraphNativeRow* shown_row(QWidget& root, std::string_view id) {
  for (auto* widget : root.findChildren<QWidget*>()) {
    auto* row = dynamic_cast<ui::NodeGraphNativeRow*>(widget);
    if (row && row->spec().id == id && row->number() && row->isVisible()) return row;
  }
  return nullptr;
}

bool typing_in(const QWidget* field) {
  const auto* line = field ? field->findChild<QLineEdit*>() : nullptr;
  return line && line->hasFocus();
}
}  // namespace

bool DesktopHarnessWindow::run_material_graph_typing_smoke() {
  bool passed = true;
  const auto check = [&](bool ok, const char* message) {
    if (!ok) {
      passed = false;
      std::fprintf(stderr, "Material graph typing: %s\n", message);
    }
    return ok;
  };
  Uuid material;
  if (!check(editor_.session.new_document().ok && editor_.materials.create("Typed", &material).ok, "Material fixture"))
    return false;
  const auto ref = ui::material_graph_ref(editor_.session.document(), material);
  const auto* output = ref ? shader_surface_output(*node_graph(editor_.session.document(), *ref)) : nullptr;
  if (!check(output != nullptr, "Surface Output")) return false;
  const auto id = output->id;
  const auto value = [&](std::string_view property) {
    const auto stored = animation_base_value(editor_.session.document(), ref->owner,
                                             graph_parameter_property(ref->tag, id, property));
    return stored && std::holds_alternative<double>(*stored) ? std::get<double>(*stored) : -1.0;
  };

  resize(1600, 1000);
  workspace_.animation_mode = true;
  workspace_.timeline_expanded = true;
  workspace_.timeline_height = 560;
  apply_layout();
  raise();
  activateWindow();
  timeline_->transport()->setNodeGraph(*ref);
  workspace_docks_->activatePanel(QStringLiteral("attributes"));
  sync_panels();
  settle();
  auto* graph_panel = timeline_->transport()->graphEditor();
  auto* canvas = graph_panel ? dynamic_cast<ui::NodeGraphCanvas*>(graph_panel->findChild<QWidget*>("nodeGraphCanvas")) : nullptr;
  if (!check(canvas != nullptr, "production Node Graph canvas")) return false;
  canvas->selectNode(id);
  settle();

  // Platform input, delivered to whichever window holds the target.
  unsigned long timestamp = 0;
  const auto click = [&](QWidget& target, QPoint local) {
    auto* window = target.window()->windowHandle();
    const auto global = target.mapToGlobal(local);
    const auto at = QHighDpi::toNativeLocalPosition(QPointF(window->mapFromGlobal(global)), window);
    const auto screen = QHighDpi::toNativeGlobalPosition(QPointF(global), window);
    QWindowSystemInterface::handleMouseEvent(window, timestamp += 20, at, screen, Qt::LeftButton, Qt::LeftButton,
                                             QEvent::MouseButtonPress);
    settle();
    QWindowSystemInterface::handleMouseEvent(window, timestamp += 20, at, screen, Qt::NoButton, Qt::LeftButton,
                                             QEvent::MouseButtonRelease);
    settle();
  };
  const auto key = [&](QWidget& target, int code, const QString& text, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    auto* window = target.window()->windowHandle();
    QWindowSystemInterface::handleKeyEvent(window, QEvent::KeyPress, code, modifiers, text);
    settle();
    QWindowSystemInterface::handleKeyEvent(window, QEvent::KeyRelease, code, modifiers, text);
    settle();
  };
  // Types into the focused field the way a keyboard does, with a panel refresh after every key
  // (an evaluation or preview finishing while typing). Digits 1-3 are also the held 3D
  // navigation keys: in a text field they must type, not navigate.
  const auto type = [&](QWidget& target, const QWidget& field, const QString& text) {
    const auto separator = field.locale().decimalPoint();
    for (const auto character : text) {
      if (character == u'.') key(target, separator == QStringLiteral(",") ? Qt::Key_Comma : Qt::Key_Period, separator);
      else key(target, Qt::Key_0 + (character.unicode() - u'0'), QString(character));
      sync_panels();
      settle();
    }
  };

  // 1. Attributes: Tab after a typed edit moves on, and a refresh keeps the next field's
  // selected text, so typing replaces it.
  QPointer<ui::NodeGraphNativeRow> metallic = shown_row(*attributes_panel_, kShaderMetallic);
  QPointer<ui::NodeGraphNativeRow> roughness = shown_row(*attributes_panel_, kShaderRoughness);
  if (check(metallic && roughness, "Attributes Metallic and Roughness rows")) {
    click(*metallic->number(), metallic->number()->rect().center());
    check(typing_in(metallic->number()), "a click on the Attributes field starts typing");
    type(*metallic->number(), *metallic->number(), QStringLiteral("0.3"));
    key(*metallic->number(), Qt::Key_Tab, QStringLiteral("\t"));
    sync_panels();
    settle();
    check(std::abs(value(kShaderMetallic) - .3) < 1e-9, "Tab commits the typed value");
    check(metallic && roughness, "the edit keeps the Attributes rows");
    if (check(roughness && typing_in(roughness->number()), "Tab moves on to the next field")) {
      type(*roughness->number(), *roughness->number(), QStringLiteral("0.7"));
      key(*roughness->number(), Qt::Key_Return, QStringLiteral("\r"));
      check(std::abs(value(kShaderRoughness) - .7) < 1e-9, "typing continues in the next field");
    }
  }

  // 2. A Material node card field takes typed digits.
  auto* card = canvas->nodeWidget(id);
  // Material node cards are standard width (cardWidth), as painted cards; the Surface Output
  // is one grid cell wider so its long labels and color rows fit.
  check(card && card->width() == int(ui::NodeGraphNode::cardWidth + 2 * ui::NodeGraphNode::margin +
                                     ui::NodeGraphCanvas::gridSpacing),
        "the Surface Output card is one grid cell wider than a standard card");
  auto* card_row = card ? shown_row(*card, kShaderRoughness) : nullptr;
  if (check(card_row && card->graphicsProxyWidget(), "card Roughness row")) {
    auto* field = card_row->number();
    const auto scene = card->graphicsProxyWidget()->mapToScene(QPointF(field->mapTo(card, field->rect().center())));
    canvas->centerOn(scene);
    settle();
    click(*canvas->viewport(), canvas->mapFromScene(scene));
    check(typing_in(field), "a click on the card field starts typing");
    type(*canvas, *field, QStringLiteral("0.123"));
    check(typing_in(field), "the card field keeps typing through its digits");
    key(*canvas, Qt::Key_Return, QStringLiteral("\r"));
    check(std::abs(value(kShaderRoughness) - .123) < 1e-9, "digits typed into the card field commit");
  }

  // 3. Dragging across a Material node card field scrubs it, also zoomed far out, where the
  // card is drawn at a quarter of its size: the value follows the pointer and stays on release.
  for (const double zoom : {1.0, .3}) {
    canvas->setTransform(QTransform::fromScale(zoom, zoom));
    sync_panels();
    settle();
    card = canvas->nodeWidget(id);
    auto* metallic_row = card ? shown_row(*card, kShaderMetallic) : nullptr;
    if (!check(metallic_row != nullptr, "card Metallic row")) break;
    auto* field = metallic_row->number();
    const auto scene = card->graphicsProxyWidget()->mapToScene(QPointF(field->mapTo(card, field->rect().center())));
    canvas->centerOn(scene);
    settle();
    auto* window = canvas->viewport()->window()->windowHandle();
    const auto send = [&](QPoint local, Qt::MouseButtons buttons, QEvent::Type type) {
      const auto global = canvas->viewport()->mapToGlobal(local);
      const auto at = QHighDpi::toNativeLocalPosition(QPointF(window->mapFromGlobal(global)), window);
      const auto screen = QHighDpi::toNativeGlobalPosition(QPointF(global), window);
      QWindowSystemInterface::handleMouseEvent(window, timestamp += 20, at, screen, buttons, Qt::LeftButton, type);
      settle();
    };
    const auto start = canvas->mapFromScene(scene);
    timestamp += 2000;  // not a double-click with an earlier click
    const double before = value(kShaderMetallic);
    send(start, Qt::LeftButton, QEvent::MouseButtonPress);
    for (int step = 1; step <= 5; ++step) send(start + QPoint(step * 6, 0), Qt::LeftButton, QEvent::MouseMove);
    const double dragged = field->value();
    send(start + QPoint(30, 0), Qt::NoButton, QEvent::MouseButtonRelease);
    sync_panels();
    settle();
    const double after = value(kShaderMetallic);
    if (!check(dragged > before + 1e-6 && std::abs(after - dragged) < 1e-6,
               zoom == 1.0 ? "dragging a card field scrubs it" : "dragging a zoomed-out card field scrubs it"))
      std::fprintf(stderr, "Material graph typing: zoom %g Metallic %g -> %g while dragging -> %g on release\n",
                   zoom, before, dragged, after);
  }
  canvas->setTransform(QTransform{});
  (void)editor_.session.new_document();
  sync_panels();
  return passed;
}

}  // namespace vecto_desktop
