#include "vecto/core/gltf_hierarchy.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/gltf_source.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/color/icc.hpp"
#include <algorithm>
#include <bit>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <unordered_set>
namespace vecto::core {
namespace {
std::string node_identity(const GltfNode& n) {
  std::ostringstream out;out.imbue(std::locale::classic());out << std::hexfloat << std::quoted(n.name);
  const auto index=[&](const auto& v) {if(v)out << *v;else out << '-';out << ';';};
  index(n.parent);index(n.mesh);index(n.skin);index(n.camera);index(n.light);
  for(auto v:n.translation)out << v << ';';
  for(auto v:n.rotation)out << v << ';';
  for(auto v:n.scale)out << v << ';';
  out << bool(n.matrix) << ';';if(n.matrix)for(auto v:*n.matrix)out << v << ';';
  out << n.weights.size() << ';';return out.str();
}
std::string geometry_identity(const GltfPrimitive& p) {
  // Hash bounded binary chunks; never duplicate a decoded mesh as text or bytes.
  std::vector<std::uint8_t> bytes;bytes.reserve(4096);std::string digest;
  const auto flush=[&] {if(bytes.empty())return;
    const auto part=digest+color::icc::sha256_hex(bytes);
    digest=color::icc::sha256_hex({reinterpret_cast<const std::uint8_t*>(part.data()),part.size()});bytes.clear();};
  const auto integer=[&](std::uint32_t bits) {
    for(unsigned shift=0;shift<32;shift+=8)bytes.push_back(std::uint8_t(bits>>shift));
    if(bytes.size()==4096)flush();};
  const auto scalar=[&](float value) {integer(std::bit_cast<std::uint32_t>(value));};
  for(const auto& v:p.vertices) {
    for(auto c:v.position)scalar(c);
    for(auto j:v.joints)integer(j);
    for(auto w:v.weights)scalar(w);
  }
  integer(std::uint32_t(p.indices.size()));for(auto i:p.indices)integer(i);
  for(const auto& m:p.morphs) {integer(std::uint32_t(m.position.size()));
    for(const auto& v:m.position)for(auto c:v)scalar(c);}
  flush();return digest;
}
}
namespace {
// KHR_gaussian_splatting primitives (gaussian-splats.md section 11, GS-002): one Gaussian
// Splat object per primitive under each node proxy whose node uses the mesh. It links the
// reference's file and streams only its primitive; objects already present keep their
// authored settings. The placeholder digest (64 zeros) accepts the next decode: a new
// object (splat_count 0) or one whose reference was relinked.
bool place_gltf_splats(Document& doc,const Uuid& owner,const GltfSource& source,const std::vector<Uuid>& ids,
                       const Uuid& artboard,bool revised) {
  if(source.splats.empty())return true;
  const auto* reference=doc.raster.find_image(owner);if(!reference)return false;
  const std::string locator=reference->locator;
  for(const auto& splat:source.splats)for(std::size_t node=0;node<ids.size();++node) {
    if(source.nodes[node].mesh!=splat.mesh)continue;
    const auto* children=doc.children_of(ids[node]);if(!children)return false;
    const auto found=std::ranges::find_if(*children,[&](const Uuid& child) {
      const auto* existing=doc.raster.find_image(child);
      return existing && existing->splat && existing->splat->gltf_mesh==std::int64_t(splat.mesh) &&
          existing->splat->gltf_primitive==std::int64_t(splat.primitive);
    });
    if(found!=children->end()) {
      // A relinked or updated reference takes its splat objects along; they accept the
      // new file's data.
      auto existing=*doc.raster.find_image(*found);
      if(existing.locator==locator && !revised)continue;
      existing.locator=locator;existing.digest=std::string(64,'0');existing.splat_source.reset();
      if(!doc.raster.replace_image(existing.id,std::move(existing)))return false;
      continue;
    }
    ImageIntent value;value.locator=locator;value.asset=make_uuid_v7();value.digest=std::string(64,'0');
    value.width=1920;value.height=1080;value.transform.spatial.enabled=true;
    value.interpretation="Gaussian Splat: display-referred capture colour";
    auto& settings=value.splat.emplace();
    settings.gltf_mesh=std::int64_t(splat.mesh);settings.gltf_primitive=std::int64_t(splat.primitive);
    const auto index=children->size();
    const auto id=doc.raster.create_image({artboard,ids[node],index},std::move(value));
    if(id.empty())return false;
    const auto& mesh=source.meshes.at(splat.mesh).name;
    if(!doc.rename_node(id,mesh.empty()?"Gaussian Splat":mesh))return false;
  }
  return true;
}
}
std::string gltf_layout_identity(const GltfSource& source) {
  std::ostringstream out; out.imbue(std::locale::classic()); out << std::hexfloat;
  out << source.nodes.size() << ';';
  for(const auto& n:source.nodes)out << node_identity(n);
  out << source.meshes.size() << ';';
  for(const auto& m:source.meshes) { out << std::quoted(m.name) << m.primitives.size() << ';';
    for(const auto& p:m.primitives) { out << p.vertices.size() << ';' << p.morphs.size() << ';';
      out << ';' << geometry_identity(p); }
  }
  for(const auto& s:source.skins) {for(auto j:s.joints)out << j << ',';
    out << ';';for(const auto& m:s.inverse_bind)for(auto c:m)out << c << ';';}
  for(const auto& s:source.scenes) {out << std::quoted(s.name);for(auto r:s.roots)out << r << ',';out << ';';}
  for(const auto& c:source.clips)out << std::quoted(c.name);
  for(const auto& c:source.cameras)out << std::quoted(c.name);
  // Splat primitives bind objects by index; their contents (and count) may change freely.
  for(const auto& splat:source.splats)out << "splat:" << splat.mesh << ',' << splat.primitive << ';';
  const auto text=out.str();
  return color::icc::sha256_hex({reinterpret_cast<const std::uint8_t*>(text.data()),text.size()});
}
bool reconcile_gltf_hierarchy(Document& doc,const Uuid& owner,std::string& error) {
  const auto* image=doc.raster.find_image(owner);
  if(!image || !image->gltf)return true;
  if(!image->gltf_source) {error="GLTF hierarchy needs the accepted source; Update or Relink first";return false;}
  const auto source=image->gltf_source; const auto revision=image->digest;
  const auto layout=gltf_layout_identity(*source); const auto* board=doc.owning_artboard(owner);
  if(!board)return false;
  const auto artboard=board->id;
  std::vector<Uuid> ids(source->nodes.size());
  std::unordered_set<std::string> node_identities;bool ambiguous=false;
  for(const auto& n:source->nodes)ambiguous|=!node_identities.insert(node_identity(n)).second;
  bool revised=false;
  for(const auto& g:doc.groups()) if(g.gltf_proxy && g.gltf_proxy->reference==owner) {
    const auto& p=*g.gltf_proxy;
    revised|=p.revision!=revision;
    if(p.layout!=layout || p.node>=ids.size() || (p.revision!=revision && ambiguous)) {
      error="GLTF source hierarchy changed: cannot safely preserve object bindings. Import as a new reference; the existing reference is unchanged";return false;
    }
    if(!ids[p.node].empty()) {error="Duplicate GLTF source binding";return false;}
    ids[p.node]=g.id;
  }
  const auto create=[&](auto&& self,std::size_t i)->bool {
    if(!ids[i].empty())return true;
    const auto& n=source->nodes[i]; Uuid parent=owner;
    if(n.parent) {if(!self(self,*n.parent))return false;parent=ids[*n.parent];}
    TransformIntent transform;transform.spatial.enabled=true;
    const auto* children=doc.children_of(parent);if(!children)return false;
    ids[i]=doc.create_group({artboard,parent,children->size()},transform,n.name.empty()?"GLTF Node "+std::to_string(i+1):n.name);
    return !ids[i].empty();
  };
  for(std::size_t i=0;i<ids.size();++i)if(!create(create,i)) {error="Cannot create GLTF source hierarchy";return false;}
  // Publish all bindings together, after allocation; creation can relocate storage.
  for(std::size_t i=0;i<ids.size();++i)
    doc.mutable_find<GroupIntent>(ids[i])->gltf_proxy=GltfProxy{owner,revision,layout,i};
  doc.surface_materials.import_assignments(owner,ids);
  if(!place_gltf_splats(doc,owner,*source,ids,artboard,revised)) {error="Cannot create glTF Gaussian Splat objects";return false;}
  if(!valid_gltf_hierarchy(doc)) {error="Invalid GLTF source hierarchy";return false;}
  return true;
}
bool valid_gltf_hierarchy(const Document& doc) noexcept {
  std::unordered_set<std::string> bindings;
  for(const auto& g:doc.groups())if(g.gltf_proxy) {
    const auto& p=*g.gltf_proxy;const auto* root=doc.raster.find_image(p.reference);
    TransformIntent identity;identity.spatial.enabled=true;
    if(!root || !root->gltf || p.revision.size()!=64 || p.layout.size()!=64 || p.node>=10000 ||
       g.transform!=identity || g.alembic || g.alembic_proxy || g.camera || g.layout || g.bone ||
       !bindings.insert(p.reference.text()+":"+std::to_string(p.node)).second)return false;
    if(!g.parent)return false;
    if(*g.parent!=p.reference) {
      const auto* parent=doc.find_group(*g.parent);
      if(!parent || !parent->gltf_proxy || parent->gltf_proxy->reference!=p.reference)return false;
    }
    if(root->gltf_source && root->digest==p.revision) {
      if(p.node>=root->gltf_source->nodes.size())return false;
      const auto expected=root->gltf_source->nodes[p.node].parent;
      if(expected) {const auto* parent=doc.find_group(*g.parent);
        if(!parent || !parent->gltf_proxy || parent->gltf_proxy->node!=*expected)return false;
      } else if(*g.parent!=p.reference)return false;
    }
  }
  return true;
}
bool gltf_proxy_property(const Document& doc,const Uuid& owner,std::string_view property) noexcept {
  const auto* group=doc.find_group(owner);
  return !group || !group->gltf_proxy || property==kNodeEnabled || property==kNodeVisibility || property=="name" || property.starts_with("surface_material_tag.");
}
std::vector<bool> gltf_node_visibility(const Document& doc,const ImageIntent& image) {
  std::vector<bool> visible(image.gltf_source?image.gltf_source->nodes.size():0,true);
  for(const auto& g:doc.groups())if(g.gltf_proxy && g.gltf_proxy->reference==image.id) {
    const auto& p=*g.gltf_proxy;
    if(p.revision!=image.digest || p.node>=visible.size())throw std::runtime_error("GLTF hierarchy binding revision is unavailable; Update or Relink");
    bool enabled=doc.effective_visibility(g.id);
    for(auto id=std::optional{g.id};id && *id!=image.id;id=doc.parent_of(*id))
      enabled=enabled && doc.enabled_of(*id).value_or(false);
    visible[p.node]=enabled;
  }
  return visible;
}
}
