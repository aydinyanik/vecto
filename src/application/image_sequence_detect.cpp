#include "vecto/application/image_sequence.hpp"


#include <algorithm>
#include <cctype>
#include <numeric>
#include <string_view>
#include <system_error>

namespace vecto::application {
namespace {
struct NumberedName final {
  std::string prefix, digits, suffix;
};

bool all_digits(std::string_view text) {
  return !text.empty() && std::ranges::all_of(text, [](unsigned char c) { return std::isdigit(c) != 0; });
}

// The last run of digits before the extension is the frame number, unless it is a version.
std::optional<NumberedName> numbered_name(std::string_view name) {
  const auto dot = name.rfind('.');
  if (dot == std::string_view::npos) return std::nullopt;
  std::string extension(name.substr(dot));
  std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  if (extension != ".exr") return std::nullopt;
  std::size_t end = dot;
  while (end > 0 && std::isdigit(static_cast<unsigned char>(name[end - 1])) == 0) --end;
  if (end == 0) return std::nullopt;
  std::size_t begin = end;
  while (begin > 0 && std::isdigit(static_cast<unsigned char>(name[begin - 1])) != 0) --begin;
  if (end - begin > 9) return std::nullopt;
  if (begin > 0 && (name[begin - 1] == 'v' || name[begin - 1] == 'V') &&
      (begin == 1 || std::isalnum(static_cast<unsigned char>(name[begin - 2])) == 0))
    return std::nullopt;
  return NumberedName{std::string(name.substr(0, begin)), std::string(name.substr(begin, end - begin)),
                      std::string(name.substr(end))};
}

// Frame numbers beside `name`, with the padding that writes them back.
struct Siblings final {
  std::vector<std::int64_t> frames;
  int padding{};
};
Siblings sibling_frames(const std::filesystem::path& directory, const std::string& prefix, const std::string& suffix) {
  Siblings result;
  std::size_t shortest = 64, longest = 0;
  bool leading_zero = false;
  std::error_code error;
  for (std::filesystem::directory_iterator entry(directory, error), end; !error && entry != end; entry.increment(error)) {
    if (std::error_code kind; !entry->is_regular_file(kind) || kind) continue;
    const auto text = utf8_path_text(entry->path().filename());
    if (text.size() <= prefix.size() + suffix.size() || !text.starts_with(prefix) || !text.ends_with(suffix)) continue;
    const auto digits = std::string_view(text).substr(prefix.size(), text.size() - prefix.size() - suffix.size());
    if (!all_digits(digits) || digits.size() > 9) continue;
    result.frames.push_back(std::stoll(std::string(digits)));
    shortest = std::min(shortest, digits.size());
    longest = std::max(longest, digits.size());
    leading_zero = leading_zero || (digits.size() > 1 && digits.front() == '0');
  }
  std::ranges::sort(result.frames);
  // Mixed lengths are only unpadded numbers (9, 10, 11); padded names of two widths are not one series.
  if (shortest != longest && leading_zero) result.frames.clear();
  result.padding = int(shortest);
  return result;
}

bool same_layout(const std::vector<image_io::ExrPass>& a, const std::vector<image_io::ExrPass>& b) {
  return a.size() == b.size() && std::ranges::equal(a, b, [](const image_io::ExrPass& x, const image_io::ExrPass& y) {
    return x.name == y.name && x.width == y.width && x.height == y.height;
  });
}
}  // namespace

std::optional<DetectedImageSequence> detect_exr_sequence(const std::filesystem::path& frame, double rate) {
  const auto name = numbered_name(utf8_path_text(frame.filename()));
  if (!name) return std::nullopt;
  auto directory = frame.parent_path();
  const auto siblings = sibling_frames(directory, name->prefix, name->suffix);
  if (siblings.frames.size() < 2) return std::nullopt;
  std::int64_t step = 0;
  for (std::size_t n = 1; n < siblings.frames.size(); ++n)
    step = std::gcd(step, siblings.frames[n] - siblings.frames[n - 1]);
  const auto path_of = [&](std::int64_t number) {
    auto digits = std::to_string(number);
    if (int(digits.size()) < siblings.padding) digits.insert(0, std::size_t(siblings.padding) - digits.size(), '0');
    const auto file = name->prefix + digits + name->suffix;
    return directory / std::filesystem::path(std::u8string(file.begin(), file.end()));
  };
  DetectedImageSequence detected;
  detected.first = path_of(siblings.frames.front());
  try {
    // Files of different renders can share a numbered name; a sequence has one layout.
    if (!same_layout(image_io::read_exr_passes(detected.first), image_io::read_exr_passes(path_of(siblings.frames.back()))))
      return std::nullopt;
  } catch (const std::exception&) {
    return std::nullopt;  // Place reports the chosen file on its own terms.
  }
  detected.directory = std::move(directory);
  detected.frames = std::size_t((siblings.frames.back() - siblings.frames.front()) / step) + 1;
  detected.sequence = {name->prefix, name->suffix, std::int32_t(siblings.frames.front()), std::int32_t(step),
                       siblings.padding, rate, core::ImageSequenceMissing::hold};
  return detected;
}

core::ImageIntent image_sequence_request(core::ImageIntent request, const DetectedImageSequence& detected) {
  const auto& s = detected.sequence;
  request.locator = utf8_path_text(detected.directory);
  request.input_space = core::ImageInputSpace::linear_srgb;  // Read as a CG render's linear light.
  request.original.reset();
  auto& video = request.video.emplace();
  video.duration_seconds = double(detected.frames) * s.frame_step / s.rate;
  video.frames_per_second = s.rate / s.frame_step;
  video.embedded_audio = false;
  video.editorial.emplace();
  video.editorial->origin = {0, s.rate};
  video.editorial->sequence = s;
  // The clip's name: the frames' shared name without the separators next to the number.
  auto title = s.prefix;
  while (!title.empty() && (title.back() == '.' || title.back() == '_' || title.back() == '-' || title.back() == ' '))
    title.pop_back();
  if (!title.empty()) request.name = std::move(title);
  return request;
}

void refresh_image_sequence_range(core::ImageIntent& image) {
  if (!is_image_sequence(image)) return;
  const auto& s = *image.video->editorial->sequence;
  if (s.missing == core::ImageSequenceMissing::error) return;
  const auto siblings = sibling_frames(
      std::filesystem::path(std::u8string(image.locator.begin(), image.locator.end())), s.prefix, s.suffix);
  if (siblings.frames.empty() || siblings.frames.back() < s.start_frame) return;
  const auto frames = (siblings.frames.back() - s.start_frame) / s.frame_step + 1;
  auto& video = *image.video;
  // A clip without a trim out point extends with its frames; a trimmed one keeps its out point.
  video.duration_seconds = std::max(double(frames) * s.frame_step / s.rate,
                                    std::max(video.source_out, video.source_in + s.frame_step / s.rate));
}
}  // namespace vecto::application
