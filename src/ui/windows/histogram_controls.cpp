#include "histogram_controls.hpp"

namespace vecto::ui::windows {

HistogramControls::HistogramControls(SourceClock clock, std::function<void()> repaint_scene,
                  std::function<void(HistogramPresentation)> changed, QWidget* parent,
                  const QString& name)
  : QWidget(parent), clock_(std::move(clock)), repaint_scene_(std::move(repaint_scene)), changed_(std::move(changed)) {
  setObjectName(name + QStringLiteral("Controls"));
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(4);
  auto* row = new QHBoxLayout;
  auto* menu_button = new MenuButton(this); menu_button->setText(QStringLiteral("Histogram"));
  menu_button->setObjectName(name + QStringLiteral("Menu"));
  menu_button->setFocusPolicy(Qt::StrongFocus);
  auto* menu = new QMenu(menu_button); menu->setPalette(product_palette()); menu->setStyleSheet(product_theme());
  auto* modes = new QActionGroup(menu);
  const std::array<QString, 3> labels{QStringLiteral("RGB overlay"), QStringLiteral("Selected channel"), QStringLiteral("Off")};
  for (int mode = 0; mode < 3; ++mode) {
    auto* action = menu->addAction(labels[mode]); action->setCheckable(true); action->setChecked(mode == 0);
    modes->addAction(action);
    connect(action, &QAction::triggered, this, [this, mode] {
      off_ = mode == 2; view_.channels = mode == 1 ? HistogramChannels::selected : HistogramChannels::rgb;
      sync();
    });
  }
  menu->addSeparator(); auto* log = menu->addAction(QStringLiteral("Logarithmic height")); log->setCheckable(true);
  connect(log, &QAction::triggered, this, [this](bool enabled) { view_.logarithmic = enabled; publish(); });
  menu_button->setMenu(menu); row->addWidget(menu_button);
  owner_ = new QComboBox(this); owner_->setObjectName(name + QStringLiteral("Owner"));
  owner_->setAccessibleName(QStringLiteral("Histogram input owner"));
  owner_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon); owner_->setMinimumContentsLength(8);
  row->addWidget(owner_, 1); layout->addLayout(row);
  status_ = new QLabel(this); status_->setObjectName(name + QStringLiteral("Status"));
  status_->setWordWrap(true); layout->addWidget(status_);
  connect(owner_, &QComboBox::currentIndexChanged, this, [this] { release(); sync(); });
  timer_.setInterval(100); connect(&timer_, &QTimer::timeout, this, [this] { sync(); });
}

HistogramControls::~HistogramControls() { release(); }

void HistogramControls::setOwners(std::vector<HistogramOwner> owners) {
  if (owners == owners_) return;
  std::optional<application::HistogramSource> previous;
  if (const auto index = selectedIndex(); index >= 0) previous = owners_[index].source;
  release(); owners_ = std::move(owners);
  const QSignalBlocker block(owner_); owner_->clear();
  if (owners_.size() != 1) owner_->addItem(QStringLiteral("Choose input owner…"));
  for (const auto& owner : owners_) owner_->addItem(owner.label);
  if (previous) for (std::size_t i = 0; i < owners_.size(); ++i)
    if (owners_[i].source == *previous) owner_->setCurrentIndex(int(i)+(owners_.size() != 1));
  owner_->setEnabled(owners_.size() > 1); sync();
}

void HistogramControls::setSelectedChannel(unsigned channel) {
  if (view_.selected == channel) return;
  view_.selected = channel; sync();
}

void HistogramControls::showEvent(QShowEvent* event) { QWidget::showEvent(event); timer_.start(); sync(); }

void HistogramControls::hideEvent(QHideEvent* event) { timer_.stop(); release(); QWidget::hideEvent(event); }

int HistogramControls::selectedIndex() const {
  const int index = owner_->currentIndex() - (owners_.size() != 1);
  return index >= 0 && index < int(owners_.size()) ? index : -1;
}

void HistogramControls::release() {
  if (subscription_) application::HistogramService::instance().unsubscribe(subscription_);
  subscription_ = 0; view_.snapshot = {}; request_.reset();
}

void HistogramControls::sync() {
  if (!isVisible() || off_ || selectedIndex() < 0) {
    release(); status_->setText(off_ ? QStringLiteral("Histogram off") : QStringLiteral("Choose an input owner"));
    publish_changed(); return;
  }
  const auto [time, revision] = clock_();
  const auto& owner = owners_[selectedIndex()];
  const application::HistogramRequest next{.source = owner.source, .time = time, .domain = owner.domain};
  auto& service = application::HistogramService::instance();
  if (!request_ || *request_ != next) { release(); request_ = next; subscription_ = service.subscribe(next); }
  service.invalidate(subscription_, revision); view_.snapshot = service.snapshot(subscription_);
  const auto& result = view_.snapshot.result;
  const bool alpha = view_.channels == HistogramChannels::selected && view_.selected == 4;
  QString text = alpha ? QStringLiteral("Input · Alpha · linear · 0–1 · 256 bins")
                       : QStringLiteral("Input · sRGB · 0–1 · 256 bins");
  const bool analysis = owner.domain == application::HistogramDomain::luminosity || owner.domain == application::HistogramDomain::saturation;
  if (owner.domain == application::HistogramDomain::luminosity) text = QStringLiteral("Analysis · Luminosity · 256 bins");
  if (owner.domain == application::HistogramDomain::saturation) text = QStringLiteral("Analysis · Saturation · 256 bins");
  if (view_.snapshot.status == application::HistogramStatus::unavailable) text += QStringLiteral(" · Unavailable");
  else if (view_.snapshot.status == application::HistogramStatus::empty || (result && result->weight[alpha ? 3 : 0] <= 0)) text += QStringLiteral(" · Empty");
  else if (!result) text += QStringLiteral(" · Updating…");
  else {
    if (result->approximate) text += QStringLiteral(" · Approximate");
    if (view_.snapshot.status == application::HistogramStatus::stale) text += QStringLiteral(" · Updating…");
  }
  if (result && result->analysis_range)
    text += QStringLiteral("\nDetected range: %1–%2%").arg(100*(*result->analysis_range)[0],0,'f',2).arg(100*(*result->analysis_range)[1],0,'f',2);
  status_->setText(text);
  status_->setToolTip(result && analysis ? QStringLiteral("%1 point samples; weighted by alpha coverage and the Analysis Field.").arg(result->samples) : result ? QStringLiteral("%1 point samples; RGB weighted by alpha coverage.\nBelow range R/G/B: %2 / %3 / %4\nAbove range R/G/B: %5 / %6 / %7")
      .arg(result->samples).arg(result->below[0]).arg(result->below[1]).arg(result->below[2])
      .arg(result->above[0]).arg(result->above[1]).arg(result->above[2]) : text);
  publish_changed();
  if (service.needs_render(next.source.session) || service.in_flight()) repaint_scene_();
}

void HistogramControls::publish() { published_ = view_; changed_(view_); }

void HistogramControls::publish_changed() {
  if (published_ && published_->snapshot.status == view_.snapshot.status &&
      published_->snapshot.result == view_.snapshot.result && published_->channels == view_.channels &&
      published_->selected == view_.selected && published_->logarithmic == view_.logarithmic) return;
  publish();
}

}  // namespace vecto::ui::windows
