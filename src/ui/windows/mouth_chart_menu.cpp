#include "mouth_chart_menu.hpp"
#include "drawing_thumbnails.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtWidgets/QApplication>
#include "product_dialog.hpp"
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace vecto::ui::windows {
namespace {
using Command = std::function<void(core::ActionResult)>;

const core::MouthChart* chart_of(const core::Document& document, const core::Uuid& layer) {
  const auto* group = document.find_group(layer);
  return group && group->drawing_sheet && group->drawing_sheet->mouth_chart ? &*group->drawing_sheet->mouth_chart : nullptr;
}

QString name_of(const core::Document& document, const core::Uuid& id) {
  const auto* object = document.object_of(id);
  return object ? QString::fromStdString(object->name) : QString{};
}

std::vector<core::Uuid> dialogue_sources(const core::Document& document, const core::Uuid& board) {
  std::vector<core::Uuid> sources;
  const auto visit = [&](auto&& self, const core::Uuid& id) -> void {
    if (core::is_dialogue_source(document, id)) sources.push_back(id);
    if (const auto* children = document.children_of(id)) for (const auto& child : *children) self(self, child);
  };
  if (const auto* artboard = document.find_artboard(board)) for (const auto& child : artboard->children) visit(visit, child);
  return sources;
}

void edit_chart(core::EditorServices& editor, const core::Uuid& layer, const Command& command,
                const std::function<void(core::MouthChart&)>& change) {
  const auto* chart = chart_of(editor.session.document(), layer);
  if (!chart) return;
  auto value = *chart;
  change(value);
  command(editor.drawing_layers.set_mouth_chart(layer, std::move(value)));
}

std::optional<QString> ask_label(QString title, QString text) {
  const auto label = prompt_text(QApplication::activeWindow(), title, QStringLiteral("Phoneme label"), text).value_or(QString{}).trimmed();
  if (label.isEmpty()) return std::nullopt;
  return label;
}
}  // namespace

void populate_phoneme_menu(QMenu& menu, core::EditorServices& editor, const core::Uuid& layer, std::size_t index,
                           DrawingThumbnails& thumbnails, const Command& command) {
  const auto& document = editor.session.document();
  const auto* chart = chart_of(document, layer);
  if (!chart || index >= chart->phonemes.size()) return;
  const auto assigned = chart->phonemes[index].drawing;
  const auto assign = [&editor, layer, index, command](core::Uuid drawing) {
    edit_chart(editor, layer, command, [&](core::MouthChart& value) { value.phonemes[index].drawing = drawing; });
  };
  const auto* sheet = &*document.find_group(layer)->drawing_sheet;
  const auto shown = core::exposed_drawing(*sheet, editor.timeline.current_frame());
  menu.addAction(QStringLiteral("Use Drawing at Playhead"), [assign, shown] { assign(shown); })->setEnabled(!shown.text().empty());
  menu.addSeparator();
  const auto& children = document.find_group(layer)->children;
  for (std::size_t i = 0; i < children.size(); ++i) {
    auto* action = menu.addAction(QStringLiteral("%1  %2").arg(i + 1).arg(name_of(document, children[i])),
                                  [assign, id = children[i]] { assign(id); });
    action->setCheckable(true);
    action->setChecked(children[i] == assigned);
    if (const auto pixmap = thumbnails.thumbnail(children[i], DrawingThumbnails::kSmall); !pixmap.isNull()) action->setIcon(QIcon(pixmap));
  }
  menu.setStyleSheet(QStringLiteral("QMenu { icon-size: 48px; }"));
  auto* none = menu.addAction(QStringLiteral("No Drawing"), [assign] { assign({}); });
  none->setCheckable(true);
  none->setChecked(assigned.text().empty());
  menu.addSeparator();
  menu.addAction(QStringLiteral("Rename…"), [&editor, layer, index, command, text = QString::fromStdString(chart->phonemes[index].label)] {
    if (const auto label = ask_label(QStringLiteral("Rename Phoneme"), text))
      edit_chart(editor, layer, command, [&](core::MouthChart& value) { value.phonemes[index].label = label->toStdString(); });
  });
  menu.addAction(QStringLiteral("Remove Phoneme"), [&editor, layer, index, command] {
    edit_chart(editor, layer, command, [&](core::MouthChart& value) {
      value.phonemes.erase(value.phonemes.begin() + std::ptrdiff_t(index));
    });
  });
}

void populate_mouth_chart_menu(QMenu& menu, core::EditorServices& editor, const core::Uuid& layer,
                               DrawingThumbnails& thumbnails, const Command& command) {
  const auto& document = editor.session.document();
  const auto* chart = chart_of(document, layer);
  if (!chart) {
    menu.addAction(QStringLiteral("New Mouth Chart"), [&editor, layer, command] {
      const auto& document = editor.session.document();
      auto value = core::preston_blair_mouth_chart();
      for (const auto& child : document.find_group(layer)->children)
        for (auto& phoneme : value.phonemes)
          if (phoneme.drawing.text().empty() &&
              name_of(document, child).compare(QString::fromStdString(phoneme.label), Qt::CaseInsensitive) == 0)
            phoneme.drawing = child;
      if (const auto sources = dialogue_sources(document, editor.session.active_artboard_id()); sources.size() == 1)
        value.dialogue = sources.front();
      command(editor.drawing_layers.set_mouth_chart(layer, std::move(value)));
    })->setToolTip(QStringLiteral("Preston Blair's ten mouths; keys 1-9 and 0 place them at the playhead"));
    return;
  }
  for (std::size_t i = 0; i < chart->phonemes.size(); ++i) {
    const auto& phoneme = chart->phonemes[i];
    const auto key = i < 10 ? QString::number((i + 1) % 10) + QStringLiteral("  ") : QString{};
    const auto& children = document.find_group(layer)->children;
    const auto drawing = std::ranges::find(children, phoneme.drawing);
    const auto target = drawing == children.end() ? QStringLiteral("no drawing")
        : QStringLiteral("%1 %2").arg(drawing - children.begin() + 1).arg(name_of(document, phoneme.drawing));
    auto* submenu = menu.addMenu(QStringLiteral("%1%2  →  %3").arg(key, QString::fromStdString(phoneme.label), target));
    populate_phoneme_menu(*submenu, editor, layer, i, thumbnails, command);
  }
  menu.addAction(QStringLiteral("Add Phoneme…"), [&editor, layer, command] {
    if (const auto label = ask_label(QStringLiteral("Add Phoneme"), {}))
      edit_chart(editor, layer, command, [&](core::MouthChart& value) { value.phonemes.push_back({label->toStdString(), {}}); });
  });
  menu.addSeparator();
  auto* dialogue = menu.addMenu(QStringLiteral("Dialogue Audio"));
  const auto pick = [&editor, layer, command](core::Uuid source) {
    edit_chart(editor, layer, command, [&](core::MouthChart& value) { value.dialogue = source; });
  };
  auto* none = dialogue->addAction(QStringLiteral("None"), [pick] { pick({}); });
  none->setCheckable(true);
  none->setChecked(chart->dialogue.text().empty());
  for (const auto& source : dialogue_sources(document, editor.session.active_artboard_id())) {
    auto* action = dialogue->addAction(name_of(document, source), [pick, source] { pick(source); });
    action->setCheckable(true);
    action->setChecked(source == chart->dialogue);
  }
  menu.addAction(QStringLiteral("Remove Mouth Chart"),
                 [&editor, layer, command] { command(editor.drawing_layers.set_mouth_chart(layer, std::nullopt)); });
}

core::ActionResult audition_drawing_timing(core::EditorServices& editor) {
  const auto& document = editor.session.document();
  std::optional<std::pair<std::int32_t, std::int32_t>> span;
  const auto extend = [&](const core::Uuid& layer, double frame) {
    const auto* group = document.find_group(layer);
    if (!group || !group->drawing_sheet) return;
    const auto index = core::drawing_exposure_at(*group->drawing_sheet, frame);
    if (!index) return;
    const auto& exposure = group->drawing_sheet->exposures[*index];
    span = span ? std::pair{std::min(span->first, exposure.start), std::max(span->second, exposure.end)}
                : std::pair{exposure.start, exposure.end};
  };
  for (const auto& ref : editor.timeline.timeline_selection().exposures) extend(ref.layer, ref.start);
  if (!span)
    for (const auto& layer : editor.drawing_layers.selected_drawing_layers())
      if (extend(layer, editor.timeline.current_frame()); span) break;
  if (!span) return {false, "Select exposures or move to an exposed drawing to audition"};
  return editor.timeline.audition_frames(span->first, span->second);
}
}  // namespace vecto::ui::windows
