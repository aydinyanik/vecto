// SWATCH-003 editor commands: swatch import/paste, user libraries and the library
// side of undo/redo (refused when another document changed the entry since).
#include "vecto/core/editor_core.hpp"
#include "vecto/core/swatch_commands.hpp"
#include "vecto/core/swatch_exchange.hpp"
#include "vecto/application/color_exposure.hpp"
#include "vecto/core/evaluated_shared_vector.hpp"
#include "vecto/core/swatch.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace vecto::core {
namespace {
ActionResult success(std::string message = {}) { return {true, std::move(message)}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }

std::filesystem::path library_file(const std::filesystem::path& directory, std::string_view name) {
  return directory / std::filesystem::path(std::u8string(name.begin(), name.end()) +
                                           std::u8string(kSwatchLibraryExtension.begin(), kSwatchLibraryExtension.end()));
}

// Maps a stop-linked color swatch of `from` into `to`: by library origin, else by transfer.
Uuid map_dependency(const Document& from, const Uuid& id, Document& to, bool to_library, std::string_view library) {
  const auto* swatch = from.swatches.find_swatch(id);
  if (!swatch) return {};
  if (to_library && swatch->source && swatch->source->library == library && to.swatches.find_swatch(swatch->source->swatch))
    return swatch->source->swatch;
  if (!to_library)
    for (const auto& candidate : to.swatches.swatches().swatches)
      if (candidate.source && candidate.source->library == library && candidate.source->swatch == id) return candidate.id;
  const auto transfer = transfer_swatches(from, to, {id}, library, to_library ? std::string_view{} : library);
  const auto mapped = transfer.target_of(id).value_or(Uuid{});
  if (to_library && !mapped.empty()) (void)to.swatches.set_swatch_source(mapped, std::nullopt);
  return mapped;
}

// Replaces value, type, animation and stop links of `to_id` with those of `from_id`.
bool copy_swatch_state(const Document& from, const Uuid& from_id, Document& to, const Uuid& to_id,
                       bool to_library, std::string_view library) {
  const auto* source = from.swatches.find_swatch(from_id);
  const auto* target = to.swatches.find_swatch(to_id);
  if (!source || !target || source->kind != target->kind) return false;
  std::vector<Uuid> tracks;
  for (const auto& track : to.base_animation_tracks()) if (track.owner == to_id) tracks.push_back(track.id);
  for (const auto& track : tracks) (void)to.delete_animation_track(track);
  std::vector<AnimationPropertyAddress> linked;
  for (const auto& link : to.swatches.swatches().links) if (link.target.owner == to_id) linked.push_back(link.target);
  if (!linked.empty()) (void)to.swatches.unlink_swatch(linked);
  const bool value = source->kind == SwatchKind::color ? to.swatches.set_swatch_color(to_id, source->color)
                                                       : to.swatches.set_swatch_stops(to_id, source->stops);
  if (!value || (target->type != source->type && !to.swatches.set_swatch_type(to_id, source->type))) return false;
  for (const auto& track : from.base_animation_tracks())
    if (track.owner == from_id) (void)to.paste_animation_track(track, {to_id, track.property});
  std::vector<SwatchLink> links;
  for (const auto& link : from.swatches.swatches().links) if (link.target.owner == from_id) links.push_back(link);
  for (const auto& link : links)
    if (const auto dependency = map_dependency(from, link.swatch, to, to_library, library); !dependency.empty())
      (void)to.swatches.link_swatch(dependency, {{to_id, link.target.property}});
  return true;
}
// Entry states as persisted: the file is re-read so later comparisons match exactly.
std::optional<std::vector<SwatchLibraryEntry>> persisted_entries(const std::filesystem::path& file,
                                                                 const std::vector<Uuid>& ids) {
  Document library;
  if (!read_swatch_library(file, library).ok) return std::nullopt;
  std::vector<SwatchLibraryEntry> entries;
  for (const auto& id : ids) entries.push_back(swatch_library_entry(library, id));
  return entries;
}
}  // namespace

ActionResult SwatchCommands::import_swatches(const Document& source, std::vector<Uuid> ids, std::string source_label,
                                             std::string library, std::string label, SwatchTransfer* transfer) {
  SwatchTransfer result;
  // Merges into an active transaction (library chip use + apply is one record).
  auto action = swatch_action(std::move(label), [&] {
    const auto before = editor_.session_.document.swatches.swatches();
    result = transfer_swatches(source, editor_.session_.document, std::move(ids), source_label, library);
    return editor_.session_.document.swatches.swatches() != before;
  });
  if (transfer) *transfer = result;
  if (!action.ok && action.message != "operation made no change") return action;
  if (result.mapped.empty()) return failure("No swatches to import");
  // Everything already present (identical) records nothing but is still usable.
  return success(swatch_transfer_summary(result));
}

ActionResult SwatchCommands::update_swatches_from_library(const std::vector<Uuid>& swatches,
                                                          const std::filesystem::path& directory) {
  std::map<std::string, Document> libraries;
  std::size_t updated = 0, missing = 0;
  std::string error;
  auto action = editor_.structural_action("Update from Library", [&] {
    for (const auto& id : swatches) {
      const auto* swatch = editor_.session_.document.swatches.find_swatch(id);
      if (!swatch || !swatch->source) continue;
      const auto origin = *swatch->source;
      auto found = libraries.find(origin.library);
      if (found == libraries.end()) {
        Document library;
        if (auto read = read_swatch_library(library_file(directory, origin.library), library); !read.ok) {
          error = read.message;
          return false;
        }
        found = libraries.emplace(origin.library, std::move(library)).first;
      }
      if (!found->second.swatches.find_swatch(origin.swatch)) { ++missing; continue; }
      if (swatches_identical(found->second, origin.swatch, editor_.session_.document, id)) continue;
      if (copy_swatch_state(found->second, origin.swatch, editor_.session_.document, id, false, origin.library)) ++updated;
    }
    return updated > 0;
  });
  if (!error.empty()) return failure(error);
  if (!action.ok && action.message != "operation made no change") return action;
  if (!action.ok && !updated)
    return failure(missing ? std::to_string(missing) + " swatch(es) no longer exist in their library"
                           : "Swatches already match their library");
  return success("Updated " + std::to_string(updated) + " from library" +
                 (missing ? " · " + std::to_string(missing) + " missing from library" : std::string{}));
}

ActionResult SwatchCommands::library_edit_action(
    std::string label, const std::filesystem::path& file,
    const std::function<std::optional<std::vector<Uuid>>(Document& library, std::string& error)>& edit) {
  Document library;
  if (auto read = read_swatch_library(file, library); !read.ok) return read;
  std::string error;
  SwatchLibraryEdit record{file, {}, {}};
  auto action = editor_.structural_action(std::move(label), [&] {
    const auto before = library;
    const auto touched = edit(library, error);
    if (!touched || touched->empty()) return false;
    for (const auto& id : *touched) {
      record.before.push_back(swatch_library_entry(before, id));
      record.after.push_back(swatch_library_entry(library, id));
    }
    if (auto written = write_swatch_library(file, library); !written.ok) { error = written.message; return false; }
    if (auto persisted = persisted_entries(file, *touched)) record.after = std::move(*persisted);
    return true;
  });
  if (!action.ok) return failure(error.empty() ? action.message : error);
  editor_.session_.undo.back().library_edit = std::make_shared<const SwatchLibraryEdit>(std::move(record));
  return success();
}

ActionResult SwatchCommands::add_swatches_to_library(const std::vector<Uuid>& swatches, const std::filesystem::path& file,
                                                     std::string source_label) {
  const auto name = swatch_library_name(file);
  SwatchTransfer transfer;
  auto result = library_edit_action("Add to Library '" + name + "'", file,
      [&](Document& library, std::string&) -> std::optional<std::vector<Uuid>> {
        transfer = transfer_swatches(editor_.session_.document, library, swatches, source_label);
        std::vector<Uuid> touched;
        for (const auto& [from, to] : transfer.mapped) {
          (void)library.swatches.set_swatch_source(to, std::nullopt);
          (void)editor_.session_.document.swatches.set_swatch_source(from, SwatchLibrarySource{name, to});
          touched.push_back(to);
        }
        return touched;
      });
  if (!result.ok) return result;
  return success(swatch_transfer_summary(transfer) + " to library '" + name + "'");
}

ActionResult SwatchCommands::save_swatches_to_library(const std::vector<Uuid>& swatches,
                                                      const std::filesystem::path& directory) {
  std::optional<std::string> name;
  for (const auto& id : swatches) {
    const auto* swatch = editor_.session_.document.swatches.find_swatch(id);
    if (!swatch || !swatch->source) continue;
    if (name && *name != swatch->source->library)
      return failure("Save to Library needs swatches from one library");
    name = swatch->source->library;
  }
  if (!name) return failure("Selected swatches did not come from a library");
  auto result = library_edit_action("Save to Library '" + *name + "'", library_file(directory, *name),
      [&](Document& library, std::string&) -> std::optional<std::vector<Uuid>> {
        std::vector<Uuid> touched;
        for (const auto& id : swatches) {
          const auto* swatch = editor_.session_.document.swatches.find_swatch(id);
          if (!swatch || !swatch->source || swatch->source->library != *name) continue;
          const auto entry = swatch->source->swatch;
          if (!library.swatches.find_swatch(entry)) {  // Recreate a removed entry under its id.
            auto copy = *swatch;
            copy.id = entry;
            copy.source.reset();
            copy.group = {};
            if (library.swatches.create_swatch(copy).empty()) continue;
          } else if (swatches_identical(editor_.session_.document, id, library, entry)) {
            continue;
          }
          if (copy_swatch_state(editor_.session_.document, id, library, entry, true, *name)) touched.push_back(entry);
        }
        return touched;
      });
  if (!result.ok && result.message == "operation made no change") return failure("Library already matches");
  return result;
}

ActionResult SwatchCommands::remove_library_swatches(const std::filesystem::path& file, const std::vector<Uuid>& entries) {
  return library_edit_action("Remove from Library '" + swatch_library_name(file) + "'", file,
      [&](Document& library, std::string& error) -> std::optional<std::vector<Uuid>> {
        std::vector<Uuid> present;
        for (const auto& id : entries) if (library.swatches.find_swatch(id)) present.push_back(id);
        if (present.empty() || !library.swatches.delete_swatches(present)) { error = "Library swatch is missing"; return {}; }
        return present;
      });
}

ActionResult SwatchCommands::replay_library_edit(bool redo) {
  auto& entry = redo ? editor_.session_.redo.back() : editor_.session_.undo.back();
  const auto& edit = *entry.library_edit;
  const auto& expected = redo ? edit.before : edit.after;
  const auto& target = redo ? edit.after : edit.before;
  const auto verb = std::string(redo ? "Redo" : "Undo");
  const auto library_name = swatch_library_name(edit.file);
  Document library;
  if (auto read = read_swatch_library(edit.file, library); !read.ok)
    return failure(verb + " unavailable: library '" + library_name + "' cannot be read (" + read.message + ")");
  for (std::size_t index = 0; index < expected.size(); ++index) {
    if (swatch_library_entry(library, expected[index].id).same_state(expected[index])) continue;
    const auto& named = expected[index].swatch ? expected[index].swatch : target[index].swatch;
    return failure(verb + " unavailable: '" + (named ? named->name : expected[index].id.text()) +
                   "' in library '" + library_name +
                   "' was changed by another document since this edit; the newer edit is kept");
  }
  auto restored = restore_swatch_library_entries(library, target);
  if (!restored) return failure(verb + " unavailable: library '" + library_name + "' could not be restored");
  if (auto written = write_swatch_library(edit.file, library); !written.ok) return written;
  std::vector<Uuid> ids;
  for (const auto& state : target) ids.push_back(state.id);
  if (auto persisted = persisted_entries(edit.file, ids)) restored = std::move(persisted);
  auto updated = std::make_shared<SwatchLibraryEdit>(edit);
  (redo ? updated->after : updated->before) = std::move(*restored);
  entry.library_edit = std::move(updated);
  return success();
}

}  // namespace vecto::core
