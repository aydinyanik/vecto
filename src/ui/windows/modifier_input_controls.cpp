#include "inspector_refresh.hpp"
#include "modifier_input_controls.hpp"

#include "attribute_group_header.hpp"
#include "component_animation_controls.hpp"
#include "menu_button.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "selection_set_reference_ui.hpp"
#include "ui_theme.hpp"
#include "ui_icons.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QSignalBlocker>
#include <QtCore/QStringListModel>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QAbstractItemView>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QCompleter>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <memory>

namespace vecto::ui::windows {
namespace {

QString text(std::string_view value) { return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size())); }

const QStringList kOperationLabels{QStringLiteral("Add"), QStringLiteral("Subtract"), QStringLiteral("Intersect"),
                                   QStringLiteral("Exclude")};

// The choice a text value names, as a combo index; -1 when mixed or unknown.
template <std::size_t N>
int choice_index(const std::optional<core::AnimationValue>& value, const std::array<std::string_view, N>& names) {
  const auto* name = value ? std::get_if<std::string>(&*value) : nullptr;
  if (!name) return -1;
  const auto found = std::ranges::find(names, *name);
  return found == names.end() ? -1 : static_cast<int>(found - names.begin());
}

class DropFilter final : public QObject {
 public:
  DropFilter(QObject* parent, std::function<void(const core::SelectionSetRef&)> dropped)
      : QObject(parent), dropped_(std::move(dropped)) {}
 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove) {
      auto* drag = static_cast<QDragMoveEvent*>(event);
      if (!selection_set_from_mime(drag->mimeData())) return QObject::eventFilter(watched, event);
      drag->acceptProposedAction();
      return true;
    }
    if (event->type() == QEvent::Drop) {
      auto* drop = static_cast<QDropEvent*>(event);
      const auto ref = selection_set_from_mime(drop->mimeData());
      if (!ref) return QObject::eventFilter(watched, event);
      drop->acceptProposedAction();
      dropped_(*ref);
      return true;
    }
    return QObject::eventFilter(watched, event);
  }
 private:
  std::function<void(const core::SelectionSetRef&)> dropped_;
};

// Refreshes a field's suggestions when it gains focus and lists all of them when
// a field that is empty or reads * (any name) is clicked.
class SuggestionTrigger final : public QObject {
 public:
  SuggestionTrigger(QLineEdit* field, std::function<void()> refill, std::function<void()> show_all)
      : QObject(field), refill_(std::move(refill)), show_all_(std::move(show_all)) {}
 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (event->type() == QEvent::FocusIn) refill_();
    if (event->type() == QEvent::MouseButtonRelease) {
      const auto value = static_cast<QLineEdit*>(watched)->text().trimmed();
      if (value.isEmpty() || value == QStringLiteral("*")) show_all_();
    }
    return QObject::eventFilter(watched, event);
  }
 private:
  std::function<void()> refill_, show_all_;
};

// Runs `tab` before Tab's own handling, which then moves focus as usual. Installed on
// the field and on the open suggestion list, after QCompleter's filter so it runs first.
class TabCompletion final : public QObject {
 public:
  TabCompletion(QObject* parent, std::function<void()> tab) : QObject(parent), tab_(std::move(tab)) {}
 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (event->type() == QEvent::KeyPress) {
      const auto* key = static_cast<QKeyEvent*>(event);
      if (key->key() == Qt::Key_Tab && !(key->modifiers() & ~Qt::KeypadModifier)) tab_();
    }
    return QObject::eventFilter(watched, event);
  }
 private:
  std::function<void()> tab_;
};

}  // namespace

ModifierInputControls::ModifierInputControls(core::EditorServices& editor, std::function<void()> committed,
                                             std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), committed_(std::move(committed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("ModifierInputControls"));
  setAcceptDrops(true);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(8, 8, 8, 8);
  layout_->setSpacing(0);
  layout_->addStretch(1);
}

std::vector<core::Uuid> ModifierInputControls::owners() const {
  std::vector<core::Uuid> result;
  for (const auto& id : editor_.session.inspected_selection().ordered)
    if (core::modifier_input(editor_.session.document(), id)) result.push_back(id);
  return result;
}

const core::ModifierInput* ModifierInputControls::stored(const core::Uuid& owner) const {
  return core::modifier_input(editor_.session.document(), owner);
}

void ModifierInputControls::refresh() {
  std::vector<std::string> structure;
  for (const auto& owner : owners()) {
    structure.push_back(owner.text() + (core::modifier_input_per_contour(editor_.session.document(), owner) ? "/c" : "/p"));
    for (const auto& row : stored(owner)->rows) structure.push_back(row.id.text());
  }
  if (refresh_.update(editor_, {}, std::move(structure), true)) return;
  rebuild();
}

void ModifierInputControls::rebuild() {
  if (content_) {
    content_->hide();
    content_->deleteLater();
  }
  content_ = new QWidget(this);
  auto* layout = new QVBoxLayout(content_);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(6);
  layout_->insertWidget(0, content_);
  const auto edited = owners();
  if (edited.empty()) return;
  auto* sets = new AttributeGroupTitle(QStringLiteral("Selection Sets"), content_);
  sets->setObjectName(QStringLiteral("input.sets.heading"));
  layout->addWidget(sets);
  const auto rows = stored(edited.front())->rows.size();
  for (std::size_t index = 0; index < rows; ++index) build_row(*layout, index);

  auto* add = new MenuButton(content_);
  add->setObjectName(QStringLiteral("InputAddRow"));
  add->setText(QStringLiteral("Add Row"));
  add->setAccessibleName(QStringLiteral("Add Input row"));
  add->setToolTip(QStringLiteral("Add a row for a selection set that reaches this modifier, or an empty row. "
                                 "Picking an output marked (off) switches it on. "
                                 "Dropping a Selection Set row from the Object Manager also adds it."));
  add->setPopupMode(QToolButton::InstantPopup);
  auto* menu = new QMenu(add);
  add->setMenu(menu);
  connect(menu, &QMenu::aboutToShow, menu, [this, menu] {
    menu->clear();
    const auto names = catalog();
    for (const auto& entry : names) {
      auto label = entry.owners.size() == 1
          ? QStringLiteral("%1 · %2").arg(text(entry.name), text(entry.owners.front()))
          : QStringLiteral("%1 · %2 objects").arg(text(entry.name)).arg(entry.owners.size());
      if (!entry.published) label += QStringLiteral(" (off)");
      connect(menu->addAction(label), &QAction::triggered, this, [this, name = entry.name] { add_row(name); });
    }
    if (names.empty()) menu->addAction(QStringLiteral("No selection sets reach this modifier"))->setEnabled(false);
    menu->addSeparator();
    connect(menu->addAction(QStringLiteral("Empty Row")), &QAction::triggered, this, [this] { add_row({}); });
  });
  layout->addWidget(add, 0, Qt::AlignLeft);
  // Selection Set Fields have rows only; Unselected and Contour Match restrict modifiers.
  if (std::ranges::any_of(edited, [&](const auto& owner) {
        return core::modifier_input_restricts(editor_.session.document(), owner); }))
    build_options(*layout);
}

void ModifierInputControls::build_row(QVBoxLayout& layout, std::size_t index) {
  auto* row = new QWidget(content_);
  row->setObjectName(QStringLiteral("InputRow_%1").arg(index));
  auto* grid = new QGridLayout(row);
  grid->setContentsMargins(0, 4, 0, 4);
  grid->setHorizontalSpacing(6);
  grid->setVerticalSpacing(4);
  const auto key = [this, index](QWidget* field, std::string member) {
    auto* button = component_key(editor_, field->accessibleName(), [this, index, member] {
      return addresses(index, member);
    }, committed_, failed_, field, field);
    button->hide();
    return button;
  };

  auto* enabled = new MixedStateCheckBox({}, row, true);
  enabled->setObjectName(QStringLiteral("InputRowEnabled_%1").arg(index));
  enabled->setAccessibleName(QStringLiteral("Enable Input row %1").arg(index + 1));
  enabled->setToolTip(QStringLiteral("Use this row"));
  auto* enabled_key = key(enabled, "enabled");
  bind_property_default(enabled, true, [this, index](bool on) { edit_row(index, [on](auto& value) { value.enabled = on; }); });
  connect(enabled, &QCheckBox::clicked, this, [this, index](bool on) {
    edit_row(index, [on](auto& value) { value.enabled = on; });
  });

  auto* operation = new QComboBox(row);
  operation->setObjectName(QStringLiteral("InputRowOperation_%1").arg(index));
  operation->setAccessibleName(QStringLiteral("Input row %1 operation").arg(index + 1));
  operation->setToolTip(QStringLiteral("Add, remove, keep only the overlap with, or toggle the rows above"));
  operation->addItems(kOperationLabels);
  auto* operation_key = key(operation, "operation");
  initialize_property(operation, 0);
  connect(operation, &QComboBox::activated, this, [this, index](int choice) {
    edit_row(index, [choice](auto& value) { value.operation = static_cast<core::InputOperation>(choice); });
  });

  auto* invert = new MixedStateCheckBox(QStringLiteral("Invert"), row, false);
  invert->setObjectName(QStringLiteral("InputRowInvert_%1").arg(index));
  invert->setAccessibleName(QStringLiteral("Invert Input row %1").arg(index + 1));
  invert->setToolTip(QStringLiteral("Use everything this row's sets do not select"));
  auto* invert_key = key(invert, "invert");
  bind_property_default(invert, false, [this, index](bool on) { edit_row(index, [on](auto& value) { value.invert = on; }); });
  connect(invert, &QCheckBox::clicked, this, [this, index](bool on) {
    edit_row(index, [on](auto& value) { value.invert = on; });
  });

  const auto move = [this, index](int step) {
    apply([index, step](core::ModifierInput& input, const core::Uuid&) {
      const auto target = static_cast<std::ptrdiff_t>(index) + step;
      if (index < input.rows.size() && target >= 0 && target < static_cast<std::ptrdiff_t>(input.rows.size()))
        std::swap(input.rows[index], input.rows[static_cast<std::size_t>(target)]);
    });
  };
  const auto count = stored(owners().front())->rows.size();
  auto* actions = new QWidget(row);
  auto* buttons = new QHBoxLayout(actions);
  buttons->setContentsMargins(0, 0, 0, 0);
  buttons->setSpacing(2);
  const auto action = [&](QStringView icon, const QString& name, const QString& tooltip, bool enabled,
                          bool destructive = false) {
    auto* button = new QToolButton(actions);
    button->setObjectName(name.arg(index));
    button->setProperty("destructiveIcon", destructive);
    set_icon_button(button, icon, tooltip, {16, 16});
    button->setEnabled(enabled);
    buttons->addWidget(button);
    return button;
  };
  connect(action(u"arrow-up", QStringLiteral("InputRowUp_%1"), QStringLiteral("Move this row up"), index > 0),
          &QToolButton::clicked, this, [move] { move(-1); });
  connect(action(u"arrow-down", QStringLiteral("InputRowDown_%1"), QStringLiteral("Move this row down"), index + 1 < count),
          &QToolButton::clicked, this, [move] { move(1); });
  connect(action(u"trash-2", QStringLiteral("InputRowRemove_%1"), QStringLiteral("Remove this row"), true, true), &QToolButton::clicked, this, [this, index] {
    apply([index](core::ModifierInput& input, const core::Uuid&) {
      if (index < input.rows.size()) input.rows.erase(input.rows.begin() + static_cast<std::ptrdiff_t>(index));
    });
  });

  grid->addWidget(enabled, 0, 0);
  grid->addWidget(operation, 0, 1);
  grid->addWidget(invert, 0, 2);
  grid->addWidget(actions, 0, 3, Qt::AlignRight);
  grid->setColumnStretch(1, 1);

  const auto pattern_field = [&](bool objects) {
    auto* field = new QLineEdit(row);
    field->setObjectName(objects ? QStringLiteral("InputRowObjects_%1").arg(index) : QStringLiteral("InputRowSet_%1").arg(index));
    field->setAccessibleName(objects ? QStringLiteral("Input row %1 object names").arg(index + 1)
                                     : QStringLiteral("Input row %1 selection set names").arg(index + 1));
    field->setToolTip(objects
        ? QStringLiteral("Names of the objects whose sets this row reads; * and ? are wildcards, case is ignored")
        : QStringLiteral("Names of the selection sets this row reads; * and ? are wildcards, case is ignored. "
                         "Drop a Selection Set row here to use its name."));
    initialize_property(field, objects ? QStringLiteral("*") : QString{});
    connect(field, &QLineEdit::editingFinished, this, [this, field, index, objects] {
      const auto value = field->text().toStdString();
      if (pattern(index, objects) == value) return;
      edit_row(index, [&](auto& row_value) { (objects ? row_value.object_pattern : row_value.set_pattern) = value; });
    });
    bind_authored_key(editor_, {.animatable = false, .property = objects ? "input.row.objects" : "input.row.set"},
                      committed_, failed_, field, row);
    return field;
  };
  auto* set = pattern_field(false);
  auto* objects = pattern_field(true);
  accept_set_drops(set, index);
  suggest_names(set, index, false);
  suggest_names(objects, index, true);
  grid->addWidget(new QLabel(QStringLiteral("Set"), row), 1, 0);
  grid->addWidget(set, 1, 1, 1, 3);
  grid->addWidget(new QLabel(QStringLiteral("Objects"), row), 2, 0);
  grid->addWidget(objects, 2, 1, 1, 3);
  auto* diagnostic = new QLabel(QStringLiteral("No matches in input"), row);
  diagnostic->setObjectName(QStringLiteral("InputRowNoMatches_%1").arg(index));
  diagnostic->setEnabled(false);
  grid->addWidget(diagnostic, 3, 1, 1, 3);

  refresh_.bind_sampled([=, this] {
    const QSignalBlocker block_enabled(enabled), block_operation(operation), block_invert(invert);
    const auto on = shown(index, "enabled");
    enabled->setCheckState(!on ? Qt::PartiallyChecked : std::get<bool>(*on) ? Qt::Checked : Qt::Unchecked);
    enabled->setProperty("vectoMixed", !on);
    set_combo_mixed(*operation, !shown(index, "operation"), choice_index(shown(index, "operation"), core::kInputOperationNames));
    const auto inverted = shown(index, "invert");
    invert->setCheckState(!inverted ? Qt::PartiallyChecked : std::get<bool>(*inverted) ? Qt::Checked : Qt::Unchecked);
    invert->setProperty("vectoMixed", !inverted);
    for (auto* button : {enabled_key, operation_key, invert_key}) button->refresh();
    for (const bool is_objects : {false, true}) {
      auto* field = is_objects ? objects : set;
      if (InspectorRefresh::preserve_pending_input(field, editor_)) continue;
      const QSignalBlocker block_field(field);
      const auto value = pattern(index, is_objects);
      field->setText(value ? QString::fromStdString(*value) : QString{});
      field->setPlaceholderText(value ? QString{} : QStringLiteral("Mixed"));
      field->setProperty("vectoMixed", !value);
    }
    diagnostic->setVisible(!row_matches(index));
  });
  layout.addWidget(row);
}

void ModifierInputControls::build_options(QVBoxLayout& layout) {
  auto* heading = new AttributeGroupTitle(QStringLiteral("Options"), content_);
  heading->setObjectName(QStringLiteral("input.options.heading"));
  layout.addWidget(heading);
  auto* options = new QWidget(content_);
  auto* form = new QFormLayout(options);
  form->setContentsMargins(0, 0, 0, 0);
  const auto choice = [&](QString label, QStringList items, std::string property, auto set_member, auto names, QString tip) {
    auto* combo = new QComboBox(options);
    combo->setObjectName(QStringLiteral("Input_") + QString::fromStdString(property));
    combo->setAccessibleName(label);
    combo->setToolTip(tip);
    combo->addItems(items);
    initialize_property(combo, 0);
    connect(combo, &QComboBox::activated, this, [this, set_member](int index) {
      apply([&](core::ModifierInput& input, const core::Uuid&) { set_member(input, index); });
    });
    auto* key = component_key(editor_, label, [this, property] { return addresses(std::nullopt, property); },
                              committed_, failed_, combo, combo);
    key->hide();
    refresh_.bind_sampled([=, this] {
      const QSignalBlocker blocker(combo);
      const auto value = shown(std::nullopt, property);
      set_combo_mixed(*combo, !value, choice_index(value, names));
      key->refresh();
    });
    form->addRow(label, combo);
  };
  choice(QStringLiteral("Unselected"), {QStringLiteral("Keep"), QStringLiteral("Remove")}, std::string(core::kInputUnselected),
         [](core::ModifierInput& input, int index) { input.unselected = static_cast<core::InputUnselected>(index); },
         core::kInputUnselectedNames,
         QStringLiteral("Keep passes the parts the rows do not select through unchanged; Remove drops them"));
  if (std::ranges::any_of(owners(), [&](const auto& owner) {
        return core::modifier_input_per_contour(editor_.session.document(), owner); }))
    choice(QStringLiteral("Contour Match"), {QStringLiteral("Any Point"), QStringLiteral("All Points")},
           std::string(core::kInputContourMatch),
           [](core::ModifierInput& input, int index) { input.contour_match = static_cast<core::InputContourMatch>(index); },
           core::kInputContourMatchNames,
           QStringLiteral("Which contours a set selects: those with any selected point, or only those with all. "
                          "Transform, Vertex Bevel, Weld, Subdivide, Segmentize, Resampler and Extend Curve "
                          "read a point set by its points instead"));
  layout.addWidget(options);
}

void ModifierInputControls::apply(const std::function<void(core::ModifierInput&, const core::Uuid&)>& change) {
  std::vector<std::pair<core::Uuid, core::ModifierInput>> inputs;
  for (const auto& owner : owners()) {
    auto input = *stored(owner);
    change(input, owner);
    inputs.emplace_back(owner, std::move(input));
  }
  if (!inputs.empty()) finish(editor_.fields.set_modifier_inputs(std::move(inputs)));
}

void ModifierInputControls::edit_row(std::size_t index, const std::function<void(core::InputRow&)>& change) {
  apply([&](core::ModifierInput& input, const core::Uuid&) {
    if (index < input.rows.size()) change(input.rows[index]);
  });
}

void ModifierInputControls::add_row(std::string set_pattern) {
  apply([&](core::ModifierInput& input, const core::Uuid&) {
    if (input.rows.size() >= core::kMaxInputRows) return;
    core::InputRow row;
    row.set_pattern = set_pattern;
    input.rows.push_back(std::move(row));
  });
}

std::vector<core::AnimationPropertyAddress> ModifierInputControls::addresses(std::optional<std::size_t> row,
                                                                             std::string_view member) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& owner : owners()) {
    const auto& rows = stored(owner)->rows;
    if (!row) {
      if (core::modifier_input_restricts(editor_.session.document(), owner) &&
          (member != core::kInputContourMatch || core::modifier_input_per_contour(editor_.session.document(), owner)))
        result.push_back({owner, std::string(member)});
    } else if (*row < rows.size()) {
      result.push_back({owner, core::input_row_property(rows[*row].id, member)});
    }
  }
  return result;
}

std::optional<core::AnimationValue> ModifierInputControls::shown(std::optional<std::size_t> row,
                                                                 std::string_view member) const {
  std::optional<core::AnimationValue> result;
  for (const auto& address : addresses(row, member)) {
    const auto value = core::animation_base_value(editor_.session.displayed_document(), address.owner, address.property);
    if (!value || (result && *result != *value)) return std::nullopt;
    result = value;
  }
  return result;
}

std::optional<std::string> ModifierInputControls::pattern(std::size_t row, bool objects) const {
  std::optional<std::string> result;
  for (const auto& owner : owners()) {
    const auto& rows = stored(owner)->rows;
    if (row >= rows.size()) continue;
    const auto& value = objects ? rows[row].object_pattern : rows[row].set_pattern;
    if (result && *result != value) return std::nullopt;
    result = value;
  }
  return result;
}

bool ModifierInputControls::row_matches(std::size_t row) const {
  return std::ranges::any_of(owners(), [&](const auto& owner) {
    const auto& rows = stored(owner)->rows;
    return row < rows.size() &&
        core::input_row_matches(rows[row], core::input_set_catalog(editor_.session.document(), owner));
  });
}

std::vector<core::InputSetName> ModifierInputControls::catalog() const {
  std::vector<core::InputSetName> names;
  const auto& document = editor_.session.document();
  // Modifiers also list outputs that are off; naming one switches it on (publish_named_outputs).
  for (const auto& owner : owners())
    for (auto& entry : core::input_set_catalog(document, owner, core::modifier_input_restricts(document, owner)))
      if (std::ranges::none_of(names, [&](const auto& known) { return known.name == entry.name; }))
        names.push_back(std::move(entry));
  return names;
}

void ModifierInputControls::suggest_names(QLineEdit* field, std::size_t row, bool objects) {
  auto* names = new QStringListModel(field);
  auto* completer = new QCompleter(names, field);
  completer->setCaseSensitivity(Qt::CaseInsensitive);
  completer->setFilterMode(Qt::MatchContains);
  completer->setMaxVisibleItems(12);
  completer->popup()->setObjectName(QStringLiteral("InputNameSuggestions"));
  set_themed_style_sheet(*completer->popup(), QStringLiteral(
      "QListView#InputNameSuggestions{background:#242424;color:#CCCCCC;border:1px solid #484A45;outline:0;padding:2px;}"
      "QListView#InputNameSuggestions::item{padding:3px 6px;border-radius:3px;}"
      "QListView#InputNameSuggestions::item:selected{background:#493729;color:#EEEEEE;}") + standard_scrollbar_theme());
  // Driven here rather than by QLineEdit::setCompleter: a popup that opens while a
  // key is held takes the keyboard and ends its auto-repeat, so deleting never opens it.
  completer->setWidget(field);
  const auto refill = [this, names, objects] {
    QStringList list;
    for (const auto& entry : catalog()) {
      if (!objects) list << text(entry.name);
      else for (const auto& owner : entry.owners) if (!list.contains(text(owner))) list << text(owner);
    }
    if (list != names->stringList()) names->setStringList(list);
  };
  const auto show_all = [refill, completer] {
    refill();
    completer->setCompletionPrefix({});
    completer->complete();
  };
  auto last = std::make_shared<QString>();
  field->installEventFilter(new SuggestionTrigger(field, [refill, last, field] {
    refill();
    *last = field->text();
  }, show_all));
  // Typing filters the names; clearing the field lists all of them again.
  connect(field, &QLineEdit::textEdited, completer, [completer, show_all, last](const QString& value) {
    const bool deleting = value.size() < last->size();
    *last = value;
    if (value.isEmpty()) return show_all();
    completer->setCompletionPrefix(value);
    if (!deleting || completer->popup()->isVisible()) completer->complete();
  });
  const auto commit = [this, field, row, objects, last](const QString& value) {
    field->setText(value);
    *last = value;
    const auto name = value.toStdString();
    if (pattern(row, objects) != name)
      edit_row(row, [&](auto& row_value) { (objects ? row_value.object_pattern : row_value.set_pattern) = name; });
  };
  connect(completer, qOverload<const QString&>(&QCompleter::activated), this, commit);
  // Tab takes the highlighted name, else the best match for the typed text (the same
  // name, then one starting with it, then the first containing it), and commits it.
  // Text matching no name is left as typed (a wildcard pattern).
  const auto tab = [field, completer, commit] {
    auto* popup = completer->popup();
    QString choice;
    if (popup->isVisible() && popup->currentIndex().isValid()) {
      choice = popup->currentIndex().data().toString();
    } else if (!field->text().isEmpty()) {
      const auto typed = field->text();
      completer->setCompletionPrefix(typed);
      int rank = 3;
      for (int index = 0; completer->setCurrentRow(index); ++index) {
        const auto name = completer->currentCompletion();
        const int match = name.compare(typed, Qt::CaseInsensitive) == 0 ? 0
            : name.startsWith(typed, Qt::CaseInsensitive) ? 1 : 2;
        if (match < rank) { rank = match; choice = name; }
      }
    }
    popup->hide();
    // Without a name, Tab's focus change commits the typed text (editingFinished).
    if (!choice.isEmpty()) commit(choice);
  };
  field->installEventFilter(new TabCompletion(field, tab));
  completer->popup()->installEventFilter(new TabCompletion(completer->popup(), tab));
}

void ModifierInputControls::accept_set_drops(QLineEdit* field, std::size_t row) {
  field->setAcceptDrops(true);
  field->installEventFilter(new DropFilter(field, [this, row](const core::SelectionSetRef& ref) {
    const auto name = core::selection_set_display_name(editor_.session.document(), ref);
    if (!name.empty()) edit_row(row, [&](auto& value) { value.set_pattern = name; });
  }));
}

void ModifierInputControls::dragEnterEvent(QDragEnterEvent* event) {
  if (selection_set_from_mime(event->mimeData()) && !owners().empty()) event->acceptProposedAction();
  else QWidget::dragEnterEvent(event);
}

void ModifierInputControls::dropEvent(QDropEvent* event) {
  const auto ref = selection_set_from_mime(event->mimeData());
  if (!ref) return QWidget::dropEvent(event);
  event->acceptProposedAction();
  const auto name = core::selection_set_display_name(editor_.session.document(), *ref);
  if (!name.empty()) add_row(name);
}

void ModifierInputControls::finish(core::ActionResult result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else committed_();
}

}  // namespace vecto::ui::windows
