#include "async_color_sampling.hpp"

namespace vecto::ui::windows {

ScreenColorReadback::ScreenColorReadback() {
  timer_.setInterval(2); timer_.setTimerType(Qt::PreciseTimer);
  QObject::connect(&timer_, &QTimer::timeout, &timer_, [this] { poll(); });
}

ScreenColorReadback::~ScreenColorReadback() { cancel(); }

bool ScreenColorReadback::busy() const { return bool(completed_); }

void ScreenColorReadback::cancel() {
  timer_.stop(); completed_ = {};
  for (auto& group : groups_) if (group.request) group.request->cancel();
  groups_.clear(); colors_.clear();
}

void ScreenColorReadback::start(const std::vector<CanvasColorSample>& samples, Completed completed) {
  cancel(); completed_ = std::move(completed);
  if (samples.empty() || samples.size() > application::maximum_color_samples) { finish(false); return; }
  colors_.resize(samples.size());
  for (std::size_t i = 0; i < samples.size(); ++i) {
    const auto& sample = samples[i];
    if (!sample.claimed) {
      if (!sample.color) { finish(false); return; }
      colors_[i] = *sample.color; continue;
    }
    auto group = std::ranges::find(groups_, sample.source, &Group::source);
    if (group == groups_.end()) {
      if (groups_.size() == 16) { finish(false); return; }
      groups_.push_back({sample.source,sample.revision}); group = std::prev(groups_.end());
    }
    if (group->revision != sample.revision) { finish(false); return; }
    group->indices.push_back(i); group->points.push_back(sample.point);
  }
  for (auto& group : groups_) {
    const auto source = std::ranges::find(canvas_color_sources(),group.source,&CanvasColorSource::identity);
    if (source == canvas_color_sources().end() ||
        (source->revision && source->revision()!=group.revision)) { finish(false); return; }
    group.request = source->sample(group.points);
    if (!group.request) { finish(false); return; }
  }
  age_.start(); timer_.start(); poll();
}

void ScreenColorReadback::poll() {
  if (!busy()) return;
  if (age_.elapsed() > 2000) { finish(false); return; }
  bool pending{};
  for (auto& group : groups_) {
    const auto source = std::ranges::find(canvas_color_sources(),group.source,&CanvasColorSource::identity);
    if (source == canvas_color_sources().end() ||
        (source->revision && source->revision()!=group.revision)) { finish(false); return; }
    source->poll();
    using State = application::ColorSampleResult::State;
    const auto& result = *group.request;
    if (result.state == State::pending || result.state == State::ready) { pending = true; continue; }
    if (result.state != State::complete || result.colors.size() != group.indices.size()) { finish(false); return; }
    for (std::size_t i = 0; i < group.indices.size(); ++i) colors_[group.indices[i]] = result.colors[i];
  }
  if (!pending) finish(true);
}

void ScreenColorReadback::finish(bool success) {
  auto callback = std::move(completed_);
  auto colors = std::move(colors_);
  cancel();
  if (callback) callback(success ? std::optional{std::move(colors)} : std::nullopt);
}

ColorSamplingGesture::~ColorSamplingGesture() { cancel(); lifetime_.reset(); }

void ColorSamplingGesture::request(CanvasColorSample point, std::function<void(core::Color)> preview) {
  if (finishing_) return;
  preview_ = std::move(preview); latest_ = std::move(point);
  if (!readback_.busy()) dispatch();
}

void ColorSamplingGesture::finish(std::function<void(bool)> completed) {
  finishing_ = std::move(completed);
  if (!readback_.busy()) drained();
}

void ColorSamplingGesture::cancel() {
  readback_.cancel(); latest_.reset(); preview_ = {}; finishing_ = {}; valid_ = false;
}

void ColorSamplingGesture::dispatch() {
  const auto point = *latest_; latest_.reset();
  const std::weak_ptr<int> lifetime = lifetime_;
  readback_.start({point}, [this,lifetime](auto colors) {
    valid_ = colors.has_value();
    if (latest_) { dispatch(); return; }
    if (colors && preview_) preview_(colors->front());
    if (lifetime.expired()) return;
    if (finishing_) drained();
  });
}

void ColorSamplingGesture::drained() {
  auto callback = std::move(finishing_);
  const bool valid = valid_; cancel();
  if (callback) callback(valid);
}

}  // namespace vecto::ui::windows
