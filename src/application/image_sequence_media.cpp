#include "vecto/application/image_sequence.hpp"

#include "image_sequence_store.hpp"
#include "vecto/application/video_media.hpp"
#include "vecto/core/video_time_map.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace vecto::application {
namespace {
std::filesystem::path utf8_path(std::string_view text) {
  return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

std::size_t sequence_slots(const core::ImageIntent& intent) {
  const auto& s = *intent.video->editorial->sequence;
  const auto count = std::ceil(intent.video->duration_seconds * s.rate / s.frame_step - 1e-9);
  if (count <= 0 || count > 10000) throw std::runtime_error("Image sequence exceeds the 10000-frame preparation limit");
  return static_cast<std::size_t>(count);
}

ImageSequenceStore::Spec sequence_spec(const core::ImageIntent& intent) {
  return {utf8_path(intent.locator), *intent.video->editorial->sequence, sequence_slots(intent), intent.input_space};
}

class SequenceView;

class SequenceReader final : public core::VideoFrameReader {
 public:
  SequenceReader(std::shared_ptr<const SequenceView> view, std::stop_token stop)
      : view_(std::move(view)), stop_(std::move(stop)) {}
  std::shared_ptr<const core::ImagePixels> frame(double seconds) override;

 private:
  std::shared_ptr<const SequenceView> view_;
  std::stop_token stop_;
};

// One image's window on its sequence's shared frames: its pass and alpha.
class SequenceView final : public core::VideoFrameSource, public std::enable_shared_from_this<SequenceView> {
 public:
  SequenceView(std::shared_ptr<ImageSequenceStore> store, SequencePass pass)
      : store_(std::move(store)), pass_(std::move(pass)) {}

  [[nodiscard]] std::size_t slot(double seconds) const {
    const auto& s = store_->spec().sequence;
    const double frame = seconds * s.rate / s.frame_step;
    if (!std::isfinite(frame) || frame < 0 || frame >= double(store_->spec().slots))
      throw std::runtime_error("Image sequence time is outside its available range");
    return std::min(store_->spec().slots - 1, static_cast<std::size_t>(std::floor(frame + 1e-9)));
  }
  [[nodiscard]] std::shared_ptr<const core::ImagePixels> exact(double seconds, std::stop_token stop) const {
    return store_->wait_frame(slot(seconds), pass_, std::move(stop));
  }
  [[nodiscard]] bool shows(const ImageSequenceStore::Spec& spec, const SequencePass& pass) const {
    return store_->spec() == spec && pass_ == pass;
  }
  [[nodiscard]] const std::shared_ptr<ImageSequenceStore>& store() const noexcept { return store_; }

  std::shared_ptr<const core::ImagePixels> frame(double seconds, bool wait, bool* exact_frame = nullptr) override {
    if (exact_frame) *exact_frame = true;
    if (wait) return exact(seconds, {});
    return store_->held_frame(slot(seconds), pass_, exact_frame);
  }
  bool supports_parallel_cache() const noexcept override { return true; }
  std::shared_ptr<core::VideoFrameReader> make_cache_reader() const override {
    return std::make_shared<SequenceReader>(shared_from_this(), std::stop_token{});
  }
  std::shared_ptr<core::VideoFrameReader> make_analysis_reader(std::stop_token stop) const override {
    return std::make_shared<SequenceReader>(shared_from_this(), std::move(stop));
  }
  std::optional<core::SourceImageDomain> analysis_domain() const override { return store_->domain(); }
  std::optional<std::int64_t> frame_origin() const override { return store_->spec().sequence.start_frame; }
  std::optional<core::ImageSequenceReport> sequence_report() const override { return store_->report(); }
  std::uint64_t content_revision() const noexcept override { return store_->content_revision(); }
  std::uint64_t revision() const noexcept override { return store_->revision(); }
  std::string error() const override { return store_->error(); }

 private:
  std::shared_ptr<ImageSequenceStore> store_;
  SequencePass pass_;
};

std::shared_ptr<const core::ImagePixels> SequenceReader::frame(double seconds) {
  return view_->exact(seconds, stop_);
}
}  // namespace

core::ImageIntent open_image_sequence(const core::ImageIntent& intent, std::stop_token stop) {
  if (!is_image_sequence(intent) || !core::valid_image(intent)) throw std::runtime_error("Invalid image sequence");
  auto store = ImageSequenceStore::acquire(sequence_spec(intent));
  auto result = intent;
  result.digest = store->rescan(stop);
  const auto [width, height] = store->frame_size(stop);
  result.width = width;
  result.height = height;
  result.interpretation = "Image sequence · managed linear sRGB";
  if (!intent.pass.empty()) {
    const auto passes = store->passes();
    if (std::ranges::none_of(passes, [&](const image_io::ExrPass& pass) { return pass.name == intent.pass; }))
      throw std::runtime_error("The image sequence does not store the pass " + intent.pass);
  }
  result.video_source = std::make_shared<SequenceView>(std::move(store), SequencePass{intent.pass, intent.alpha});
  result.video->editorial->missing_reference = false;
  return result;
}

bool image_sequence_source_current(const core::ImageIntent& image) {
  const auto* view = dynamic_cast<const SequenceView*>(image.video_source.get());
  return view && is_image_sequence(image) && view->shows(sequence_spec(image), {image.pass, image.alpha});
}

std::vector<image_io::ExrPass> image_sequence_passes(const core::ImageIntent& image) {
  if (!is_image_sequence(image)) return {};
  if (const auto* view = dynamic_cast<const SequenceView*>(image.video_source.get())) return view->store()->passes();
  return {};
}

core::ImageIntent image_sequence_still(const core::Document& document, core::ImageIntent image, double timeline_seconds) {
  if (!is_image_sequence(image)) throw std::runtime_error("Not an image sequence");
  const auto store = ImageSequenceStore::acquire(sequence_spec(image));
  store->ensure_scanned({});
  const auto& s = *image.video->editorial->sequence;
  // Outside the clip, the frame it would hold there.
  const auto seconds = core::video_source_time(document, image, timeline_seconds).value_or(image.video->source_in);
  const auto limit = store->spec().slots - 1;
  const auto wanted = std::min(limit, static_cast<std::size_t>(std::floor(std::max(0.0, seconds) * s.rate / s.frame_step + 1e-9)));
  const auto slot = store->shown_slot(wanted);
  if (!slot) throw std::runtime_error("No frame of the image sequence exists at this time");
  image.locator = utf8_path_text(store->frame_path(*slot));
  image.video.reset();
  image.video_source.reset();
  image.digest.clear();
  image.original.reset();
  image.interpretation.clear();
  return image;
}

}  // namespace vecto::application
