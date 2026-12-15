#include "vecto/core/references.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/document_intents.hpp"
#include <algorithm>
#include <map>
#include <set>

namespace vecto::core {
std::filesystem::path reference_file_path(std::string_view utf8) {
  return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}
std::string reference_utf8_path(const std::filesystem::path& path) {
  const auto utf8 = path.lexically_normal().generic_u8string();
  return {utf8.begin(), utf8.end()};
}
std::string stored_reference_path(std::string_view locator, bool relative, const std::filesystem::path& document_path) {
  auto path = reference_file_path(locator);
  if (relative && !document_path.empty() && path.is_absolute()) {
    const auto local = path.lexically_relative(std::filesystem::absolute(document_path).parent_path());
    if (!local.empty()) path = local;
  }
  return reference_utf8_path(path);
}
std::string resolve_reference_path(std::string_view input, const std::filesystem::path& document_path) {
  if (input.empty()) return {};
  auto path = reference_file_path(input);
  if (path.is_relative()) {
    if (document_path.empty()) return {}; // Never interpret a typed relative link against process cwd.
    path = std::filesystem::absolute(document_path).parent_path() / path;
  }
  return reference_utf8_path(path);
}
ReferencePathEdit reference_path_edit(const Document& document, const ReferenceUse& use) {
  ReferencePathEdit result{use, {}, true};
  if (use.kind == ReferenceKind::data) {
    // A Data Source is its own owner (data-sources.md 5).
    if (const auto* source = document.data.find(use.owner)) {
      result.locator = source->locator; result.relative_path = source->relative_path;
    }
    return result;
  }
  if (const auto* image = document.raster.find_image(use.owner)) {
    result.locator = image->locator; result.relative_path = image->relative_path;
  } else if (use.kind == ReferenceKind::alembic) {
    if (const auto* group = document.find_group(use.owner); group && group->alembic) {
      result.locator = group->alembic->locator; result.relative_path = group->alembic->relative_path;
    }
  } else if (use.kind == ReferenceKind::font) {
    if (const auto* text = document.find_text(use.owner)) for (const auto& link : text->linked_fonts)
      if (link.family == use.slot && link.style == use.font_style) { result.locator = link.locator; result.relative_path = link.relative_path; break; }
  } else if (const auto* sound = document.find_sound(use.owner)) {
    result.locator = sound->sound_audio.source.locator; result.relative_path = sound->sound_audio.source.relative_path;
  }
  return result;
}
std::vector<ExternalReference> external_references(const Document& document) {
  std::map<std::string, ExternalReference> rows;
  const auto add = [&](ReferenceUse use, const std::string& locator, const std::string& digest,
                       bool relative, std::string details) {
    const auto key = std::to_string(static_cast<int>(use.kind)) + '\n' + locator + '\n' + digest + '\n' + use.slot + '\n' + use.font_style;
    auto [found, inserted] = rows.try_emplace(key);
    auto& row = found->second;
    if (inserted) {
      row.key = key; row.kind = use.kind; row.locator = locator; row.digest = digest;
      row.relative_path = relative; row.details = std::move(details);
      row.name = use.kind == ReferenceKind::font ? use.slot : reference_utf8_path(reference_file_path(locator).filename());
      if (row.name.empty()) row.name = locator;
    } else if (relative != row.relative_path) row.mixed_path_mode = true;
    if (std::ranges::find(row.uses, use) == row.uses.end()) row.uses.push_back(std::move(use));
  };
  for (const auto& image : document.raster.images()) {
    if (image.embedded) continue;
    auto kind = image.gltf ? ReferenceKind::gltf : ReferenceKind::image;
    if (image.video) kind = ReferenceKind::video;
    if (image.video && image.video->editorial && image.video->editorial->sequence) kind = ReferenceKind::sequence;
    if (is_editorial_audio(image)) kind = ReferenceKind::audio;
    auto details = std::to_string(image.width) + " × " + std::to_string(image.height) + " document units · " + image.interpretation;
    if (image.video) details += " · " + std::to_string(image.video->duration_seconds) + " s · " + std::to_string(image.video->frames_per_second) + " fps";
    add({image.id, kind, {}}, image.locator, image.digest, image.relative_path, std::move(details));
  }
  for (const auto& group : document.groups()) if (group.alembic) {
    const auto& abc = *group.alembic;
    add({group.id, ReferenceKind::alembic, {}}, abc.locator, abc.fingerprint, abc.relative_path,
        "Alembic cameras · Y up · Centimeters · " + std::to_string(group.children.size()) + " proxies");
  }
  const auto sound = [&](const auto& objects) {
    for (const auto& object : objects) {
      const auto& source = object.sound_audio.source;
      if (!source.locator.empty()) add({object.id, ReferenceKind::audio, {}}, source.locator,
          source.fingerprint, source.relative_path, "Sound WAV");
    }
  };
  sound(document.effectors()); sound(document.fields());
  for (const auto& text : document.texts()) {
    const auto families = reference_font_requests(document, text);
    for (const auto& [family, style] : families) {
      const auto link = std::ranges::find_if(text.linked_fonts, [&](const auto& item) { return item.family == family && item.style == style; });
      if (link == text.linked_fonts.end()) add({text.id, ReferenceKind::font, family, style}, {}, {}, false, "Requested: " + family + " · " + style);
      else add({text.id, ReferenceKind::font, family, style}, link->locator, link->digest, link->relative_path,
          "Requested: " + family + " · " + style + " · Resolved: " + link->resolved_family);
    }
  }
  // Every Data Source is listed, used or not; it is its own owner (data-sources.md 5).
  for (const auto& source : document.data.sources()) {
    const auto key = std::to_string(static_cast<int>(ReferenceKind::data)) + '\n' + source.id.text();
    auto& row = rows[key];
    row.key = key; row.kind = ReferenceKind::data;
    // A URL source has no file: file actions (checks, collection, relative paths) skip it.
    row.locator = source.locator;
    row.digest = std::string(source.data.digest()); row.relative_path = source.relative_path;
    row.name = source.name.empty() ? data_source_default_name(source) : source.name;
    row.details = (!source.url.empty() ? "Data URL · " + source.url : std::string(source.locator.empty() ? "Pushed data" : "Data file")) + " · " +
        std::string(data_format_name(source.format)) +
        (source.format == DataFormat::json
             ? source.records_path.empty() ? std::string{} : " · " + source.records_path
             : " · " + std::string(data_delimiter_name(source.delimiter)) + (source.header ? " · header" : ""));
    row.uses.push_back({source.id, ReferenceKind::data, {}});
  }
  std::vector<ExternalReference> result;
  for (auto& [key, row] : rows) { (void)key; result.push_back(std::move(row)); }
  return result;
}
ActionResult edit_reference_paths(Document& document, const std::vector<ReferencePathEdit>& edits) {
  auto candidate = document;
  for (const auto& edit : edits) {
    if (candidate.effective_lock(edit.use.owner, LockScope::full_branch) || edit.locator.empty() ||
        !reference_file_path(edit.locator).is_absolute()) return {false, "Reference is locked or its resolved path is invalid"};
    bool changed = false;
    if (edit.use.kind == ReferenceKind::data) {
      // Relinking a Data Source edits the shared record; its runtime data reloads separately.
      if (const auto* source = candidate.data.find(edit.use.owner)) {
        auto value = *source; value.locator = edit.locator; value.relative_path = edit.relative_path; value.url.clear();
        follow_relinked_format(value);
        changed = candidate.data.replace(std::move(value));
      }
    } else if (const auto* source = candidate.raster.find_image(edit.use.owner)) {
      auto value = *source; value.locator = edit.locator; value.relative_path = edit.relative_path;
      changed = candidate.raster.replace_image(edit.use.owner, std::move(value));
    } else if (edit.use.kind == ReferenceKind::alembic) {
      if (const auto* group = candidate.find_group(edit.use.owner); group && group->alembic) {
        auto value = *group; value.alembic->locator = edit.locator; value.alembic->relative_path = edit.relative_path;
        changed = candidate.replace_group(edit.use.owner, std::move(value));
      }
    } else if (edit.use.kind == ReferenceKind::font) {
      if (const auto* text = candidate.find_text(edit.use.owner)) {
        auto value = *text;
        const auto link = std::ranges::find_if(value.linked_fonts, [&](const auto& item) {
          return item.family == edit.use.slot && item.style == edit.use.font_style;
        });
        if (link != value.linked_fonts.end()) {
          link->locator = edit.locator; link->relative_path = edit.relative_path;
          changed = candidate.replace_text(edit.use.owner, std::move(value));
        }
      }
    } else {
      const SoundObjectIntent* sound = candidate.find_effector(edit.use.owner);
      if (!sound) sound = candidate.find_field(edit.use.owner);
      if (sound) {
        auto value = *sound; value.sound_audio.source.locator = edit.locator; value.sound_audio.source.relative_path = edit.relative_path;
        changed = candidate.replace_sound(edit.use.owner, value);
      }
    }
    if (!changed) return {false, "Reference owner no longer exists or is invalid"};
  }
  document = std::move(candidate);
  return {true, {}};
}
} // namespace vecto::core
