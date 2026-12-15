#include "vecto/core/document_codec.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/image_limits.hpp"
#include "vecto/core/document_intents.hpp"
#include "project_storage.hpp"
#include "project_thumbnail.hpp"
#include "project_paint.hpp"
#include <algorithm>
#include <fstream>
#include <sstream>
#include <set>

namespace vecto::core {
namespace {
using namespace project_storage;
constexpr std::string_view magic = "VECTO-PROJECT-1\n";
struct Resource { std::string owner, hash; std::uint64_t size{}; };
void map_locators(auto& images, auto& groups, auto& effectors, auto& fields, auto& texts, const auto& transform) {
  for (auto& image : images) if (!image.embedded) transform(image.locator, image.relative_path);
  for (auto& group : groups) if (group.alembic) transform(group.alembic->locator, group.alembic->relative_path);
  for (auto& object : effectors) transform(object.sound_audio.source.locator, object.sound_audio.source.relative_path);
  for (auto& object : fields) transform(object.sound_audio.source.locator, object.sound_audio.source.relative_path);
  for (auto& text : texts) for (auto& font : text.linked_fonts) transform(font.locator, font.relative_path);
}
bool folder_manifest(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  char prefix[16]{}; in.read(prefix, sizeof prefix);
  return std::string_view(prefix, sizeof prefix) == magic;
}
std::string resource_name(const Resource& resource) { return resource.owner.starts_with("image:") ? "Images/" + resource.hash + ".bin" : "Paint/" + resource.hash + ".vtp"; }
void write_string(std::ostream& out, std::string_view text) {
  number(out, text.size(), 8); out.write(text.data(), static_cast<std::streamsize>(text.size()));
}
std::string manifest(std::string_view scene, const std::vector<Resource>& resources) {
  require(scene.size() <= 256ULL * 1024 * 1024 && resources.size() <= 100000, "Project manifest exceeds format limits");
  std::uint64_t total{};
  for (const auto& resource : resources) {
    require(resource.size <= max_entry && resource.size <= max_project - total, "Paint data exceeds project format limits");
    total += resource.size;
  }
  std::ostringstream body(std::ios::binary);
  number(body, resources.size(), 4);
  for (const auto& resource : resources) {
    write_string(body, resource.owner); body << resource.hash; number(body, resource.size, 8);
  }
  write_string(body, scene);
  const auto data = body.str();
  return std::string(magic) + digest(data) + "\n" + data;
}
std::string parse_manifest(std::string_view text, std::vector<Resource>& resources) {
  require(text.starts_with(magic) && text.size() >= magic.size() + 65,
          "Unsupported project format. Legacy JSON .vecto documents are not supported.");
  const auto data = text.substr(magic.size() + 65);
  require(text[magic.size() + 64] == '\n' && text.substr(magic.size(), 64) == digest(data),
          "Project manifest checksum mismatch");
  std::istringstream in(std::string{data}, std::ios::binary);
  const auto count = number(in, 4); require(count <= 100000);
  std::set<std::string> owners;
  std::uint64_t total{};
  for (std::uint64_t i = 0; i < count; ++i) {
    const auto length = number(in, 8); require(length <= 128);
    Resource resource{read_bytes(in, length), read_bytes(in, 64), number(in, 8)};
    require(resource.hash.find_first_not_of("0123456789abcdef") == std::string::npos &&
            resource.size <= max_entry && resource.size <= max_project - total && owners.insert(resource.owner).second);
    total += resource.size; resources.push_back(std::move(resource));
  }
  const auto length = number(in, 8); require(length <= 256ULL * 1024 * 1024, "Project scene exceeds 256 MiB");
  auto scene = read_bytes(in, length); require(in.peek() == std::char_traits<char>::eof());
  return scene;
}
}
ActionResult DocumentCodec::write_atomic(const std::filesystem::path& path, const Document& document,
    const DocumentViewSettings& view_settings, ProjectStorage storage, std::string_view thumbnail) {
  try {
    require(document.finite(), "Document intent is not finite");
    require(!view_settings.transparency_background ||
            !transparency_background_name(*view_settings.transparency_background).empty(), "Invalid transparency background");
    auto portable = document;
    map_locators(portable.images_, portable.groups_, portable.effectors_, portable.fields_, portable.texts_,
      [&](std::string& locator, bool relative) { if (!locator.empty()) locator = stored_reference_path(locator, relative, path); });
    // Data Sources (data-sources.md 3.1): the file location and Files folder use the reference path contract.
    for (auto& source : portable.data_sources_) {
      if (!source.locator.empty()) source.locator = stored_reference_path(source.locator, source.relative_path, path);
      if (!source.files_folder.empty())
        source.files_folder = stored_reference_path(source.files_folder, source.files_folder_relative, path);
    }
    portable.custom_properties.rewrite_preset_fallbacks([&](Document& fallback) {
      map_locators(fallback.images_, fallback.groups_, fallback.effectors_, fallback.fields_, fallback.texts_,
          [&](std::string& locator, bool relative) { if (!locator.empty()) locator = stored_reference_path(locator, relative, path); });
    });
    Files files;
    std::vector<Resource> resources;
    for (auto& layer : portable.paint_layers_) {
      auto data = encode_paint(layer);
      Resource resource{layer.id.text(), digest(data), data.size()};
      files.try_emplace(resource_name(resource), std::move(data)); resources.push_back(std::move(resource));
      layer.tiles.clear(); if (layer.indexed) layer.indexed->tiles.clear();
    }
    for(const auto& image:portable.images_)if(image.embedded) {
      require(image.original && !image.original->bytes.empty(),"Embedded image source is unavailable; relink before saving");
      const auto& bytes=image.original->bytes;
      std::string data(reinterpret_cast<const char*>(bytes.data()),bytes.size());
      Resource resource{"image:"+image.id.text(),digest(data),data.size()};
      require(resource.hash==image.digest,"Embedded image checksum differs from accepted source");
      files.try_emplace(resource_name(resource),std::move(data));resources.push_back(std::move(resource));
    }
    files.emplace("Project.vecto", manifest(encode(portable, view_settings), resources));
    if (!thumbnail.empty()) {
      require(thumbnail.size() <= max_thumbnail_bytes, "Project thumbnail is too large");
      files.emplace(std::string(thumbnail_name), std::string(thumbnail));
    }
    const bool folder = storage == ProjectStorage::folder ||
      (storage == ProjectStorage::preserve && folder_manifest(path));
    if (folder) {
      require(!path.parent_path().empty(), "Folder projects require a project directory");
      std::filesystem::create_directories(path.parent_path() / "Paint");
      std::filesystem::create_directories(path.parent_path() / "Images");
      for (const auto& resource : resources) {
        const auto target = path.parent_path() / resource_name(resource);
        if (std::filesystem::exists(target)) {
          require(std::filesystem::file_size(target) == resource.size && digest(read_file(target)) == resource.hash,
                  "Existing paint resource is corrupt; save to a new project folder");
          continue;
        }
        write_durable(target, [&](std::ostream& out) { out << files.at(resource_name(resource)); });
      }
      // The thumbnail is a replaceable preview, not a referenced resource.
      if (!thumbnail.empty())
        write_durable(path.parent_path() / thumbnail_name, [&](std::ostream& out) { out << thumbnail; });
      // Commit only after all referenced immutable files are durable. Keep unreferenced
      // generations conservatively: copied manifests may still reference them. Backups
      // are independent ZIPs, never shared references into this directory.
      write_durable(path, [&](std::ostream& out) { out << files.at("Project.vecto"); });
    } else {
      write_durable(path, [&](std::ostream& out) { write_zip(out, files); });
    }
    return {true, {}};
  } catch (const std::exception& error) { return {false, path.string() + ": " + error.what()}; }
}
std::optional<ProjectStorage> DocumentCodec::stored_storage(const std::filesystem::path& path) {
  if (!std::ifstream(path, std::ios::binary)) return std::nullopt;
  return folder_manifest(path) ? ProjectStorage::folder : ProjectStorage::single_file;
}
ActionResult DocumentCodec::read(const std::filesystem::path& path, Document& output,
    DocumentViewSettings* view_settings) {
  try {
    const bool folder = folder_manifest(path);
    Files files;
    if (folder) files.emplace("Project.vecto", read_file(path));
    else {
      std::ifstream in(path, std::ios::binary);
      require(bool(in), "Cannot open project");
      // An empty file is usually one still downloading or syncing, not an old format.
      const auto first = in.peek();
      require(first != std::char_traits<char>::eof(),
              "The project file is empty. It may still be downloading or syncing; "
              "try again when it has finished.");
      require(first != '{', "Unsupported project format. Legacy JSON .vecto documents are not supported.");
      require(first == 'P',
              "This file is not a Vecto project, or it is incomplete or damaged. "
              "If it was downloaded or shared, get a fresh copy.");
      files = read_zip(in);
    }
    std::vector<Resource> resources;
    const auto scene = parse_manifest(files.at("Project.vecto"), resources);
    Document staged(false); DocumentViewSettings staged_view;
    const auto decoded = decode(scene, staged, &staged_view);
    require(decoded.ok, decoded.message);
    const auto embedded=std::ranges::count_if(staged.raster.images(),[](const auto& image){return image.embedded;});
    require(resources.size() == staged.paint_layers_.size()+std::size_t(embedded), "Incomplete project resource manifest");
    std::size_t retained{};
    for(auto& image:staged.images_)if(image.embedded) {
      const auto found=std::ranges::find(resources,"image:"+image.id.text(),&Resource::owner);
      require(found!=resources.end() && found->hash==image.digest,"Missing embedded image resource");
      require(found->size<=image_limits::source_bytes && found->size<=image_limits::retained_source_budget() && retained<=image_limits::retained_source_budget()-found->size,"Embedded images exceed source budget");
      retained+=found->size;
      const auto name=resource_name(*found);
      require(folder || files.contains(name),"Missing embedded image bytes");
      // Borrow the archive entry; only a folder project reads its own copy.
      std::string owned;
      if(folder) owned=read_file(path.parent_path()/name);
      const std::string& data=folder?owned:files.at(name);
      require(data.size()==found->size && digest(data)==found->hash,"Embedded image checksum mismatch");
      auto original=std::make_shared<ImageOriginal>();original->bytes.assign(data.begin(),data.end());image.original=std::move(original);
    }
    // Every layer's decoded size, from its tile headers, before any tile is decompressed:
    // all Paint layers stay in memory, so one total bounds them.
    // Archive entries are borrowed, never moved: identical layers share one
    // content-addressed entry. Only folder projects own their read bytes.
    std::vector<std::string> paint_owned;
    std::vector<const std::string*> paint_data;
    paint_owned.reserve(folder ? staged.paint_layers_.size() : 0);
    paint_data.reserve(staged.paint_layers_.size());
    std::uint64_t paint_bytes{};
    for (const auto& layer : staged.paint_layers_) {
      const auto found = std::ranges::find(resources, layer.id.text(), &Resource::owner);
      require(found != resources.end(), "Missing paint layer resource");
      const auto name = resource_name(*found);
      require(folder || files.contains(name), "Project archive is incomplete: missing paint resource");
      if (folder) paint_owned.push_back(read_file(path.parent_path() / name));
      const std::string& data = folder ? paint_owned.back() : files.at(name);
      require(data.size() == found->size && digest(data) == found->hash,
              "Project still syncing, incomplete or corrupt: paint checksum mismatch");
      // Inline scene tiles, if any, stay held until their resource replaces them.
      paint_bytes += std::max(decoded_paint_bytes(layer), decoded_paint_bytes(data, layer.format));
      require(paint_bytes <= image_limits::decoded_budget(),
              "Paint layers need more than " + image_limits::budget_text(image_limits::decoded_budget()) +
              " of memory on this computer");
      paint_data.push_back(&data);
    }
    for (std::size_t index = 0; index < staged.paint_layers_.size(); ++index) {
      decode_paint(*paint_data[index], staged.paint_layers_[index]);
      if (folder) std::string().swap(paint_owned[index]);
    }
    require(staged.finite(), "Invalid project intent");
    map_locators(staged.images_, staged.groups_, staged.effectors_, staged.fields_, staged.texts_,
      [&](std::string& locator, bool) { if (!locator.empty()) locator = resolve_reference_path(locator, path); });
    for (auto& source : staged.data_sources_) {
      if (!source.locator.empty()) source.locator = resolve_reference_path(source.locator, path);
      if (!source.files_folder.empty()) source.files_folder = resolve_reference_path(source.files_folder, path);
    }
    staged.custom_properties.rewrite_preset_fallbacks([&](Document& fallback) {
      map_locators(fallback.images_, fallback.groups_, fallback.effectors_, fallback.fields_, fallback.texts_,
          [&](std::string& locator, bool) { if (!locator.empty()) locator = resolve_reference_path(locator, path); });
    });
    output = std::move(staged); if (view_settings) *view_settings = std::move(staged_view);
    return {true, {}};
  } catch (const std::exception& error) { return {false, path.string() + ": " + error.what()}; }
}
}  // namespace vecto::core
