#include "vecto/application/asset_library.hpp"
#include "asset_library_internal.hpp"
#include "vecto/core/document.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace vecto::application {
namespace {
void valid_tag(const std::string& tag) {
  if (!asset_library_detail::valid_name(tag) || tag.size() > 128)
    throw std::invalid_argument("AI tags must contain 1–128 printable bytes");
}
void validate(const AssetTagging& value) {
  const auto digest = [](const std::string& text) {
    return text.empty() || (text.size() == 64 && text.find_first_not_of("0123456789abcdef") == std::string::npos);
  };
  if (!digest(value.source_digest) || !digest(value.model_key) || value.suggestions.size() > 10 ||
      value.decisions.size() > 256 || (!value.model_name.empty() && !asset_library_detail::valid_name(value.model_name)))
    throw std::invalid_argument("Invalid AI tag metadata");
  for (const auto& tag : value.suggestions) {
    valid_tag(tag.tag);
    if (!std::isfinite(tag.score)) throw std::invalid_argument("Invalid AI tag score");
  }
  for (const auto& decision : value.decisions) {
    valid_tag(decision.tag);
    if ((!decision.model_name.empty() && !asset_library_detail::valid_name(decision.model_name)) || !digest(decision.model_key))
      throw std::invalid_argument("Invalid reviewed tag origin");
  }
}
}  // namespace

std::vector<std::string> accepted_asset_tags(const AssetTagging& value) {
  std::vector<std::string> result;
  for (const auto& decision : value.decisions) if (decision.accepted) result.push_back(decision.tag);
  return result;
}

namespace asset_library_detail {
AssetTagging read_tagging(const std::filesystem::path& directory) {
  const auto path = io_path(directory) / "tagging.info";
  if (!std::filesystem::exists(path)) return {};
  if (std::filesystem::file_size(path) > 128 * 1024) throw std::runtime_error("Oversized AI tag metadata");
  std::ifstream input(path, std::ios::binary);
  AssetTagging value;
  std::string signature;
  std::size_t count{};
  const auto require = [](bool ok) { if (!ok) throw std::runtime_error("Invalid AI tag metadata"); };
  require(static_cast<bool>(input >> signature >> std::quoted(value.source_digest) >> std::quoted(value.model_key) >>
      std::quoted(value.model_name) >> count));
  require(signature == "VECTO-ASSET-TAGS-1" && count <= 10);
  for (std::size_t i = 0; i < count; ++i) {
    AssetTagScore tag;
    require(static_cast<bool>(input >> std::quoted(tag.tag) >> tag.score));
    value.suggestions.push_back(std::move(tag));
  }
  require(static_cast<bool>(input >> count) && count <= 256);
  for (std::size_t i = 0; i < count; ++i) {
    AssetTagDecision decision;
    require(static_cast<bool>(input >> std::quoted(decision.tag) >> decision.accepted >> std::quoted(decision.model_name) >> std::quoted(decision.model_key)));
    value.decisions.push_back(std::move(decision));
  }
  validate(value);
  return value;
}

void write_tagging(const std::filesystem::path& directory, const AssetTagging& value) {
  validate(value);
  std::ostringstream output;
  output << "VECTO-ASSET-TAGS-1\n" << std::quoted(value.source_digest) << '\n' << std::quoted(value.model_key) << '\n'
         << std::quoted(value.model_name) << '\n' << value.suggestions.size() << '\n' << std::setprecision(9);
  for (const auto& tag : value.suggestions) output << std::quoted(tag.tag) << ' ' << tag.score << '\n';
  output << value.decisions.size() << '\n';
  for (const auto& decision : value.decisions) output << std::quoted(decision.tag) << ' ' << decision.accepted << ' '
      << std::quoted(decision.model_name) << ' ' << std::quoted(decision.model_key) << '\n';
  write_metadata(directory, "tagging.info", output.str());
}
}  // namespace asset_library_detail

LibraryAsset AssetLibrary::tagged_asset(const std::string& id) const {
  return asset_library_detail::read_asset(asset_directory(id));
}
void AssetLibrary::record_tag_suggestions(const std::string& id, const AssetTagging& proposed) const {
  const auto directory = asset_directory(id);
  auto value = proposed;
  value.decisions = asset_library_detail::read_asset(directory).tagging.decisions;
  asset_library_detail::write_tagging(directory, value);
}
void AssetLibrary::review_tag(const std::string& id, const std::string& tag, bool accepted) const {
  valid_tag(tag);
  const auto directory = asset_directory(id);
  auto value = asset_library_detail::read_asset(directory).tagging;
  const auto found = std::ranges::find(value.decisions, tag, &AssetTagDecision::tag);
  if (found == value.decisions.end()) value.decisions.push_back({tag, accepted, value.model_name, value.model_key});
  else found->accepted = accepted;
  asset_library_detail::write_tagging(directory, value);
  if (std::filesystem::exists(directory / "revision.info"))
    asset_library_detail::write_metadata(directory, "revision.info", core::make_uuid_v7().text() + '\n');
}
}  // namespace vecto::application
