#include "media_source_resources.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/references.hpp"
#include <QtCore/QStandardPaths>
#include <algorithm>
#include <array>
#include <fstream>
#include <map>
#include <stdexcept>

namespace vecto::ui::windows {
void copy_reference_source(const std::filesystem::path& source, const std::filesystem::path& target, std::stop_token stop) {
  const auto before = std::filesystem::last_write_time(source);
  const auto size = std::filesystem::file_size(source);
  std::ifstream input(source, std::ios::binary); std::ofstream output(target, std::ios::binary);
  if (!input || !output) throw std::runtime_error("Cannot copy " + core::reference_utf8_path(source));
  std::array<char, 64 * 1024> buffer{}; std::uintmax_t copied{};
  while (input) {
    if (stop.stop_requested()) throw std::runtime_error("Cancelled");
    input.read(buffer.data(), buffer.size()); output.write(buffer.data(), input.gcount());
    copied += static_cast<std::uintmax_t>(input.gcount());
    if (!output) throw std::runtime_error("Unable to write collected asset (check free space)");
  }
  output.flush();
  if (!input.eof() || !output || copied != size || std::filesystem::last_write_time(source) != before)
    throw std::runtime_error("Source changed during collection");
  output.close(); std::filesystem::last_write_time(target, before);
}
MediaResourceRequest path_media_resources(const core::Document& document, const std::vector<core::Uuid>& targets) {
  MediaResourceRequest result;
  for (const auto& target : targets) {
    const bool bound = std::ranges::any_of(document.custom_properties.all(), [&](const auto& record) {
      return std::ranges::any_of(record.properties, [&](const auto& property) {
        return property.type == core::CustomPropertyType::path &&
            std::ranges::find(property.media_targets, target) != property.media_targets.end();
      });
    });
    if (bound) result.targets.push_back(target);
  }
  if (!result.targets.empty()) result.directory =
      std::filesystem::path(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation).toStdU16String()) /
      "document-resources" / document.id().text() / core::make_uuid_v7().text();
  return result;
}
MediaSourceResources::MediaSourceResources(std::filesystem::path directory) : directory_(std::move(directory)) {
  if (directory_.empty() || !std::filesystem::create_directories(directory_))
    throw std::runtime_error("Cannot prepare a private media resource directory");
}
MediaSourceResources::~MediaSourceResources() {
  if (!retained_) { std::error_code ignored; std::filesystem::remove_all(directory_, ignored); }
}
void MediaSourceResources::prepare(std::vector<core::ImageIntent>& images,
    const std::vector<core::Uuid>& targets, std::stop_token stop) {
  std::map<std::string, std::string> copied;
  for (auto& image : images) {
    if (std::ranges::find(targets, image.id) == targets.end()) continue;
    if (stop.stop_requested()) throw std::runtime_error("Media copy cancelled");
    auto found = copied.find(image.locator);
    if (found == copied.end()) {
      const auto source = core::reference_file_path(image.locator);
      const auto target = directory_ / (core::make_uuid_v7().text() + source.extension().string());
      copy_reference_source(source, target, stop);
      found = copied.emplace(image.locator, core::reference_utf8_path(target)).first;
    }
    image.locator = found->second;
    image.relative_path = true;
    image.embedded = false;
    image.original.reset();
  }
}
}  // namespace vecto::ui::windows
