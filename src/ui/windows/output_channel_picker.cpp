#include "output_channel_picker.hpp"

#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"

#include <QtCore/QEvent>
#include <QtGui/QAction>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QMenu>

#include <algorithm>

namespace vecto::ui::windows {

namespace {

// Keeps the menu open while channels are checked, so several can be chosen in one visit.
class KeepOpen final : public QObject {
 public:
  using QObject::QObject;

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (event->type() != QEvent::MouseButtonRelease) return false;
    auto* menu = static_cast<QMenu*>(watched);
    auto* action = menu->actionAt(static_cast<QMouseEvent*>(event)->position().toPoint());
    if (!action || !action->isCheckable() || !action->isEnabled()) return false;
    action->trigger();
    return true;
  }
};

}  // namespace

OutputChannelPicker::OutputChannelPicker(QWidget* parent) : QToolButton(parent) {
  setObjectName(QStringLiteral("OutputChannels"));
  setAccessibleName(QStringLiteral("Channels to render"));
  setPopupMode(QToolButton::InstantPopup);
  setToolButtonStyle(Qt::ToolButtonTextOnly);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  bind_attribute_help(this, QStringLiteral("OutputChannels"));
  menu_ = new QMenu(this);
  menu_->setObjectName(QStringLiteral("OutputChannelsMenu"));
  menu_->setToolTipsVisible(true);
  menu_->installEventFilter(new KeepOpen(menu_));
  setMenu(menu_);
}

void OutputChannelPicker::set_channels(const std::vector<application::OutputChannel>& channels,
                                       const std::vector<std::string>& chosen) {
  if (channels == channels_ && chosen == chosen_) return;
  channels_ = channels;
  chosen_ = chosen;
  menu_->clear();
  auto* all = menu_->addAction(QStringLiteral("All channels"));
  all->setObjectName(QStringLiteral("OutputChannelsAll"));
  all->setCheckable(true);
  all->setToolTip(attribute_tooltip(QStringLiteral("OutputChannelsAll")));
  connect(all, &QAction::triggered, this, [this] { toggled(-1); });
  menu_->addSeparator();
  for (std::size_t i = 0; i < channels_.size(); ++i) {
    const auto& channel = channels_[i];
    auto* action = menu_->addAction(QString::fromStdString(channel.name) +
                                    (channel.data ? QStringLiteral(" · Data") : QStringLiteral(" · Color")));
    action->setObjectName(QStringLiteral("OutputChannel_") + QString::fromStdString(channel.name));
    action->setCheckable(true);
    action->setToolTip(attribute_tooltip(channel.data ? QStringLiteral("OutputChannelData")
                                                      : QStringLiteral("OutputChannelColor")));
    connect(action, &QAction::triggered, this, [this, i] { toggled(static_cast<int>(i)); });
  }
  update_text();
}

void OutputChannelPicker::toggled(int index) {
  if (index < 0) {
    chosen_.clear();
  } else {
    // The channels that render now (All: every one), in the Material's order.
    std::vector<std::string> ordered;
    for (const auto& channel : channels_)
      if (chosen_.empty() || std::ranges::find(chosen_, channel.name) != chosen_.end()) ordered.push_back(channel.name);
    const auto& name = channels_[static_cast<std::size_t>(index)].name;
    if (const auto found = std::ranges::find(ordered, name); found != ordered.end()) {
      // At least one channel stays chosen.
      if (ordered.size() > 1) ordered.erase(found);
    } else {
      ordered.clear();
      for (const auto& channel : channels_)
        if (channel.name == name || std::ranges::find(chosen_, channel.name) != chosen_.end())
          ordered.push_back(channel.name);
    }
    // Every channel chosen is All.
    chosen_ = ordered.size() == channels_.size() ? std::vector<std::string>{} : std::move(ordered);
  }
  update_text();
  if (changed) changed(chosen_);
}

void OutputChannelPicker::update_text() {
  const auto actions = menu_->actions();
  std::size_t shown{};
  for (auto* action : actions) {
    if (action->isSeparator()) continue;
    if (action->objectName() == QStringLiteral("OutputChannelsAll")) {
      action->setChecked(chosen_.empty());
      continue;
    }
    if (shown >= channels_.size()) break;
    const auto& name = channels_[shown++].name;
    action->setChecked(chosen_.empty() || std::ranges::find(chosen_, name) != chosen_.end());
  }
  // Names stored for channels the Material no longer has render nothing; count what renders.
  std::size_t rendered{};
  QString first;
  for (const auto& channel : channels_)
    if (chosen_.empty() || std::ranges::find(chosen_, channel.name) != chosen_.end()) {
      if (!rendered) first = QString::fromStdString(channel.name);
      ++rendered;
    }
  if (chosen_.empty()) setText(QStringLiteral("All channels (%1)").arg(channels_.size()));
  else if (rendered == 1) setText(first);
  else setText(QStringLiteral("%1 channels").arg(rendered));
}

}  // namespace vecto::ui::windows
