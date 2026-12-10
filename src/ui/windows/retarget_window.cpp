#include "retarget_window.hpp"

#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "character_edit_state.hpp"
#include "retarget_map_section.hpp"
#include "retarget_name_binding.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"
#include "window_header.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QPointer>
#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtWidgets/QApplication>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMainWindow>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::ui::windows {
namespace {

QString text_of(std::string_view text) { return QString::fromUtf8(text.data(), qsizetype(text.size())); }

QString object_name(const core::Document& document, const core::Uuid& id) {
  const auto name = document.name_of(id);
  return name.empty() ? QStringLiteral("Unnamed") : text_of(name);
}

QString id_text(const core::Uuid& id) { return QString::fromStdString(id.text()); }

QPointer<RetargetWindow>& open_window() {
  static QPointer<RetargetWindow> window;
  return window;
}

// The application window the Retarget window belongs to: the top window behind a menu, popup or
// floating panel, else the visible main window.
QWidget* host_window(QWidget* anchor) {
  QWidget* top = anchor ? anchor->window() : nullptr;
  while (top && top->parentWidget()) top = top->parentWidget()->window();
  if (top && !qobject_cast<QMenu*>(top) && top->windowType() != Qt::Popup) return top;
  for (auto* widget : QApplication::topLevelWidgets())
    if (qobject_cast<QMainWindow*>(widget) && widget->isVisible()) return widget;
  return QApplication::activeWindow();
}

QComboBox* make_picker(const QString& title, const QString& id, QWidget* parent) {
  auto* picker = new QComboBox(parent);
  picker->setObjectName(id);
  picker->setAccessibleName(title);
  picker->setMinimumContentsLength(10);
  picker->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  bind_attribute_help(picker, id);
  return picker;
}

}  // namespace

core::Uuid retarget_clip_character(const core::Document& document, const core::Uuid& clip) {
  const core::RetargetMap* through = nullptr;
  for (const auto& placed : document.animation_clips()) {
    if (placed.source != clip) continue;
    if (placed.retarget_map) {
      if (!through) through = core::find_retarget_map(document, *placed.retarget_map);
      continue;
    }
    if (const auto* definition = document.characters.containing(placed.root)) return definition->owner;
    return placed.root;
  }
  return through ? through->source : core::Uuid{};
}

RetargetWindow::RetargetWindow(core::EditorServices& editor, QWidget* parent)
    : QDialog(parent, Qt::Window | Qt::WindowMinMaxButtonsHint), editor_(editor) {
  setObjectName(QStringLiteral("RetargetWindow"));
  setWindowTitle(QStringLiteral("Retarget"));
  setAttribute(Qt::WA_DeleteOnClose);
  setModal(false);
  setPalette(product_palette());
  // Secondary text and warnings use canonical Dark colours; the shared adapter maps them to the
  // current Interface theme, live.
  setStyleSheet(product_theme() + QStringLiteral("QLabel[retargetNote='true']{color:#8E9297;}"));
  resize(1100, 640);
  setMinimumSize(760, 420);

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(14, 10, 14, 12);
  layout->setSpacing(10);

  // Source → Target, the clip, and the window's ⋯ menu.
  auto* pickers = new QHBoxLayout;
  pickers->setSpacing(6);
  source_picker_ = make_picker(QStringLiteral("Source"), QStringLiteral("animation.retarget.source"), this);
  target_picker_ = make_picker(QStringLiteral("Target"), QStringLiteral("animation.retarget.target"), this);
  clip_picker_ = make_picker(QStringLiteral("Clip"), QStringLiteral("animation.retarget.clip"), this);
  pickers->addWidget(new QLabel(QStringLiteral("Source"), this));
  pickers->addWidget(source_picker_, 1);
  pickers->addWidget(new QLabel(QStringLiteral("→"), this));
  pickers->addWidget(new QLabel(QStringLiteral("Target"), this));
  pickers->addWidget(target_picker_, 1);
  pickers->addSpacing(16);
  pickers->addWidget(new QLabel(QStringLiteral("Clip"), this));
  pickers->addWidget(clip_picker_, 1);
  pickers->addStretch();
  more_ = new QToolButton(this);
  more_->setObjectName(QStringLiteral("animation.retarget.more"));
  set_icon_button(more_, u"ellipsis", QString(), {16, 16});
  more_->setFixedSize(24, 24);
  more_->setAutoRaise(true);
  more_->setAccessibleName(QStringLiteral("More map commands"));
  bind_attribute_help(more_, QStringLiteral("animation.retarget.more"));
  pickers->addWidget(more_);
  layout->addLayout(pickers);
  const auto picked = [this](QComboBox* picker, core::Uuid& choice, bool clip) {
    connect(picker, qOverload<int>(&QComboBox::activated), this, [this, picker, &choice, clip](int index) {
      if (filling_ || index < 0) return;
      choice = core::Uuid{picker->itemData(index).toString().toStdString()};
      // A clip brings the character it was made on as the source.
      if (clip && !choice.empty())
        if (auto made_on = retarget_clip_character(editor_.session.document(), choice); !made_on.empty())
          source_ = made_on;
      shown_revision_ = 0;
      rebuild();
    });
  };
  picked(source_picker_, source_, false);
  picked(target_picker_, target_, false);
  picked(clip_picker_, clip_, true);
  connect(more_, &QToolButton::clicked, this, [this] { open_more_menu(); });

  scroll_ = new QScrollArea(this);
  scroll_->setWidgetResizable(true);
  scroll_->setFrameShape(QFrame::NoFrame);
  auto* content = new QWidget(scroll_);
  auto* body = new QVBoxLayout(content);
  body->setContentsMargins(0, 0, 0, 0);
  note_ = new QLabel(content);
  note_->setObjectName(QStringLiteral("animation.retarget.note"));
  note_->setWordWrap(true);
  note_->setProperty("retargetNote", true);
  body->addWidget(note_);
  const auto after = [this](const core::ActionResult& result) {
    report(result.ok, QString::fromStdString(result.message));
  };
  map_section_ = new RetargetMapSection(editor_, after, content);
  body->addWidget(map_section_);
  name_binding_ = new RetargetNameBinding(editor_, [this] { update_footer(); }, content);
  body->addWidget(name_binding_);
  body->addStretch();
  scroll_->setWidget(content);
  layout->addWidget(scroll_, 1);

  auto* footer = new QHBoxLayout;
  status_ = new QLabel(this);
  status_->setObjectName(QStringLiteral("animation.retarget.status"));
  status_->setWordWrap(true);
  bind_attribute_help(status_, QStringLiteral("animation.retarget.status"));
  footer->addWidget(status_, 1);
  preview_ = new QCheckBox(QStringLiteral("Preview"), this);
  preview_->setObjectName(QStringLiteral("animation.retarget.preview"));
  bind_attribute_help(preview_, QStringLiteral("animation.retarget.preview"));
  footer->addWidget(preview_);
  connect(preview_, &QCheckBox::toggled, this, [this] { update_footer(); });
  apply_ = new QPushButton(QStringLiteral("Apply"), this);
  apply_->setObjectName(QStringLiteral("animation.retarget.apply"));
  apply_->setDefault(true);
  bind_attribute_help(apply_, QStringLiteral("animation.retarget.apply"));
  footer->addWidget(apply_);
  layout->addLayout(footer);
  connect(apply_, &QPushButton::clicked, this, [this] { apply(); });
  install_title_bar(*this);
}

void RetargetWindow::set_callbacks(std::function<void()> changed, std::function<void(QString)> failed) {
  changed_ = std::move(changed);
  failed_ = std::move(failed);
}

void RetargetWindow::show_pair(const core::Uuid& source, const core::Uuid& target, const core::Uuid& clip) {
  const auto& document = editor_.session.document();
  if (!target.empty()) target_ = target;
  if (!clip.empty()) clip_ = clip;
  if (!source.empty()) source_ = source;
  else if (!clip.empty()) source_ = retarget_clip_character(document, clip);
  if (source_.empty() || source_ == target_) {
    // A map into the target first, then any other defined character.
    for (const auto& map : document.retarget_maps())
      if (map.target == target_ && document.contains_node(map.source)) source_ = map.source;
    if (source_.empty() || source_ == target_)
      for (const auto& definition : document.characters.all())
        if (definition.owner != target_) {
          source_ = definition.owner;
          break;
        }
  }
  shown_revision_ = 0;
  rebuild();
}

bool RetargetWindow::map_mode() const {
  const auto& characters = editor_.session.document().characters;
  return !source_.empty() && !target_.empty() && source_ != target_ && characters.find(source_) &&
         characters.find(target_);
}

void RetargetWindow::refresh() {
  if (editor_.session.document().mutation_revision() == shown_revision_) {
    update_footer();
    return;
  }
  // Rebuilt from the event loop, never inside the edit or signal that changed the document.
  if (rebuild_pending_) return;
  rebuild_pending_ = true;
  QTimer::singleShot(0, this, [this] {
    if (rebuild_pending_) rebuild();
  });
}

void RetargetWindow::rebuild() {
  rebuild_pending_ = false;
  const auto& document = editor_.session.document();
  shown_revision_ = document.mutation_revision();
  if (!source_.empty() && !document.contains_node(source_)) source_ = {};
  if (!target_.empty() && !document.contains_node(target_)) target_ = {};
  if (!clip_.empty() && !document.find_animation_source(clip_)) clip_ = {};
  fill_pickers();
  const bool mapped = map_mode();
  map_section_->setVisible(mapped);
  if (mapped) map_section_->show_map(source_, target_, clip_);
  // The canvas tints the map's chains on both characters while the window shows it.
  show_retarget_canvas(mapped && isVisible() ? source_ : core::Uuid{}, target_);
  const bool by_name = !mapped && !target_.empty() && !clip_.empty();
  name_binding_->setVisible(by_name);
  if (by_name) name_binding_->show_binding(clip_, target_);

  QString note;
  if (!mapped && !target_.empty() && source_ != target_ && !source_.empty()) {
    const bool source_defined = document.characters.find(source_);
    const bool target_defined = document.characters.find(target_);
    const auto missing = !source_defined && !target_defined
                             ? QStringLiteral("Neither character has a Character Definition")
                             : QStringLiteral("%1 has no Character Definition")
                                   .arg(object_name(document, source_defined ? target_ : source_));
    note = missing + QStringLiteral(", so parts bind by name.");
  }
  note_->setText(note);
  note_->setHidden(note.isEmpty());
  update_footer();
}

void RetargetWindow::fill_pickers() {
  filling_ = true;
  const auto& document = editor_.session.document();
  // Defined characters, plus the chosen ones when they have no definition.
  std::vector<core::Uuid> characters;
  for (const auto& definition : document.characters.all()) characters.push_back(definition.owner);
  for (const auto& extra : {source_, target_})
    if (!extra.empty() && std::ranges::find(characters, extra) == characters.end()) characters.push_back(extra);
  const auto fill = [&](QComboBox* picker, const core::Uuid& chosen, const QString& empty) {
    const QSignalBlocker blocker(picker);
    picker->clear();
    picker->addItem(empty, QString{});
    for (const auto& id : characters) {
      auto label = object_name(document, id);
      if (!document.characters.find(id)) label += QStringLiteral(" (no definition)");
      picker->addItem(label, id_text(id));
    }
    picker->setCurrentIndex(std::max(0, picker->findData(id_text(chosen))));
  };
  fill(source_picker_, source_, QStringLiteral("Choose a character"));
  fill(target_picker_, target_, QStringLiteral("Choose a character"));
  {
    const QSignalBlocker blocker(clip_picker_);
    clip_picker_->clear();
    clip_picker_->addItem(QStringLiteral("Choose a clip"), QString{});
    for (const auto& source : document.animation_sources()) clip_picker_->addItem(text_of(source.name), id_text(source.id));
    clip_picker_->setCurrentIndex(std::max(0, clip_picker_->findData(id_text(clip_))));
  }
  filling_ = false;
}

void RetargetWindow::update_footer() {
  const auto& document = editor_.session.document();
  QString refusal;
  if (target_.empty()) refusal = QStringLiteral("Choose a target character.");
  else if (clip_.empty()) refusal = QStringLiteral("Choose a clip to apply.");
  else if (map_mode()) refusal = QString::fromStdString(map_section_->report().refusal);
  else refusal = QString::fromStdString(name_binding_->plan().refusal);
  if (refusal.isEmpty()) {
    const auto* source = document.find_animation_source(clip_);
    auto text = QStringLiteral("Apply places “%1” on %2 at frame %3")
                    .arg(source ? text_of(source->name) : QString{}, object_name(document, target_))
                    .arg(editor_.timeline.current_frame());
    if (const auto layer = editor_.timeline.record_layer())
      if (const auto* entry = document.find_animation_layer(*layer))
        text += QStringLiteral(" on layer %1").arg(text_of(entry->name));
    if (map_mode())
      text += QStringLiteral(", through the map from %1.").arg(object_name(document, source_));
    else
      text += QLatin1Char('.');
    status_->setText(text);
  } else {
    status_->setText(QStringLiteral("⚠ ") + refusal);
  }
  apply_->setEnabled(refusal.isEmpty());
  // The help tooltip says why Apply is off below its description.
  apply_->setProperty("animationStatusTip", refusal);
  update_preview(refusal.isEmpty());
}

void RetargetWindow::update_preview(bool allowed) {
  // A map that is not stored yet has nothing to preview through.
  const auto* map = map_mode() ? map_section_->stored_map() : nullptr;
  const bool wanted = preview_->isChecked() && allowed && (!map_mode() || map);
  if (!wanted) {
    end_preview();
    return;
  }
  // Any edit ends a preview; it starts again with the edited map.
  if (preview_token_ && editor_.effects.effect_compare_token() == preview_token_) return;
  const auto layer = editor_.timeline.record_layer();
  std::uint64_t token = 0;
  const auto result = map_mode()
      ? editor_.timeline.preview_animation_source(clip_, target_, layer, std::nullopt, {}, std::nullopt, map->id, &token)
      : editor_.timeline.preview_animation_source(clip_, target_, layer, std::nullopt, name_binding_->chosen(),
                                                  name_binding_->root_motion(), std::nullopt, &token);
  preview_token_ = result.ok ? token : 0;
  if (!result.ok) status_->setText(QStringLiteral("⚠ ") + QString::fromStdString(result.message));
}

void RetargetWindow::end_preview() {
  if (!preview_token_) return;
  const auto token = std::exchange(preview_token_, 0);
  editor_.timeline.end_animation_source_preview(token);
  if (changed_) changed_();
}

void RetargetWindow::showEvent(QShowEvent* event) {
  QDialog::showEvent(event);
  show_retarget_canvas(map_mode() ? source_ : core::Uuid{}, target_);
}

void RetargetWindow::hideEvent(QHideEvent* event) {
  end_preview();
  show_retarget_canvas({}, {});
  QDialog::hideEvent(event);
}

void RetargetWindow::apply() {
  end_preview();
  core::ActionResult result;
  const auto layer = editor_.timeline.record_layer();
  if (map_mode()) {
    const auto map = map_section_->ensure_map();
    if (map.empty()) return;
    result = editor_.timeline.apply_animation_source(clip_, target_, layer, std::nullopt, {}, std::nullopt, map);
  } else {
    result = editor_.timeline.apply_animation_source(clip_, target_, layer, std::nullopt, name_binding_->chosen(),
                                                     name_binding_->root_motion());
  }
  report(result.ok, QString::fromStdString(result.message));
}

void RetargetWindow::open_more_menu() {
  const auto& document = editor_.session.document();
  QMenu menu(more_);
  menu.setToolTipsVisible(true);
  auto* reverse = menu.addAction(QStringLiteral("Make Reverse Map"));
  const QString id = QStringLiteral("animation.retarget.reverse");
  reverse->setObjectName(id);
  reverse->setToolTip(QStringLiteral("<qt>%1</qt>").arg(attribute_tooltip(id).toHtmlEscaped()));
  const auto* map = map_mode() ? map_section_->stored_map() : nullptr;
  reverse->setEnabled(map && !core::find_retarget_map(document, target_, source_));
  if (menu.exec(more_->mapToGlobal(QPoint(0, more_->height()))) != reverse || !map) return;
  core::Uuid created;
  const auto result = editor_.timeline.make_reverse_retarget_map(map->id, &created);
  // The window turns to the new map.
  if (result.ok) std::swap(source_, target_);
  shown_revision_ = 0;
  report(result.ok, QString::fromStdString(result.message));
}

void RetargetWindow::report(bool ok, const QString& message) {
  if (!ok && failed_) failed_(message);
  if (changed_) changed_();
  refresh();
}

void open_retarget_window(core::EditorServices& editor, std::function<void()> changed,
                          std::function<void(QString)> failed, QWidget* anchor, const core::Uuid& source,
                          const core::Uuid& target, const core::Uuid& clip) {
  auto& window = open_window();
  if (window && &window->editor() != &editor) {
    window->close();
    window = nullptr;
  }
  if (!window) window = new RetargetWindow(editor, host_window(anchor));
  window->set_callbacks(std::move(changed), std::move(failed));
  window->show_pair(source, target, clip);
  window->show();
  window->raise();
  window->activateWindow();
}

void refresh_retarget_windows() {
  if (auto* window = open_window().data()) window->refresh();
}

}  // namespace vecto::ui::windows
