#include "character_controls.hpp"

#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "attribute_list_row.hpp"
#include "attribute_tooltips.hpp"
#include "character_edit_state.hpp"
#include "character_pose_controls.hpp"
#include "character_template_controls.hpp"
#include "collapsible_attribute_section.hpp"  // GAME-046
#include "product_dialog.hpp"
#include "retarget_window.hpp"
#include "rig_synonym_settings.hpp"
#include "ui_icons.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace vecto::ui::windows {
namespace {

QString text_of(std::string_view text) { return QString::fromUtf8(text.data(), qsizetype(text.size())); }

QString part_name(const core::Document& document, const core::Uuid& id) {
  const auto name = document.name_of(id);
  return name.empty() ? QStringLiteral("Unnamed") : text_of(name);
}

QString length_text(double length) { return QStringLiteral("%1 px").arg(std::round(length)); }

QString source_text(core::CharacterChainSource source) {
  switch (source) {
    case core::CharacterChainSource::ik_chain: return QStringLiteral("from its IK Chain tag");
    case core::CharacterChainSource::names: return QStringLiteral("from part names");
    case core::CharacterChainSource::structure: return QStringLiteral("from the hierarchy");
    case core::CharacterChainSource::placement: return QStringLiteral("from placement");
  }
  return {};
}

std::string folded(std::string_view text) {
  std::string result(text);
  for (auto& c : result) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return result;
}

// A name not yet used by `taken` (any case): `base`, else `base 2`, `base 3`...
std::string unique_name(const std::string& base, const std::vector<std::string>& taken) {
  const auto used = [&](const std::string& name) {
    return std::ranges::any_of(taken, [&](const std::string& other) { return folded(other) == folded(name); });
  };
  if (!used(base)) return base;
  for (int i = 2;; ++i)
    if (const auto name = base + " " + std::to_string(i); !used(name)) return name;
}

std::vector<std::string> chain_names(const core::CharacterDefinition& definition) {
  std::vector<std::string> names;
  for (const auto& chain : definition.chains) names.push_back(chain.name);
  return names;
}

// A chain name from its parts' names ("Left Leg"), else "Chain".
std::string chain_name_for(const core::Document& document, const std::vector<core::Uuid>& parts) {
  const auto synonyms = installed_rig_synonyms();
  std::map<std::string, int> labels;
  int left = 0, right = 0;
  for (const auto& part : parts) {
    const auto meaning = core::rig_name_meaning(document.name_of(part), synonyms);
    if (meaning.group && !meaning.group->chain.empty() && meaning.group->chain != "root") ++labels[meaning.group->chain];
    left += meaning.side == core::RigSide::left;
    right += meaning.side == core::RigSide::right;
  }
  if (labels.empty()) return "Chain";
  auto label = std::ranges::max_element(labels, {}, [](const auto& entry) { return entry.second; })->first;
  label[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(label[0])));
  if (left != right) return (left > right ? "Left " : "Right ") + label;
  return label;
}

QString parts_count(std::size_t count) {
  return count == 1 ? QStringLiteral("1 part") : QStringLiteral("%1 parts").arg(count);
}

}  // namespace

void suggest_character_chains(core::EditorServices& editor, const core::Uuid& owner) {
  pending_character_suggestions()[owner] = core::suggest_character(editor.session.document(), owner, installed_rig_synonyms());
  set_character_picking(false);
  character_edit_changed();
}

CharacterControls::CharacterControls(core::EditorServices& editor, std::function<void()> changed,
                                     std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("characterControls"));
  // GAME-046: the shared folding header titles the section (open by default, the Attributes panel
  // remembers the fold); the part line and the definition fold under it.
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  auto* body = new QWidget(this);
  auto* layout = new QVBoxLayout(body);
  layout->setContentsMargins(4, 0, 4, 4);
  auto* section = new CollapsibleAttributeSection(QStringLiteral("Character"), body, this);
  title_ = section->findChild<QToolButton*>(QStringLiteral("attributeSectionHeader"));
  bind_attribute_help(title_, QStringLiteral("character.section"));
  outer->addWidget(section);
  // A selected part shows one line about its chain and a way to the character; the definition is
  // edited on the character root only.
  compact_ = new QWidget(this);
  auto* compact = new QHBoxLayout(compact_);
  compact->setContentsMargins(0, 0, 0, 0);
  compact_text_ = new QLabel(compact_);
  compact_text_->setObjectName(QStringLiteral("character.part"));
  compact_text_->setWordWrap(true);
  compact->addWidget(compact_text_, 1);
  auto* edit_character = new QPushButton(QStringLiteral("Edit Character"), compact_);
  edit_character->setObjectName(QStringLiteral("character.edit"));
  bind_attribute_help(edit_character, QStringLiteral("character.edit"));
  connect(edit_character, &QPushButton::clicked, this, [this] {
    (void)editor_.session.set_selection(owner_);
    changed_();
  });
  compact->addWidget(edit_character);
  layout->addWidget(compact_);
  full_ = new QWidget(this);
  layout->addWidget(full_);
  layout = new QVBoxLayout(full_);
  layout->setContentsMargins(0, 0, 0, 0);
  problem_ = new QLabel(this);
  problem_->setObjectName(QStringLiteral("character.problem"));
  problem_->setWordWrap(true);
  layout->addWidget(problem_);
  pending_ = new QLabel(this);
  pending_->setObjectName(QStringLiteral("character.pending"));
  pending_->setWordWrap(true);
  layout->addWidget(pending_);
  pending_buttons_ = new QWidget(this);
  auto* decide = new QHBoxLayout(pending_buttons_);
  decide->setContentsMargins(0, 0, 0, 0);
  auto* accept = new QPushButton(QStringLiteral("Accept"), pending_buttons_);
  accept->setObjectName(QStringLiteral("character.suggest.accept"));
  bind_attribute_help(accept, QStringLiteral("character.suggest.accept"));
  auto* discard = new QPushButton(QStringLiteral("Discard"), pending_buttons_);
  discard->setObjectName(QStringLiteral("character.suggest.discard"));
  bind_attribute_help(discard, QStringLiteral("character.suggest.discard"));
  decide->addWidget(accept);
  decide->addWidget(discard);
  layout->addWidget(pending_buttons_);
  connect(accept, &QPushButton::clicked, this, [this] {
    const auto found = pending_character_suggestions().find(owner_);
    const auto* current = editor_.session.document().characters.find(owner_);
    if (found == pending_character_suggestions().end() || !current) return;
    auto accepted = found->second.definition;
    // A suggestion replaces the chains, Root and Size; the captured retarget pose stays.
    accepted.retarget_pose = current->retarget_pose;
    accepted.game_export = current->game_export;  // GAME-045: and the Game Export settings
    pending_character_suggestions().erase(found);
    report(editor_.drawing_layers.set_character_definition(std::move(accepted), "Suggest Chains"));
    character_edit_changed();
  });
  connect(discard, &QPushButton::clicked, this, [this] {
    pending_character_suggestions().erase(owner_);
    shown_.reset();
    refresh();
    character_edit_changed();
  });

  auto* form = new QFormLayout;
  form->setContentsMargins(0, 0, 0, 0);
  root_ = new QComboBox(this);
  root_->setObjectName(QStringLiteral("character.root_part"));
  root_->setAccessibleName(QStringLiteral("Character Root"));
  bind_attribute_help(root_, QStringLiteral("character.root_part"));
  form->addRow(QStringLiteral("Root"), root_);
  auto* size_row = new QWidget(this);
  auto* size_line = new QHBoxLayout(size_row);
  size_line->setContentsMargins(0, 0, 0, 0);
  size_ = new QComboBox(size_row);
  size_->setObjectName(QStringLiteral("character.size"));
  size_->setAccessibleName(QStringLiteral("Character Size measure"));
  bind_attribute_help(size_, QStringLiteral("character.size"));
  size_value_ = new QLabel(size_row);
  size_value_->setObjectName(QStringLiteral("character.size.value"));
  size_line->addWidget(size_, 1);
  size_line->addWidget(size_value_);
  form->addRow(QStringLiteral("Size"), size_row);
  layout->addLayout(form);
  connect(root_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    const core::Uuid part{root_->itemData(index).toString().toStdString()};
    edit([&](core::CharacterDefinition& definition) { definition.root_part = part == owner_ ? core::Uuid{} : part; },
         "Set Character Root");
  });
  connect(size_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    const auto data = size_->itemData(index).toString().toStdString();
    edit([&](core::CharacterDefinition& definition) {
      if (data.empty()) {
        definition.size = core::CharacterSizeMeasure::rest_height;
        definition.size_chain = {};
      } else {
        definition.size = core::CharacterSizeMeasure::chain;
        definition.size_chain = core::Uuid{data};
      }
    }, "Set Character Size");
  });

  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Chains"), this));
  auto* chains = new QWidget(this);
  chains_ = new QVBoxLayout(chains);
  chains_->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(chains);
  auto* chain_buttons = new QHBoxLayout;
  suggest_ = new QPushButton(QStringLiteral("Suggest Chains"), this);
  suggest_->setObjectName(QStringLiteral("character.suggest"));
  bind_attribute_help(suggest_, QStringLiteral("character.suggest"));
  add_chain_ = new QPushButton(QStringLiteral("Add Chain"), this);
  add_chain_->setObjectName(QStringLiteral("character.chain.add"));
  bind_attribute_help(add_chain_, QStringLiteral("character.chain.add"));
  chain_buttons->addWidget(suggest_);
  chain_buttons->addWidget(add_chain_);
  // Templates: start from one, save this character as one, export, rename, delete.
  chain_buttons->addWidget(create_character_more_button(editor_, this, {
      [this] { return owner_; },
      [this](const core::ActionResult& result) { report(result); },
      [this] {
        shown_.reset();
        refresh();
      }}));
  layout->addLayout(chain_buttons);
  connect(suggest_, &QPushButton::clicked, this, [this] {
    suggest_character_chains(editor_, owner_);
    shown_.reset();
    refresh();
  });
  // Parts selected inside the character become the new chain; with none selected the chain starts empty
  // and Pick starts, so its parts are clicked on the canvas.
  connect(add_chain_, &QPushButton::clicked, this, [this] {
    const auto selected = selected_parts();
    const auto parts = selected.empty() ? selected : character_chain_through(editor_.session.document(), selected);
    const auto id = core::make_uuid_v7();
    edit([&](core::CharacterDefinition& definition) {
      for (auto& chain : definition.chains) std::erase_if(chain.parts, [&](const core::Uuid& part) {
        return std::ranges::find(parts, part) != parts.end();
      });
      const auto name = unique_name(chain_name_for(editor_.session.document(), parts), chain_names(definition));
      definition.chains.push_back({id, name, parts, false});
    }, "Add Chain");
    const auto* now = editor_.session.document().characters.find(owner_);
    if (!now || std::ranges::none_of(now->chains, [&](const core::CharacterChain& chain) { return chain.id == id; }))
      return;
    auto& state = character_edit_state();
    state.active_chain = id;
    state.expanded.insert(id);
    state.picking = parts.empty();
    shown_.reset();
    refresh();
    character_edit_changed();
  });

  pose_ = new CharacterPoseControls(editor_, [this](const core::ActionResult& result) { report(result); }, this);
  layout->addWidget(pose_);

  // The Retarget window with this character as the target (maps from other characters, and clips to
  // apply) and Remove Definition share the last row.
  auto* last_row = new QHBoxLayout;
  last_row->setSpacing(6);
  auto* retarget = new QPushButton(QStringLiteral("Retarget…"), this);
  retarget->setObjectName(QStringLiteral("character.retarget"));
  bind_attribute_help(retarget, QStringLiteral("character.retarget"));
  last_row->addWidget(retarget);
  layout->addLayout(last_row);
  connect(retarget, &QPushButton::clicked, this, [this, retarget] {
    open_retarget_window(editor_, changed_, failed_, retarget, {}, owner_, {});
  });

  remove_ = new QPushButton(QStringLiteral("Remove Definition"), this);
  remove_->setObjectName(QStringLiteral("character.remove"));
  bind_attribute_help(remove_, QStringLiteral("character.remove"));
  last_row->addWidget(remove_);
  connect(remove_, &QPushButton::clicked, this, [this] {
    pending_character_suggestions().erase(owner_);
    set_character_picking(false);
    report(editor_.drawing_layers.remove_character_definition(owner_));
  });
  // Pick ends from the canvas (Escape) as well as from here: keep the rows in step.
  listen_character_edit(this, [this] { sync_chain_state(); });
}

int CharacterControls::refresh() {
  const auto& document = editor_.session.document();
  const auto& selection = editor_.session.inspected_selection();
  const auto* definition = selection.primary ? document.characters.containing(*selection.primary) : nullptr;
  auto& state = character_edit_state();
  if (!definition) {
    hide();
    shown_.reset();
    // Nothing of a character is selected: the canvas stops colouring chains and Pick ends.
    if (!state.owner.empty()) {
      state = {};
      character_edit_changed();
    }
    return 0;
  }
  if (owner_ != definition->owner) shown_.reset();
  owner_ = definition->owner;
  if (state.owner != owner_) {
    state = {};
    state.owner = owner_;
    character_edit_changed();
  }
  const bool on_root = *selection.primary == owner_;
  // GAME-046: "CHARACTER" on the root (the approved mock-up); a part also names its character.
  const auto title = on_root ? QStringLiteral("Character")
                             : QStringLiteral("Character · %1").arg(part_name(document, owner_));
  title_->setText(title.toUpper());
  title_->setAccessibleName(title);
  compact_->setVisible(!on_root);
  full_->setVisible(on_root);
  if (!on_root) {
    refresh_part(*definition, *selection.primary);
    show();
    return 1;
  }
  const auto found = pending_character_suggestions().find(owner_);
  const bool pending = found != pending_character_suggestions().end();
  const auto& shown = pending ? found->second.definition : *definition;
  // The active chain may have been deleted or undone; Pick has nothing to fill then, and none while pending.
  const bool active_exists = std::ranges::any_of(shown.chains, [&](const core::CharacterChain& chain) {
    return chain.id == state.active_chain;
  });
  if ((!active_exists && !state.active_chain.empty()) || (pending && state.picking)) {
    if (!active_exists) state.active_chain = {};
    state.picking = false;
    character_edit_changed();
  }
  if (!shown_ || *shown_ != shown || shown_pending_ != pending) rebuild(shown, pending);
  else if (shown_revision_ != document.mutation_revision()) update_measurements();
  add_chain_->setEnabled(!pending);
  pose_->refresh(*definition, pending);
  show();
  return 1;
}

// A selected part: which chain it is in, with that chain shown on the canvas; Pick ends.
void CharacterControls::refresh_part(const core::CharacterDefinition& definition, const core::Uuid& part) {
  const auto& document = editor_.session.document();
  const auto found = pending_character_suggestions().find(owner_);
  const auto& shown = found != pending_character_suggestions().end() ? found->second.definition : definition;
  core::Uuid chain_id;
  QString text = QStringLiteral("%1 is in no chain of %2.").arg(part_name(document, part), part_name(document, owner_));
  for (const auto& chain : shown.chains) {
    const auto at = std::ranges::find(chain.parts, part);
    if (at == chain.parts.end()) continue;
    chain_id = chain.id;
    text = QStringLiteral("%1, part %2 of %3").arg(text_of(chain.name)).arg(at - chain.parts.begin() + 1)
               .arg(chain.parts.size());
  }
  compact_text_->setText(text);
  auto& state = character_edit_state();
  if (state.active_chain != chain_id || state.picking) {
    state.active_chain = chain_id;
    state.picking = false;
    character_edit_changed();
  }
  shown_.reset();
}

std::vector<core::Uuid> CharacterControls::selected_parts() const {
  const auto& document = editor_.session.document();
  const auto& selected = editor_.session.selection().ordered;
  const std::unordered_set<core::Uuid> chosen(selected.begin(), selected.end());
  std::vector<core::Uuid> parts;
  for (const auto& id : core::character_parts_scope(document, owner_))
    if (chosen.contains(id)) parts.push_back(id);
  return parts;
}

void CharacterControls::rebuild(const core::CharacterDefinition& shown, bool pending) {
  refreshing_ = true;
  shown_ = shown;
  shown_pending_ = pending;
  const auto& document = editor_.session.document();
  shown_revision_ = document.mutation_revision();
  const auto* current = document.characters.find(owner_);
  const auto problem = current ? core::character_definition_problem(document, *current) : std::string{};
  problem_->setText(QStringLiteral("⚠ %1").arg(text_of(problem)));
  problem_->setVisible(!problem.empty());
  if (pending) {
    pending_->setText(shown.chains.empty()
        ? QStringLiteral("Suggest Chains found no chains. Discard, then Add Chain and click its parts on the canvas.")
        : QStringLiteral("Suggested %1 chains, not applied yet. Click a chain to see it on the canvas, then Accept "
                         "or Discard.")
              .arg(shown.chains.size()));
  }
  pending_->setVisible(pending);
  pending_buttons_->setVisible(pending);
  for (auto* widget : {static_cast<QWidget*>(root_), static_cast<QWidget*>(size_), static_cast<QWidget*>(suggest_),
                       static_cast<QWidget*>(remove_)})
    widget->setEnabled(!pending);

  root_->clear();
  root_->addItem(QStringLiteral("%1 (the character)").arg(part_name(document, owner_)), text_of(owner_.text()));
  auto parts = core::character_candidate_parts(document, owner_);
  if (!shown.root_part.empty() && std::ranges::find(parts, shown.root_part) == parts.end()) parts.insert(parts.begin(), shown.root_part);
  for (const auto& part : parts) root_->addItem(part_name(document, part), text_of(part.text()));
  root_->setCurrentIndex(std::max(0, root_->findData(text_of((shown.root_part.empty() ? owner_ : shown.root_part).text()))));

  size_->clear();
  size_->addItem(QStringLiteral("Rest Height"), QString());
  for (const auto& chain : shown.chains) size_->addItem(QStringLiteral("Length of %1").arg(text_of(chain.name)), text_of(chain.id.text()));
  size_->setCurrentIndex(shown.size == core::CharacterSizeMeasure::chain
                             ? std::max(0, size_->findData(text_of(shown.size_chain.text()))) : 0);

  while (auto* item = chains_->takeAt(0)) {
    if (auto* widget = item->widget()) {
      widget->hide();
      widget->deleteLater();
    }
    delete item;
  }
  chain_rows_.clear();
  for (std::size_t i = 0; i < shown.chains.size(); ++i) add_chain_row(shown, i, pending);
  update_measurements();
  if (shown.chains.empty()) {
    auto* empty = new QLabel(QStringLiteral("No chains yet. Suggest Chains reads them from the rig, or Add Chain "
                                            "and click its parts on the canvas."),
                             chains_->parentWidget());
    empty->setWordWrap(true);
    empty->setForegroundRole(QPalette::PlaceholderText);
    chains_->addWidget(empty);
  }
  sync_chain_state();
  refreshing_ = false;
}

void CharacterControls::add_chain_row(const core::CharacterDefinition& shown, std::size_t index, bool pending) {
  const auto& chain = shown.chains[index];
  const auto chain_name = text_of(chain.name);
  // The chain's canvas colour as a bar at the row's left edge, and as the active row's outline.
  const auto color = QColor::fromRgba(character_chain_color(index));
  auto* row = new AttributeListRow(color, color, [this, id = chain.id](Qt::KeyboardModifiers) { activate_chain(id); },
                                   chains_->parentWidget());
  row->setObjectName(QStringLiteral("character.chain"));
  row->setAccessibleName(QStringLiteral("Chain %1").arg(chain_name));
  bind_attribute_help(row, QStringLiteral("character.chain"));
  auto* column = new QVBoxLayout(row);
  // Inside the outline: the contents never touch it.
  column->setContentsMargins(10, 4, 8, 6);
  column->setSpacing(2);
  // One line: arrow, name and part count; Pick and the chain commands only on the active row.
  auto* top = new QHBoxLayout;
  top->setSpacing(4);
  const bool expanded = character_edit_state().expanded.contains(chain.id);
  auto* expand = new QToolButton(row);
  expand->setObjectName(QStringLiteral("character.chain.expand"));
  set_icon_button(expand, expanded ? u"chevron-down" : u"chevron-right", QString(), {16, 16});
  expand->setAutoRaise(true);
  expand->setAccessibleName((expanded ? QStringLiteral("Hide the parts of %1") : QStringLiteral("List the parts of %1"))
                                .arg(chain_name));
  bind_attribute_help(expand, QStringLiteral("character.chain.expand"));
  connect(expand, &QToolButton::clicked, this, [this, id = chain.id] {
    auto& listed = character_edit_state().expanded;
    if (!listed.erase(id)) listed.insert(id);
    shown_.reset();
    refresh();
  });
  top->addWidget(expand);
  auto* name = new QLabel(chain_name, row);
  name->setObjectName(QStringLiteral("character.chain.name"));
  auto font = name->font();
  font.setBold(true);
  name->setFont(font);
  top->addWidget(name);
  auto* detail = new QLabel(row);
  detail->setObjectName(QStringLiteral("character.chain.parts"));
  // A narrow panel clips the count rather than widening the section.
  detail->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  top->addWidget(detail, 1);
  auto* pick = new QToolButton(row);
  pick->setObjectName(QStringLiteral("character.chain.pick"));
  set_icon_button(pick, u"crosshair", QString(), {16, 16});
  pick->setFixedSize(24, 24);
  pick->setCheckable(true);
  pick->setAutoRaise(true);
  pick->setAccessibleName(QStringLiteral("Pick the first and last bone of %1 on the canvas").arg(chain_name));
  pick->setEnabled(!pending);
  bind_attribute_help(pick, QStringLiteral("character.chain.pick"));
  connect(pick, &QToolButton::clicked, this, [id = chain.id](bool on) {
    auto& state = character_edit_state();
    state.active_chain = id;
    state.picking = on;
    character_edit_changed();
  });
  top->addWidget(pick);
  auto* more = new QToolButton(row);
  more->setObjectName(QStringLiteral("character.chain.menu"));
  set_icon_button(more, u"ellipsis", QString(), {16, 16});
  more->setFixedSize(24, 24);
  bind_attribute_help(more, QStringLiteral("character.chain.menu"));
  more->setAutoRaise(true);
  more->setAccessibleName(QStringLiteral("%1 chain commands").arg(chain_name));
  more->setEnabled(!pending);
  connect(more, &QToolButton::clicked, this, [this, index, more] { chain_menu(index, more); });
  top->addWidget(more);
  column->addLayout(top);
  if (expanded) add_part_rows(column, chain, pending);
  chain_rows_.push_back({chain.id, row, pick, more, detail});
  chains_->addWidget(row);
}

// The chain's parts in order, from its first bone to its last; x takes one out.
void CharacterControls::add_part_rows(QVBoxLayout* column, const core::CharacterChain& chain, bool pending) {
  const auto& document = editor_.session.document();
  auto* parent = column->parentWidget();
  if (chain.parts.empty()) {
    auto* none = new QLabel(QStringLiteral("No parts yet. With Pick on (the crosshair), click the chain's first "
                                           "bone on the canvas, then its last."), parent);
    none->setObjectName(QStringLiteral("character.chain.no_parts"));
    none->setWordWrap(true);
    none->setContentsMargins(22, 0, 0, 2);
    column->addWidget(none);
    return;
  }
  for (std::size_t i = 0; i < chain.parts.size(); ++i) {
    const auto part = chain.parts[i];
    const auto name = part_name(document, part);
    auto* line = new QHBoxLayout;
    line->setContentsMargins(22, 0, 0, 0);
    auto* label = new QLabel(QStringLiteral("%1   %2").arg(i + 1).arg(name), parent);
    label->setObjectName(QStringLiteral("character.chain.part"));
    line->addWidget(label, 1);
    auto* remove = new QToolButton(parent);
    remove->setObjectName(QStringLiteral("character.chain.part.remove"));
    set_icon_button(remove, u"x", QString(), {14, 14});
    remove->setFixedSize(24, 24);  // the size of ⋯ above it, so the buttons form one column
    remove->setAutoRaise(true);
    remove->setEnabled(!pending);
    remove->setAccessibleName(QStringLiteral("Take %1 out of %2").arg(name, text_of(chain.name)));
    bind_attribute_help(remove, QStringLiteral("character.chain.part.remove"));
    connect(remove, &QToolButton::clicked, this, [this, id = chain.id, part] {
      edit([&](core::CharacterDefinition& definition) {
        for (auto& entry : definition.chains)
          if (entry.id == id) std::erase(entry.parts, part);
      }, "Remove Chain Part");
    });
    line->addWidget(remove);
    column->addLayout(line);
  }
}

void CharacterControls::activate_chain(const core::Uuid& chain) {
  auto& state = character_edit_state();
  if (state.active_chain == chain) return;
  state.active_chain = chain;
  character_edit_changed();
}

void CharacterControls::sync_chain_state() {
  const auto& state = character_edit_state();
  for (const auto& row : chain_rows_) {
    const bool active = row.id == state.active_chain;
    static_cast<AttributeListRow*>(row.row)->set_active(active);
    row.pick->setVisible(active);
    row.more->setVisible(active);
    row.pick->setChecked(state.picking && active);
  }
}

void CharacterControls::update_measurements() {
  if (!shown_) return;
  const auto& document = editor_.session.document();
  shown_revision_ = document.mutation_revision();
  size_value_->setText(length_text(core::character_size(document, *shown_)));
  const auto pending = pending_character_suggestions().find(owner_);
  for (std::size_t i = 0; i < chain_rows_.size() && i < shown_->chains.size(); ++i) {
    const auto& chain = shown_->chains[i];
    const bool listed = character_edit_state().expanded.contains(chain.id);
    auto detail = chain.parts.empty() ? (listed ? QString() : QStringLiteral("No parts"))
        : QStringLiteral("%1 · %2").arg(parts_count(chain.parts.size()),
                                        length_text(core::character_chain_length(document, chain)));
    if (chain.contact) detail += QStringLiteral(" · touches the ground");
    // A template chain the rig has no match for has no source to name.
    if (shown_pending_ && chain.parts.empty())
      detail += (detail.isEmpty() ? QString() : QStringLiteral(" · ")) + QStringLiteral("not found on this rig");
    else if (shown_pending_ && pending != pending_character_suggestions().end() && i < pending->second.sources.size())
      detail += QStringLiteral(" · ") + source_text(pending->second.sources[i]);
    chain_rows_[i].detail->setText(detail);
  }
}

void CharacterControls::chain_menu(std::size_t index, QWidget* anchor) {
  const auto* current = editor_.session.document().characters.find(owner_);
  if (!current || index >= current->chains.size()) return;
  const auto chain = current->chains[index];
  QMenu menu(this);
  menu.setToolTipsVisible(true);
  const auto* rename = menu.addAction(QStringLiteral("Rename…"));
  auto* contact = menu.addAction(QStringLiteral("Touches the Ground (Contact)"));
  contact->setObjectName(QStringLiteral("character.chain.contact"));
  contact->setCheckable(true);
  contact->setChecked(chain.contact);
  contact->setEnabled(!chain.parts.empty());
  // Rich text wraps the help to the tooltip width (a plain menu tooltip is one long line).
  contact->setToolTip(QStringLiteral("<qt>%1</qt>").arg(attribute_tooltip(contact->objectName()).toHtmlEscaped()));
  auto* assign = menu.addAction(QStringLiteral("Assign Selection"));
  assign->setEnabled(!selected_parts().empty());
  auto* up = menu.addAction(QStringLiteral("Move Up"));
  auto* down = menu.addAction(QStringLiteral("Move Down"));
  up->setEnabled(index > 0);
  down->setEnabled(index + 1 < current->chains.size());
  menu.addSeparator();
  const auto* remove = menu.addAction(QStringLiteral("Delete"));
  const auto* chosen = menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
  if (!chosen) return;
  const auto id = chain.id;
  const auto with_chain = [&](const std::function<void(core::CharacterChain&)>& change, const char* label) {
    edit([&](core::CharacterDefinition& definition) {
      for (auto& entry : definition.chains) if (entry.id == id) change(entry);
    }, label);
  };
  if (chosen == rename) {
    const auto name = prompt_text(this, QStringLiteral("Rename Chain"), QStringLiteral("Name"), text_of(chain.name),
                                  QStringLiteral("Rename"));
    if (name) with_chain([&](core::CharacterChain& entry) { entry.name = name->trimmed().toStdString(); }, "Rename Chain");
  } else if (chosen == contact) {
    with_chain([&](core::CharacterChain& entry) { entry.contact = contact->isChecked(); }, "Set Chain Contact");
  } else if (chosen == assign) {
    const auto selected = character_chain_through(editor_.session.document(), selected_parts());
    edit([&](core::CharacterDefinition& definition) {
      for (auto& entry : definition.chains) {
        std::erase_if(entry.parts, [&](const core::Uuid& part) { return std::ranges::find(selected, part) != selected.end(); });
        if (entry.id == id) entry.parts = selected;
      }
    }, "Assign Chain Parts");
  } else if (chosen == up || chosen == down) {
    edit([&](core::CharacterDefinition& definition) {
      const auto to = chosen == up ? index - 1 : index + 1;
      std::swap(definition.chains[index], definition.chains[to]);
    }, "Move Chain");
  } else if (chosen == remove) {
    edit([&](core::CharacterDefinition& definition) {
      std::erase_if(definition.chains, [&](const core::CharacterChain& entry) { return entry.id == id; });
      if (definition.size_chain == id) {
        definition.size = core::CharacterSizeMeasure::rest_height;
        definition.size_chain = {};
      }
    }, "Delete Chain");
  }
}

void CharacterControls::edit(const std::function<void(core::CharacterDefinition&)>& change, const char* label) {
  const auto* current = editor_.session.document().characters.find(owner_);
  if (!current) return;
  auto edited = *current;
  change(edited);
  report(editor_.drawing_layers.set_character_definition(std::move(edited), label));
}

void CharacterControls::report(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  shown_.reset();
  changed_();
}

}  // namespace vecto::ui::windows
