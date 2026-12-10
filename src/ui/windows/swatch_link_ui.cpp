#include "swatch_link_ui.hpp"
#include "vecto/core/swatch_commands.hpp"

#include "property_reset.hpp"
#include "swatch_drop.hpp"
#include "ui_icons.hpp"
#include "vecto/application/color_exposure.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtGui/QDropEvent>
#include <QtGui/QEnterEvent>
#include <QtWidgets/QMenu>

#include <algorithm>
#include <map>

namespace vecto::ui::windows {

SwatchLinkSummary summarize_swatch_links(
    const core::Document& document, const std::vector<core::AnimationPropertyAddress>& addresses) {
  SwatchLinkSummary summary;
  std::vector<std::pair<core::Uuid, std::size_t>> counts;
  std::size_t local{};
  for (const auto& address : addresses) {
    // The link of the paint actually shown: a kept but inactive link counts as local.
    const auto shown = core::visible_paint_address(document, address);
    const auto swatch = core::swatch_use_active(document, shown) ? core::linked_swatch_id(document, shown)
                                                                  : std::nullopt;
    if (!swatch) { ++local; continue; }
    ++summary.linked;
    const auto found = std::ranges::find(counts, *swatch, &std::pair<core::Uuid, std::size_t>::first);
    if (found == counts.end()) counts.push_back({*swatch, 1});
    else ++found->second;
  }
  if (counts.empty()) return summary;
  if (counts.size() == 1 && local == 0) {
    summary.state = SwatchLinkSummary::State::linked;
    summary.swatch = counts.front().first;
    if (const auto* swatch = document.swatches.find_swatch(summary.swatch)) summary.name = swatch_display_name(*swatch);
    summary.uses = core::swatch_use_count(document, summary.swatch);
    return summary;
  }
  summary.state = SwatchLinkSummary::State::mixed;
  QStringList parts;
  for (const auto& [id, count] : counts) {
    const auto* swatch = document.swatches.find_swatch(id);
    parts << QStringLiteral("%1 linked to '%2'").arg(count)
                 .arg(swatch ? swatch_display_name(*swatch) : QStringLiteral("missing swatch"));
  }
  if (local) parts << QStringLiteral("%1 local").arg(local);
  summary.breakdown = parts.join(QStringLiteral(", "));
  return summary;
}

std::optional<core::Color> displayed_color_value(
    const core::EditorServices& editor, const core::AnimationPropertyAddress& address) {
  if (const auto* link = core::swatch_link(editor.session.document(), address))
    return core::sampled_swatch_color(editor.session.document(), link->swatch, editor.timeline.current_frame());
  return application::color_edit_value(editor.session.displayed_document(), address);
}

QString swatch_display_name(const core::SwatchIntent& swatch) {
  return swatch.name.empty() ? QStringLiteral("Swatch") : QString::fromStdString(swatch.name);
}

bool swatch_animated(const core::Document& document, const core::Uuid& swatch) {
  return std::ranges::any_of(document.base_animation_tracks(), [&](const core::AnimationTrack& track) {
    return track.owner == swatch && !track.keys.empty();
  });
}

core::AnimationPropertyAddress swatch_color_address(const core::Uuid& swatch) {
  return {swatch, std::string(core::kSwatchColorProperty)};
}

SwatchLinkBadge::SwatchLinkBadge(QWidget* parent) : QToolButton(parent) {
  setObjectName(QStringLiteral("SwatchLinkBadge"));
  setAutoRaise(true);
  setFocusPolicy(Qt::TabFocus);
  setIconSize({14, 14});
  setFixedSize(20, 20);
  setStyleSheet(QStringLiteral(
      "QToolButton{background:transparent;border:0;border-radius:4px;padding:0;}"
      "QToolButton:hover{background:#30302D;}"));
  update_icon();
  hide();
  connect(this, &QToolButton::clicked, this, [this] { makeUnique(); });
}

void SwatchLinkBadge::configure(core::EditorServices& editor, AddressProvider addresses,
                                std::function<void()> changed, std::function<void(QString)> failed) {
  editor_ = &editor;
  addresses_ = std::move(addresses);
  changed_ = std::move(changed);
  failed_ = std::move(failed);
}

void SwatchLinkBadge::attachFieldMenu(QWidget* field) {
  if (!field) return;
  const QPointer<SwatchLinkBadge> self(this);
  bind_property_menu_extras(field, [self](QMenu& menu) {
    if (!self || !self->editor_) return;
    const auto& summary = self->refresh();
    if (summary.state == SwatchLinkSummary::State::none) return;
    auto* action = menu.addAction(QStringLiteral("Make Unique"));
    action->setObjectName(QStringLiteral("swatchMakeUnique"));
    action->setToolTip(summary.state == SwatchLinkSummary::State::linked
        ? QStringLiteral("Unlink from '%1'").arg(summary.name) : summary.breakdown);
    QObject::connect(action, &QAction::triggered, self, [self] { if (self) self->makeUnique(); });
  });
}

void SwatchLinkBadge::attachFieldDrop(QWidget* field) {
  if (!field) return;
  field->setAcceptDrops(true);
  field->installEventFilter(this);
}

bool SwatchLinkBadge::eventFilter(QObject* watched, QEvent* event) {
  const auto type = event->type();
  if (editor_ && addresses_ && (type == QEvent::DragEnter || type == QEvent::DragMove || type == QEvent::Drop)) {
    const QPointer<SwatchLinkBadge> self(this);
    const auto changed = changed_;
    if (handle_swatch_drop(*editor_, static_cast<QDropEvent*>(event), qobject_cast<QWidget*>(watched),
                           addresses_(), type == QEvent::Drop, [self, changed] {
                             if (changed) changed();
                             if (self) self->refresh();
                           }, failed_))
      return true;
  }
  return QToolButton::eventFilter(watched, event);
}

bool SwatchLinkBadge::linkTo(const core::Uuid& swatch) { return apply(swatch, core::SwatchApplyMode::link); }

bool SwatchLinkBadge::linkWithColor(const core::AnimationPropertyAddress& source) {
  if (!editor_ || !addresses_) return false;
  const QPointer<SwatchLinkBadge> self(this);
  const auto changed = changed_;
  const auto failed = failed_;
  const auto result = editor_->swatches.link_colors(source, addresses_());
  if (!result.ok) { if (failed) failed(QString::fromStdString(result.message)); return false; }
  if (changed) changed();
  if (self) self->refresh();
  return true;
}

void SwatchLinkBadge::reportFailure(const QString& message) const {
  if (failed_) failed_(message);
}

bool SwatchLinkBadge::apply(const core::Uuid& swatch, core::SwatchApplyMode mode) {
  if (!editor_ || !addresses_) return false;
  const QPointer<SwatchLinkBadge> self(this);
  const auto changed = changed_;
  const auto failed = failed_;
  const auto result = editor_->swatches.apply_swatch(swatch, addresses_(), mode);
  if (!result.ok) { if (failed) failed(QString::fromStdString(result.message)); return false; }
  if (changed) changed();
  if (self) self->refresh();
  return true;
}

bool SwatchLinkBadge::createSwatch() {
  if (!editor_ || !addresses_) return false;
  const auto addresses = addresses_();
  if (addresses.empty()) return false;
  const auto color = displayed_color_value(*editor_, addresses.front());
  if (!color) return false;
  const auto changed = changed_;
  const auto failed = failed_;
  const auto result = editor_->swatches.create_swatch(core::color_hex(*color), *color, core::SwatchType::global);
  if (!result.ok) { if (failed) failed(QString::fromStdString(result.message)); return false; }
  if (changed) changed();
  return true;
}

const SwatchLinkSummary& SwatchLinkBadge::refresh() {
  summary_ = editor_ && addresses_ ? summarize_swatch_links(editor_->session.document(), addresses_())
                                   : SwatchLinkSummary{};
  const bool linked = summary_.state == SwatchLinkSummary::State::linked;
  setVisible(linked);
  const auto tip = linked ? QStringLiteral("Unlink from '%1'").arg(summary_.name) : QString{};
  if (toolTip() != tip) setToolTip(tip);
  setAccessibleName(linked ? QStringLiteral("Linked to swatch %1; activate to Make Unique").arg(summary_.name)
                           : QString{});
  update_icon();
  return summary_;
}

void SwatchLinkBadge::makeUnique() {
  if (!editor_ || !addresses_) return;
  std::vector<core::AnimationPropertyAddress> linked;
  for (const auto& address : addresses_()) {
    const auto shown = core::visible_paint_address(editor_->session.document(), address);
    if (core::swatch_use_active(editor_->session.document(), shown) && core::linked_swatch_id(editor_->session.document(), shown))
      linked.push_back(shown);
  }
  if (linked.empty()) return;
  const QPointer<SwatchLinkBadge> self(this);
  const auto changed = changed_;
  const auto failed = failed_;
  const auto result = editor_->swatches.make_swatch_links_unique(linked);
  if (!result.ok) { if (failed) failed(QString::fromStdString(result.message)); return; }
  if (changed) changed();
  if (self) self->refresh();
}

void SwatchLinkBadge::enterEvent(QEnterEvent* event) {
  hovered_ = true; update_icon(); QToolButton::enterEvent(event);
}

void SwatchLinkBadge::leaveEvent(QEvent* event) {
  hovered_ = false; update_icon(); QToolButton::leaveEvent(event);
}

void SwatchLinkBadge::update_icon() {
  setIcon(ui_icon(hovered_ ? u"unlink" : u"link", {14, 14}, hovered_ ? "#FFB34D" : "#D6924E"));
}

}  // namespace vecto::ui::windows
