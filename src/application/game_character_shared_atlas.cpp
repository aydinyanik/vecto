// GAME-044: Shared Atlas (docs/features/game-character-export.md "Shared Atlas"). Defined
// characters whose Game Export settings name the same Shared Atlas are packed into one page
// set named after it (`<shared atlas>@<scale>x_<n>.png`): each character is planned and rendered
// alone, then the pictures of all of them are packed together, identical pictures once. Each
// character's file lists every shared page (the same page indices) and its own regions. Exporting
// one of them exports all of them into the same folder, because changing one character moves the
// others' pictures on the shared pages.
#include "vecto/application/game_character_shared_atlas.hpp"

#include "vecto/application/game_character_bake.hpp"
#include "vecto/application/game_character_pages.hpp"
#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>

namespace vecto::application {
namespace {

std::string in_quotes(std::string_view text) { return "‘" + std::string(text) + "’"; }

std::string lowercase(std::string text) {
  for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return text;
}

bool same_atlas_settings(const core::GameCharacterIntent& a, const core::GameCharacterIntent& b) {
  return a.atlas_scale == b.atlas_scale && a.padding == b.padding && a.sizes == b.sizes && a.page_size == b.page_size &&
         a.alpha == b.alpha;
}

// A Refused row of the whole group; it names the Shared Atlas.
void refuse(GameCharacterPlan& plan, const std::string& shared, std::string reason) {
  GameCharacterRow row;
  row.id = "shared_atlas:" + shared;
  row.source = plan.root;
  row.name = shared;
  row.feature = "Shared Atlas";
  row.status = GameCharacterStatus::refused;
  row.reason = std::move(reason);
  if (std::ranges::find(plan.rows, row.id, &GameCharacterRow::id) == plan.rows.end()) plan.rows.push_back(std::move(row));
}

std::string first_refusal(const GameCharacterPlan& plan) {
  for (const auto& row : plan.rows)
    if (row.status == GameCharacterStatus::refused && !row.excluded) return row.name + ": " + row.reason;
  return {};
}

std::vector<GameCharacterRegion*> regions_of(GameCharacterAtlas& atlas) {
  std::vector<GameCharacterRegion*> regions;
  for (auto& region : atlas.regions) regions.push_back(&region);
  for (auto& sequence : atlas.sequences)
    for (auto& region : sequence.regions) regions.push_back(&region);
  return regions;
}

bool same_picture(const GameCharacterRegion& a, const GameCharacterRegion& b) {
  return a.width == b.width && a.height == b.height && a.offset_x == b.offset_x && a.offset_y == b.offset_y &&
         a.original_width == b.original_width && a.original_height == b.original_height && a.rotated == b.rotated &&
         a.pixels == b.pixels;
}

// Page sizes without pixels, for the files that list the shared pages.
GameCharacterAtlasPage outline(const GameCharacterAtlasPage& page) { return {page.width, page.height, {}}; }

struct Guard final {
  explicit Guard(bool& flag) : flag_(flag) { flag_ = true; }
  ~Guard() { flag_ = false; }
  Guard(const Guard&) = delete;
  Guard& operator=(const Guard&) = delete;
  bool& flag_;
};

}  // namespace

std::vector<core::Uuid> game_character_shared_atlas_partners(const core::Document& document, const core::Uuid& root) {
  std::vector<core::Uuid> partners;
  const auto* definition = document.characters.find(root);
  if (!definition || definition->game_export.shared_atlas.empty()) return partners;
  for (const auto& other : document.characters.all())
    if (other.owner != root && other.game_export.shared_atlas == definition->game_export.shared_atlas)
      partners.push_back(other.owner);
  // The order the roots were made in (their UUIDv7 text).
  std::ranges::sort(partners, {}, [](const core::Uuid& id) { return id.text(); });
  return partners;
}

void plan_game_character_shared_atlas(const core::Document& document, GameCharacterPlan& plan) {
  static thread_local bool nested = false;
  plan.partners = game_character_shared_atlas_partners(document, plan.root);
  if (plan.partners.empty() || nested) return;
  const Guard guard(nested);
  const auto& shared = plan.settings.shared_atlas;
  std::vector<std::string> names{lowercase(plan.name)};
  for (const auto& partner : plan.partners) {
    const auto other = plan_game_character(document, partner);
    plan.partner_names.push_back(other.name);
    const auto name = in_quotes(document.name_of(partner));
    const auto key = lowercase(other.name);
    if (std::ranges::find(names, key) != names.end()) {
      refuse(plan, shared, name + " writes " + other.name + " like another character of the shared atlas " +
                               in_quotes(shared) + ". Give it a different Output Name.");
    }
    names.push_back(key);
    if (auto problem = game_character_problem(document, partner); !problem.empty()) {
      refuse(plan, shared, name + " shares the atlas " + in_quotes(shared) + " but cannot be exported: " + problem);
      continue;
    }
    if (!same_atlas_settings(plan.settings, document.characters.find(partner)->game_export)) {
      refuse(plan, shared, name + " shares the atlas " + in_quotes(shared) +
                               " with other atlas settings. Give every character of one shared atlas the same "
                               "Atlas Scale, Padding, Sizes, Page Size and Alpha.");
      continue;
    }
    if (!other.exportable())
      refuse(plan, shared, name + " shares the atlas " + in_quotes(shared) + " and has a Refused row (" +
                               first_refusal(other) + "). The characters of one shared atlas export together.");
  }
}

void capture_game_character_partners(const core::EditorServices& editor, GameCharacterSnapshot& snapshot) {
  static thread_local bool nested = false;
  if (nested) return;
  const auto partners = game_character_shared_atlas_partners(snapshot.source, snapshot.root);
  if (partners.empty()) return;
  const Guard guard(nested);
  for (const auto& partner : partners)
    if (game_character_problem(snapshot.source, partner).empty())
      snapshot.partners.push_back(capture_game_character(editor, partner));
}

GameCharacterExport export_shared_game_characters(GameCharacterSnapshot snapshot, std::stop_token stop) {
  auto partners = std::move(snapshot.partners);
  snapshot.partners.clear();
  std::vector<GameCharacterSnapshot*> members{&snapshot};
  for (auto& partner : partners) {
    if (!partner.rasterizer) partner.rasterizer = snapshot.rasterizer;
    members.push_back(&partner);
  }
  std::vector<GameCharacterExport> results(members.size());
  auto& main = results.front();
  main.plan = plan_game_character(snapshot.source, snapshot.root, snapshot.excluded);
  if (!main.plan.exportable()) return std::move(main);
  const auto shared = main.plan.settings.shared_atlas;
  // Each character alone: plan, bake and rest-pose pictures. A partner that cannot export
  // blocks all of them, with a Shared Atlas row on this character.
  const auto blocked = [&](const GameCharacterPlan& plan, std::size_t m) {
    if (m > 0)
      refuse(main.plan, shared, in_quotes(plan.name) + " shares the atlas " + in_quotes(shared) + " and has a Refused row (" +
                                    first_refusal(plan) + "). The characters of one shared atlas export together.");
  };
  for (std::size_t m = 0; m < members.size(); ++m) {
    auto& result = results[m];
    auto& member = *members[m];
    if (m > 0) result.plan = plan_game_character(member.source, member.root);
    if (!result.plan.exportable()) {
      blocked(result.plan, m);
      return std::move(main);
    }
    result.plan = bake_game_character(member, std::move(result.plan), stop);
    if (result.plan.exportable()) result.atlas = build_game_character_atlas(member, result.plan, stop);
    if (!result.plan.exportable()) {
      blocked(result.plan, m);
      return std::move(main);
    }
    if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
  }
  // One layout for all of them; an identical picture is stored once.
  GameCharacterAtlas packed;
  packed.sizes = main.atlas.sizes;
  for (auto& size : packed.sizes) size.pages.clear();
  packed.grid = main.atlas.grid;
  std::vector<std::vector<std::size_t>> picture_of(members.size());
  for (std::size_t m = 0; m < members.size(); ++m) {
    for (auto* region : regions_of(results[m].atlas)) {
      const auto found = std::ranges::find_if(packed.regions, [&](const GameCharacterRegion& known) {
        return same_picture(known, *region);
      });
      picture_of[m].push_back(static_cast<std::size_t>(found - packed.regions.begin()));
      if (found == packed.regions.end()) {
        packed.regions.push_back(*region);
        packed.regions.back().part = SIZE_MAX;  // belongs to no single character
      }
    }
  }
  if (auto problem = lay_out_game_character_pages(packed, main.plan); !problem.empty()) {
    refuse(main.plan, shared, std::move(problem));
    return std::move(main);
  }
  finish_game_character_pages(packed, main.plan);
  for (std::size_t m = 0; m < members.size(); ++m) {
    auto& atlas = results[m].atlas;
    const auto regions = regions_of(atlas);
    for (std::size_t r = 0; r < regions.size(); ++r) {
      const auto& placed = packed.regions[picture_of[m][r]];
      regions[r]->page = placed.page;
      regions[r]->x = placed.x;
      regions[r]->y = placed.y;
    }
    atlas.width = packed.width;
    atlas.height = packed.height;
    atlas.more_pages.clear();
    for (const auto& page : packed.more_pages) atlas.more_pages.push_back(outline(page));
    for (std::size_t s = 1; s < atlas.sizes.size(); ++s) {
      atlas.sizes[s].pages.clear();
      for (const auto& page : packed.sizes[s].pages) atlas.sizes[s].pages.push_back(outline(page));
    }
    atlas.rgba8.clear();
  }
  // The pixels stay with the first character, whose files carry the pages.
  main.atlas.rgba8 = std::move(packed.rgba8);
  main.atlas.more_pages = std::move(packed.more_pages);
  for (std::size_t s = 1; s < main.atlas.sizes.size(); ++s) main.atlas.sizes[s].pages = std::move(packed.sizes[s].pages);
  // Every character's files: JSON, binary and the runtime check; the pages once.
  for (std::size_t m = 0; m < members.size(); ++m) write_game_character_files(*members[m], results[m], m == 0, stop);
  for (std::size_t m = 1; m < members.size(); ++m) {
    auto& partner = results[m];
    main.files->partners.push_back({partner.plan.name, std::move(partner.files->json), std::move(partner.files->binary)});
    partner.files.reset();
    main.partners.push_back(std::move(partner));
  }
  return std::move(main);
}

}  // namespace vecto::application
