#include "vecto/application/svg_import.hpp"
#include "vecto/core/editor.hpp"
#include "vecto/core/swatch_exchange.hpp"
#include "vecto/core/swatch.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <array>
#include <stdexcept>

namespace vecto::core {
namespace {
Uuid insert_svg(Document& document, const HierarchyTarget& target,
                const application::SvgImportNode& node, std::vector<Uuid>& paths) {
  using Kind=application::SvgImportNode::Kind;
  Uuid id;
  if (node.kind==Kind::group) {
    id=document.create_group(target,node.transform,node.name.empty()?"SVG Group":node.name);
    std::size_t index{};
    for (const auto& child:node.children) insert_svg(document,{target.artboard,id,index++},child,paths);
  } else if (node.kind==Kind::path) {
    id=document.create_path(target,node.transform,node.contours,{});
    const auto* path=document.find_path(id);
    if (!path) throw std::runtime_error("Unable to create SVG path");
    paths.push_back(id);
    auto replacement=*path; replacement.even_odd=node.even_odd;
    if (replacement!=*path && !document.replace_path(id,replacement)) throw std::runtime_error("Invalid SVG path");
    for (const auto& paint:node.paints) {
      if (!valid_appearance_entry(paint)) throw std::runtime_error("Unsupported SVG appearance");
      (void)document.appearance.apply_appearance_entry(id,paint);
    }
    const AppearanceTarget appearance{AppearanceOwnerKind::base,id};
    const auto entries=*document.appearance.appearance_entries(appearance);
    for (const auto& entry:entries) {
      if (std::ranges::none_of(node.paints,[&](const auto& p){return p.kind==entry.kind;})) {
        AppearanceProperties properties; properties.enabled=false;
        (void)document.appearance.set_appearance_properties({{appearance,entry.id}},properties);
      }
    }
    // Base entries are ordered back to front, just like SVG paint-order.
    for (std::size_t i=0;i<node.paints.size();++i) {
      const auto* current=document.appearance.appearance_entries(appearance);
      const auto entry=std::ranges::find(*current,node.paints[i].kind,&AppearanceEntry::kind);
      if (entry!=current->end()) (void)document.appearance.move_appearance_entry(appearance,entry->id,i);
    }
  } else {
    auto image=node.image; image.transform=node.transform;
    id=document.raster.create_image(target,image);
  }
  if (id.text().empty()) throw std::runtime_error("Unable to create imported SVG object");
  if (!node.name.empty()) (void)document.rename_node(id,node.name);
  (void)document.set_object_compositing({id},node.opacity,node.blend);
  if (node.visibility!=Visibility::inherit) (void)document.set_visibility({id},node.visibility);
  return id;
}
// SWATCH-003: global swatches from Vecto-written CSS variables (reused when a
// same-name identical swatch exists). Imported solid paints whose color equals a
// restored swatch value exactly (sRGB bytes and alpha) link to it.
void restore_svg_swatches(Document& document, const application::SvgArtwork& artwork, const std::vector<Uuid>& paths) {
  if (artwork.swatches.empty()) return;
  auto source=Document::make_new();
  std::vector<Uuid> ids;
  for (const auto& swatch:artwork.swatches)
    ids.push_back(source.swatches.create_swatch({{},swatch.name,SwatchType::global,SwatchKind::color,{},swatch.value}));
  const auto label=artwork.name.ends_with(".svg")?artwork.name:artwork.name+".svg";
  const auto transfer=transfer_swatches(source,document,ids,label);
  const auto bytes=[](Color color) {
    const auto c=color_in_space(color,ColorSpace::srgb);
    return std::array{sdr_byte(c.red),sdr_byte(c.green),sdr_byte(c.blue),sdr_byte(c.alpha)};
  };
  for (const auto& path:paths) {
    const auto* entries=document.appearance.appearance_entries({AppearanceOwnerKind::base,path});
    if (!entries) continue;
    for (const auto& entry:std::vector<AppearanceEntry>(*entries)) {
      if (entry.material.type!=FillMaterialType::solid) continue;
      for (std::size_t i=0;i<ids.size();++i) {
        const auto target=transfer.target_of(ids[i]);
        if (!target || bytes(entry.color)!=bytes(artwork.swatches[i].value)) continue;
        (void)document.swatches.link_swatch(*target,{{path,appearance_color_animation_property(entry.id)}});
        break;
      }
    }
  }
}
}
ActionResult CreationCommands::import_svg(const application::SvgArtwork& artwork, bool new_artboard, CreationMode mode,
                                          std::string label) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return {false,"Finish the active edit before importing SVG"};
  try {
    Editor staged(editor_.session_.document); staged.session_.active_artboard_id=editor_.session_.active_artboard_id;
    staged.timeline_.current_frame=editor_.timeline_.current_frame;
    staged.session_.selection=editor_.session_.selection; staged.hierarchy.hierarchy_animation_prompt=editor_.hierarchy.hierarchy_animation_prompt;
    auto& candidate=staged.session_.document;
    if (new_artboard) {
      const auto board=make_uuid_v7();
      if (!candidate.create_artboard_after(editor_.session_.active_artboard_id,board,artwork.name))
        return {false,"Unable to create the SVG artboard"};
      const auto* created=candidate.find_artboard(board);
      if ((created->width!=artwork.width || created->height!=artwork.height) &&
          !candidate.resize_artboard(board,artwork.width,artwork.height,ResizeAnchor::top_left))
        return {false,"SVG dimensions are outside the supported artboard range"};
      (void)candidate.set_artboard_background(board,Color{255,255,255,255},true);
      staged.session_.active_artboard_id=board; staged.session_.selection={}; mode=CreationMode::normal;
    }
    // Reuse normal/child/sibling/wrapping creation and its atomic lock checks.
    if (candidate.hierarchy_roots(staged.session_.selection.ordered).empty()) mode=CreationMode::normal;
    std::vector<Uuid> paths;
    const auto creation=staged.creation.create_node(NodeKind::group,mode);
    if (!creation.ok) return creation;
    // The imported paths are rendered changes anyway; skip the per-Group unread proof.
    const Document::RenderedEditScope rendered_edits(candidate);
    for (const auto& root:staged.session_.selection.ordered) {
      auto group=*candidate.find_group(root);
      const auto* board=candidate.owning_artboard(root);
      if (mode==CreationMode::normal)
        group.transform.position={board->width*.5,board->height*.5};
      group.name=artwork.name;
      (void)candidate.replace_group(root,group);
      auto content=artwork.root;
      const auto placement=decompose(compose({1,0,0,1,-artwork.width*.5,-artwork.height*.5},affine_from(content.transform)));
      if(!placement) return {false,"Invalid SVG placement transform"};
      content.transform=*placement;
      insert_svg(candidate,{board->id,root,group.children.size()},content,paths);
    }
    restore_svg_swatches(candidate,artwork,paths);
    const auto before=editor_.snapshot(); editor_.session_.document=std::move(candidate);
    editor_.session_.active_artboard_id=staged.session_.active_artboard_id; editor_.session_.selection=std::move(staged.session_.selection);
    editor_.session_.active_artboard_index_hint=std::size_t(std::ranges::find(editor_.session_.document.artboards(),editor_.session_.active_artboard_id,&ArtboardIntent::id)-editor_.session_.document.artboards().begin());
    editor_.evaluate(); editor_.push_history(std::move(label),before);
    return {true,{}};
  } catch (const std::exception& error) { return {false,error.what()}; }
}
} // namespace vecto::core
