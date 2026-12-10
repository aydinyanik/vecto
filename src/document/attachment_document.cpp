#include "vecto/core/document.hpp"
#include "vecto/core/primitive_paths.hpp"
#include "vecto/core/attachment.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/primitive_frame.hpp"
#include <algorithm>
#include <set>
#include <cmath>
namespace vecto::core {
const AttachmentRole* AttachmentFamily::attachment_role(const Uuid& id) const noexcept {
  const auto at=std::ranges::find(doc().attachment_roles_,id,&AttachmentRole::id);
  return at==doc().attachment_roles_.end()?nullptr:&*at;
}
const AttachmentTag* AttachmentFamily::attachment_tag(const Uuid& owner) const noexcept {
  const auto at=std::ranges::find(doc().attachment_tags_,owner,&AttachmentTag::owner);
  return at==doc().attachment_tags_.end()?nullptr:&*at;
}
Uuid AttachmentFamily::create_attachment_role(std::string name) {
  if(name.empty()||name.size()>128||name.find_first_not_of(" \t\r\n")==std::string::npos)return {};
  const auto id=make_uuid_v7();doc().attachment_roles_.push_back({id,std::move(name)});doc().mark_changed({},false);return id;
}
bool AttachmentFamily::rename_attachment_role(const Uuid& id,std::string name) {
  auto* role=doc().mutable_find<AttachmentRole>(id);
  if(!role||name.empty()||name.size()>128||name.find_first_not_of(" \t\r\n")==std::string::npos)return false;
  role->name=std::move(name);doc().mark_changed({},false);return true;
}
bool AttachmentFamily::set_attachment_tag(AttachmentTag value) {
  const auto* group=doc().find_group(value.owner);
  if(!group||!group->children.empty()||!attachment_role(value.role)||doc().effective_lock(value.owner,LockScope::transform))return false;
  if(value.parent_bounds&&(!group->parent||!std::isfinite(value.parent_bounds->x)||!std::isfinite(value.parent_bounds->y)||
      value.parent_bounds->x<0||value.parent_bounds->x>1||value.parent_bounds->y<0||value.parent_bounds->y>1))return false;
  if(auto* old=doc().mutable_find<AttachmentTag>(value.owner)) {value.id=old->id;*old=value;}
  else {value.id=make_uuid_v7();doc().attachment_tags_.push_back(value);}
  doc().mark_changed({value.owner},false);return true;
}
bool AttachmentFamily::remove_attachment_tag(const Uuid& owner) {
  if(doc().effective_lock(owner,LockScope::transform))return false;
  if(!doc().attachment_tags_.erase_if([&](const auto& t){return t.owner==owner;}))return false;
  doc().mark_changed({owner},false);return true;
}
bool AttachmentFamily::valid_attachments() const noexcept {
  std::set<std::string> ids,owners;
  for(const auto& r:doc().attachment_roles_)if(!is_uuid_v7(r.id.text())||!ids.insert(r.id.text()).second||
      r.name.empty()||r.name.size()>128)return false;
  for(const auto& t:doc().attachment_tags_) {
    const auto* group=doc().find_group(t.owner);
    if(!group||!group->children.empty()||!attachment_role(t.role)||!is_uuid_v7(t.id.text())||
        !ids.insert(t.id.text()).second||!owners.insert(t.owner.text()).second)return false;
    if(t.parent_bounds&&(!group->parent||!std::isfinite(t.parent_bounds->x)||!std::isfinite(t.parent_bounds->y)||
        t.parent_bounds->x<0||t.parent_bounds->x>1||t.parent_bounds->y<0||t.parent_bounds->y>1))return false;
  }
  return true;
}
std::optional<Rect> attachment_geometry_bounds(const Document& doc,const Uuid& id) {
  if(const auto* p=doc.find_primitive(id))return make_primitive_path(artboard_sized_primitive(doc,*p)).bounds;
  if(const auto* p=doc.find_path(id))return evaluate_live_path_corners(*p).bounds;
  std::optional<Rect> result;
  if(const auto* g=doc.find_group(id))for(const auto& child:g->children) {
    if(doc.attachments.attachment_tag(child))continue;
    if(const auto bounds=attachment_geometry_bounds(doc,child)) {
      const auto transformed=transformed_bounds(*bounds,affine_from(*doc.transform_of(child)));
      result=result?united(*result,transformed):transformed;
    }
  }
  return result;
}
AffineTransform attachment_local_matrix(const Document& doc,const Uuid& id) {
  const auto* transform=doc.transform_of(id);if(!transform)return {};
  auto matrix=affine_from(*transform);const auto* tag=doc.attachments.attachment_tag(id);
  if(const auto* rig=doc.rig_mapping(id))matrix=compose(*rig,matrix);
  if(tag&&tag->parent_bounds)if(const auto parent=doc.parent_of(id))
    if(const auto bounds=attachment_geometry_bounds(doc,*parent)) {
      matrix.tx+=bounds->x+bounds->width*tag->parent_bounds->x;
      matrix.ty+=bounds->y+bounds->height*tag->parent_bounds->y;
    }
  return matrix;
}
}

namespace vecto::core {

const std::vector<AttachmentRole>& AttachmentFamily::attachment_roles() const noexcept {return doc().attachment_roles_;}

const std::vector<AttachmentTag>& AttachmentFamily::attachment_tags() const noexcept {return doc().attachment_tags_;}

std::vector<AttachmentRole>& AttachmentFamily::mutable_attachment_roles() { return doc().attachment_roles_.write(); }

}  // namespace vecto::core
