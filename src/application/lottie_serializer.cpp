#include "lottie_internal.hpp"
#include "vecto/geometry/brush.hpp"
#include <charconv>
#include <functional>
#include <map>
#include <numbers>
#include <stdexcept>

namespace vecto::application::lottie_detail {
namespace {
std::string join(const std::vector<std::string>& values,bool reverse=false) {
  std::string text;
  for(std::size_t i=0;i<values.size();++i) {
    const auto& value=values[reverse?values.size()-i-1:i];if(value.empty())continue;
    if(!text.empty())text+=',';text+=value;
    if(text.size()>max_json_bytes)throw std::runtime_error("Lottie exceeds the 64 MiB candidate budget");
  }
  return text;
}
struct Writer {
  Planner& plan;
  const EvaluatedScene& scene;
  std::vector<std::string> assets{};
  std::size_t scope_cursor{}, next_layer{}, stored_keys{};
  std::optional<std::size_t> blur_item{}; // Scene index of the ordinary item being emitted.
  std::string duration() const {
    return number(plan.result.output_frames());
  }
  // Unshared occurrence paint color (linear-light opacity over the artboard).
  const MotionProperty* instance_color{};
  // A time-bounded topology span being emitted: its [begin, end) source frames
  // become the layer's in/out points and its shape replaces the item geometry.
  std::optional<std::pair<double,double>> window{};
  const TopologySpan* span{};
  bool sampled_frame{};
  std::string header(int type,const std::string& name,const Uuid& source,std::size_t index) const {
    const auto end=double(plan.result.source_end)+1;
    return "{\"ddd\":0,\"ty\":"+std::to_string(type)+",\"ind\":"+std::to_string(index)+
        ",\"nm\":"+quote(name)+",\"ln\":"+quote("vecto-"+source.text())+
        ",\"ip\":"+(window?number(plan.result.output_frame(window->first)):"0")+
        ",\"op\":"+(window && window->second<end?number(plan.result.output_frame(window->second)):duration())+
        ",\"st\":0,\"sr\":1,\"bm\":0,";
  }
  std::string layer_header(int type,const LottieRow& row) {
    if(++next_layer>10000)throw std::runtime_error("Lottie exceeds the 10,000 layer candidate budget");
    return header(type,row.name,row.source,next_layer);
  }
  std::size_t null_layer(const Uuid& owner,const MotionTransform& tr,std::optional<std::size_t> parent,
      std::vector<std::string>& layers) {
    check(plan.stop);
    stored_keys+=tr.stored_keys;
    if(stored_keys>65536)throw std::runtime_error("Lottie exceeds the 65,536 stored-key budget");
    auto& row=plan.result.rows[plan.row(owner)];
    if(row.status==LottieStatus::not_in_output) {
      row.status=LottieStatus::native;row.reason="Parent transform retained for animated vector children.";
    }
    auto text=layer_header(3,row)+"\"ks\":"+tr.json;
    if(parent)text+=",\"parent\":"+std::to_string(*parent);
    text+='}';row.bytes.transforms+=tr.json.size();row.stored_keys+=tr.stored_keys;
    row.bytes.metadata+=text.size()-tr.json.size();layers.push_back(std::move(text));return next_layer;
  }
  std::size_t chain(const Uuid& owner,std::vector<std::string>& layers,
      std::unordered_map<std::string,std::size_t>& parents,std::size_t depth=0) {
    if(depth>128)throw std::runtime_error("Lottie animated hierarchy exceeds 128 ancestors");
    if(const auto it=parents.find(owner.text());it!=parents.end())return it->second;
    std::size_t parent{};
    if(owner==plan.result.artboard) {
      parent=null_layer(owner,{transform({-plan.result.origin.x*plan.result.scale,-plan.result.origin.y*plan.result.scale},
          {plan.result.scale,plan.result.scale})},{},layers);
    } else {
      parent=chain(plan.document.parent_of(owner).value_or(plan.result.artboard),layers,parents,depth+1);
      if(const auto it=plan.motion.find(owner.text());it!=plan.motion.end()) {
        for(const auto& tr:it->second)parent=null_layer(owner,tr,parent,layers);
      } else if(const auto* source=plan.document.transform_of(owner)) {
        const auto [outer,inner]=matrix_transforms(affine_from(*source));
        parent=null_layer(owner,{outer},parent,layers);parent=null_layer(owner,{inner},parent,layers);
      }
    }
    parents.emplace(owner.text(),parent);return parent;
  }
  void charge(const ShapeData& geometry,std::size_t index) {
    auto& row=plan.result.rows[index];row.bytes.geometry+=geometry.json.size();row.paths+=geometry.paths;
    row.stored_keys+=geometry.keys;stored_keys+=geometry.keys;
    row.vertices+=geometry.vertices;row.vertex_keys+=geometry.vertex_keys;
    row.unreduced_shape_keys+=geometry.unreduced_keys;row.unreduced_geometry_bytes+=geometry.unreduced_bytes;
    if(stored_keys>65536)throw std::runtime_error("Lottie exceeds the 65,536 stored-key budget");
    if(geometry.keys && !window) {
      const auto reason=" "+std::to_string(geometry.vertices)+" corresponding vertices; "+std::to_string(geometry.vertex_keys)+
          " vertex × retained-key pairs, "+std::to_string(geometry.keys)+" shape keys / "+std::to_string(geometry.json.size())+
          " geometry bytes (coherent unreduced probes: "+std::to_string(geometry.unreduced_keys)+" keys / "+
          std::to_string(geometry.unreduced_bytes)+" bytes at the same spatial tolerance).";
      if(row.reason.find(reason)==std::string::npos)row.reason+=reason;
    }
  }
  // style_only returns just the paint item of an entry whose geometry the
  // caller emits once and shares (animated shapes without per-entry mapping).
  std::string group(const CanonicalPath& path,const EvaluatedAppearanceEntry& entry,std::size_t index,bool style_only=false) {
    if(brush_outline(entry) && !style_only) {
      // LOTTIE-007: each opaque Final brush mark is drawn by the renderer as one
      // antialiased path in its own color; it becomes one filled group in paint order.
      std::vector<std::string> marks;std::size_t vertices{};
      for(const auto& mark:entry.brush_coverage->marks) {
        check(plan.stop);
        if((mark.color?mark.color->alpha:entry.color.alpha)*mark.opacity<=0)continue;
        const auto outline=brush_mark_outline(mark,plan.stop);
        if(outline.elements.empty())continue;
        for(const auto& element:outline.elements)vertices+=element.verb!=PathVerb::close;
        auto fill=entry;fill.kind=AppearanceEntryKind::fill;fill.color=mark.color.value_or(entry.color);
        fill.color.alpha=1;fill.opacity=1;fill.brush_family=BrushFamily::none;fill.brush_coverage.reset();
        marks.push_back(group(outline,fill,index));
      }
      ++plan.result.outlined_strokes;plan.result.outline_vertices+=vertices;
      auto& row=plan.result.rows[index];
      if(row.status!=LottieStatus::blocked)row.status=LottieStatus::vector_conversion;
      const std::string reason="Brush stroke exported as filled outlines of its opaque evaluated Final marks ("+std::to_string(marks.size())+
          " marks, "+std::to_string(vertices)+" vertices: the renderer's own mark polygons); the source brush intent is retained.";
      if(row.reason.find(reason)==std::string::npos)row.reason+=(row.reason.empty()?"":" ")+reason;
      if(marks.empty())return {};
      const auto tr=transform({},{1,1},0,1,true);row.bytes.transforms+=tr.size();
      return "{\"ty\":\"gr\",\"it\":["+join(marks,true)+','+tr+"]}";
    }
    if(outlined_stroke(entry) && !style_only) {
      // LOTTIE-007: the evaluated variable-width coverage becomes a filled
      // nonzero outline at the output scale; source stroke intent is retained.
      const auto outline=stroke_outline(entry,plan.result.scale,plan.stop);
      auto fill=entry;fill.kind=AppearanceEntryKind::fill;
      std::size_t vertices{};for(const auto& element:outline.elements)vertices+=element.verb!=PathVerb::close;
      ++plan.result.outlined_strokes;plan.result.outline_vertices+=vertices;
      auto& row=plan.result.rows[index];
      if(row.status!=LottieStatus::blocked)row.status=LottieStatus::vector_conversion;
      const std::string reason="Variable-width stroke exported as its evaluated filled outline ("+std::to_string(vertices)+
          " vertices, <= 0.1 output px offset error); the source stroke and width profile are retained.";
      if(row.reason.find(reason)==std::string::npos)row.reason+=(row.reason.empty()?"":" ")+reason;
      return group(outline,fill,index);
    }
    std::optional<GradientPaint> gradient;std::optional<CanonicalPath> mapped;
    auto tr=transform({},{1,1},0,1,true);std::string outer;
    if(gradient_material(entry)) {
      const auto owner=plan.result.rows[index].source;
      // Painted geometry bounds bound the Repeat/Reflect period extent.
      Rect painted=span?span->shape.bounds:path.bounds;
      if(const auto shape=plan.animated_shapes.find(&path);!span && shape!=plan.animated_shapes.end())painted=united(painted,shape->second.bounds);
      try {gradient=gradient_paint(plan,owner,entry,scene.artboard_color,painted);}
      catch(const std::exception& error) {
        plan.block(owner,error.what());if(entry.tag)plan.block(*entry.tag,error.what());throw;
      }
      if(gradient->coordinates) {
        const auto q=*gradient->coordinates;mapped=path;
        for(auto& element:mapped->elements) {
          check(plan.stop);
          for(auto& p:element.points)p={q.a*p.x+q.c*p.y+q.tx,q.b*p.x+q.d*p.y+q.ty};
        }
        const auto back=inverse(q);if(!back)throw std::runtime_error("Singular radial mapping.");
        auto transforms=matrix_transforms(*back,true);outer=std::move(transforms.first);tr=std::move(transforms.second);
        outer.insert(1,"\"ty\":\"tr\",");
      }
    }
    const auto animated_shape=plan.animated_shapes.find(&path);
    const auto geometry=span?span->shape:
        animated_shape==plan.animated_shapes.end()?shapes(mapped?*mapped:path,plan.stop):animated_shape->second;
    if(geometry.json.empty())return {};
    const auto color=plan.paint_colors.find(paint_key(plan.result.rows[index].source,entry));
    const auto* animated=sampled_frame?nullptr:instance_color?instance_color:color==plan.paint_colors.end()?nullptr:&color->second;
    const auto width=plan.paint_widths.find(paint_key(plan.result.rows[index].source,entry));
    const auto* animated_width=sampled_frame || width==plan.paint_widths.end()?nullptr:&width->second;
    const auto alpha=plan.paint_opacities.find(paint_key(plan.result.rows[index].source,entry));
    const auto* animated_alpha=sampled_frame || alpha==plan.paint_opacities.end()?nullptr:&alpha->second;
    const auto style=paint(entry,plan.result,span?span->rule:path.fill_rule,animated,animated_width,gradient?&*gradient:nullptr,animated_alpha);
    const auto trim=plan.trims.find(plan.result.rows[index].source.text());
    auto& row=plan.result.rows[index];
    if(!style_only)charge(geometry,index);
    for(const auto* property:{animated,animated_width,animated_alpha})if(property) {
      stored_keys+=property->keys;row.stored_keys+=property->keys;
      if(stored_keys>65536)throw std::runtime_error("Lottie exceeds the 65,536 stored-key budget");
    }
    row.bytes.styles+=style.size();
    if(style_only)return style;
    row.bytes.transforms+=tr.size()+outer.size();
    if(gradient) {
      stored_keys+=gradient->keys;row.stored_keys+=gradient->keys;
      if(stored_keys>65536)throw std::runtime_error("Lottie exceeds the 65,536 stored-key budget");
      row.gradient_stops+=gradient->stops;row.status=LottieStatus::vector_conversion;
      row.bytes.transforms+=gradient->warp.size()+gradient->compensation.size()+gradient->warp_inner.size()+gradient->compensation_outer.size();
      auto reason=std::string(entry.kind==AppearanceEntryKind::stroke?"Stroke: ":"")+
          (gradient->periods>1?std::to_string(gradient->periods)+" Repeat/Reflect periods expanded over the painted extent; ":"")+
          (window?"Timed gradient window at a stop-order, hue-route, spread or mapping-space event; ":"")+
          std::string(gradient->keys?"Animated padded gradient with stable whole-range correspondence and ":"Padded gradient with ")+std::to_string(gradient->stops)+
          " fitted sRGB stops on the player percentage grid; canonical OKLCH/alpha sampling, SDR clipping; OKLab error <= "+number(plan.tolerances.color_oklab)+
          " and RGB error <= "+number(plan.tolerances.color_channel*255)+"/255 at probes.";
      if(gradient->animated_mapping) {
        reason+=entry.material.type==FillMaterialType::radial_gradient?" Animated radial mapping":" Animated linear mapping";
        if(gradient->coordinates)reason+=" in a fixed affine basis";
        if(gradient->world_motion)reason+=" following the moving owner's World mapping";
        reason+=gradient->oriented_mapping?" with rotating fixed-aspect axes and compensating native shape transforms;":
            gradient->warp.empty()?" sampled to native endpoints;":" with independent axis scales and compensating native shape transforms;";
        reason+=" gradient-coordinate error <= "+number(plan.tolerances.mapping_coordinate)+" and output displacement <= "+number(plan.tolerances.mapping_pixels)+" px at probes.";
      }
      if(row.reason.find(reason)==std::string::npos)row.reason+=(row.reason.empty()?"":" ")+reason;
      if(entry.tag) {
        auto& tag=plan.result.rows[plan.row(*entry.tag)];tag.status=LottieStatus::vector_conversion;tag.reason=reason;
      }
    }
    std::string operation;
    if(!sampled_frame && trim!=plan.trims.end()) {
      operation=','+trim->second.json;row.bytes.geometry+=trim->second.json.size();
      row.stored_keys+=trim->second.keys;stored_keys+=trim->second.keys;
      if(stored_keys>65536)throw std::runtime_error("Lottie exceeds the 65,536 stored-key budget");
    }
    const bool warped=gradient && !gradient->warp.empty();
    auto geometry_group=warped?"{\"ty\":\"gr\",\"it\":["+geometry.json+','+gradient->compensation+"]}":geometry.json;
    const bool inner=warped && !gradient->warp_inner.empty();
    if(inner)geometry_group="{\"ty\":\"gr\",\"it\":["+geometry_group+','+gradient->compensation_outer+"]}";
    auto group="{\"ty\":\"gr\",\"it\":["+geometry_group+","+style+operation+","+(warped?(inner?gradient->warp_inner:gradient->warp):tr)+"]}";
    if(inner)group="{\"ty\":\"gr\",\"it\":["+group+','+gradient->warp+"]}";
    if(warped)group="{\"ty\":\"gr\",\"it\":["+group+','+tr+"]}";
    return outer.empty()?group:"{\"ty\":\"gr\",\"it\":["+group+','+outer+"]}";
  }
  std::string item(const DrawItem& item,std::optional<std::size_t> explicit_row={},
      std::optional<std::size_t> parent={}) {
    check(plan.stop);
    const auto index=explicit_row.value_or(plan.row(item.owner));
    if(!item.paint_visible || !item.path || plan.result.rows[index].status==LottieStatus::blocked)return {};
    if(const auto frames=plan.frame_paths.find(item.owner.text());frames!=plan.frame_paths.end() && !sampled_frame) {
      std::string text;sampled_frame=true;
      try {
        for(const auto& frame:frames->second.frames) {
          window=std::pair{frame.begin,frame.end};
          // Lottie layers are top-first; preserve each Final frame's paint order.
          for(auto it=frame.items.rbegin();it!=frame.items.rend();++it) {
            const auto layer=this->item(*it,index);
            if(!layer.empty())text+=(text.empty()?"":",")+layer;
          }
        }
      } catch(...) {window.reset();sampled_frame=false;throw;}
      window.reset();sampled_frame=false;return text;
    }
    if(const auto spans=plan.topology_spans.find(item.path.get());spans!=plan.topology_spans.end() && !window) {
      // One layer per constant-topology span; spans never overlap in time.
      std::string text;
      try {
        for(const auto& value:spans->second) {
          window=std::pair{value.begin,value.end};span=&value;
          auto layer=this->item(item,explicit_row,parent);
          if(!layer.empty())text+=(text.empty()?"":",")+layer;
        }
      } catch(...) {window.reset();span=nullptr;throw;}
      window.reset();span=nullptr;return text;
    }
    if(!window && item.appearance_resolved) {
      // LOTTIE-003: one layer per window of constant gradient stop order, hue route,
      // spread and mapping space. Source discontinuities stay layer switches.
      std::vector<std::pair<double,double>> events;
      for(const auto& entry:item.appearance_program)
        if(const auto found=plan.gradient_events.find(paint_key(plan.result.rows[index].source,entry));found!=plan.gradient_events.end())
          events.insert(events.end(),found->second.begin(),found->second.end());
      if(!events.empty()) {
        std::ranges::sort(events);
        std::vector<std::pair<double,double>> merged;
        for(const auto& event:events) {
          if(!merged.empty() && event.first<=merged.back().second)merged.back().second=std::max(merged.back().second,event.second);
          else merged.push_back(event);
        }
        const double start=plan.result.source_start,end=double(plan.result.source_end)+1;
        std::string text;
        try {
          for(std::size_t s=0;s<=merged.size();++s) {
            const double first=s?merged[s-1].second:start,last=s<merged.size()?merged[s].first:end;
            window=std::pair{first,s<merged.size()?merged[s].second:end};plan.gradient_window=std::pair{first,last};
            auto layer=this->item(item,explicit_row,parent);
            if(!layer.empty())text+=(text.empty()?"":",")+layer;
          }
        } catch(...) {window.reset();plan.gradient_window.reset();throw;}
        window.reset();plan.gradient_window.reset();
        auto& row=plan.result.rows[index];
        const auto note=std::to_string(merged.size()+1)+" time-bounded gradient layers at located events (bracket <= 2^-14 frame); source discontinuities switch layers instead of interpolating.";
        if(row.reason.find(note)==std::string::npos)row.reason+=(row.reason.empty()?"":" ")+note;
        return text;
      }
    }
    const auto previous=plan.result.rows[index].bytes.total();
    std::vector<std::string> groups;
    const auto found=plan.animated_shapes.find(item.path.get());
    const ShapeData* animated=span?&span->shape:found==plan.animated_shapes.end()?nullptr:&found->second;
    if(animated && item.appearance_resolved && !item.text_paint_plan &&
        item.appearance_program.size()>1 && !plan.trims.contains(plan.result.rows[index].source.text()) &&
        std::ranges::none_of(item.appearance_program,[](const auto& entry){return gradient_material(entry);})) {
      // One animated shape carries every paint; top-first paint order matches
      // the separate per-entry groups without repeating the shape keys.
      std::vector<std::string> styles;
      for(const auto& entry:item.appearance_program)styles.push_back(group(*item.path,entry,index,true));
      charge(*animated,index);
      const auto tr=transform({},{1,1},0,1,true);plan.result.rows[index].bytes.transforms+=tr.size();
      groups.push_back("{\"ty\":\"gr\",\"it\":["+animated->json+','+join(styles,true)+','+tr+"]}");
    } else if(item.appearance_resolved) {
      for(const auto& entry:item.appearance_program) {
        // Colored Text runs split solid fills only; a gradient paints the whole outline.
        if(entry.kind==AppearanceEntryKind::fill && !entry.tag && entry.material.type==FillMaterialType::solid &&
            item.text_paint_plan && !item.text_paint_plan->batches.empty()) {
          for(const auto& batch:item.text_paint_plan->batches)if(batch.path) {
            auto colored=entry;colored.color=batch.color;groups.push_back(group(*batch.path,colored,index));
          }
        } else groups.push_back(group(*item.path,entry,index));
      }
    } else {
      EvaluatedAppearanceEntry entry;entry.color=item.color;
      if(item.role==DrawRole::stroke && item.stroke) {
        entry.kind=AppearanceEntryKind::stroke;entry.color=item.stroke->color;
        entry.stroke_width=item.stroke->width;entry.stroke_cap=item.stroke->cap;
      }
      groups.push_back(group(*item.path,entry,index));
    }
    auto matrix=item.world_matrix==AffineTransform{}?
        compose(affine_from(item.artboard_transform),affine_from(item.transform)):item.world_matrix;
    const double scale=plan.result.scale;
    matrix.a*=scale;matrix.b*=scale;matrix.c*=scale;matrix.d*=scale;matrix.tx*=scale;matrix.ty*=scale;
    matrix.tx-=plan.result.origin.x*scale;matrix.ty-=plan.result.origin.y*scale;
    if(parent)matrix={}; // Animated hierarchy owns all spatial mapping.
    const auto visibility=plan.visibility_opacities.find(item.owner.text());
    const auto* visible=sampled_frame || visibility==plan.visibility_opacities.end()?nullptr:&visibility->second;
    const auto [outer,inner]=matrix_transforms(matrix,true,visible?visible->json:std::string_view{});
    auto& row=plan.result.rows[index];row.bytes.transforms+=outer.size()+inner.size();
    if(visible) {
      row.stored_keys+=visible->keys;stored_keys+=visible->keys;
      if(stored_keys>65536)throw std::runtime_error("Lottie exceeds the 65,536 stored-key budget");
    }
    const auto layers=join(groups,true);
    // A qualified native Gaussian Blur applies in the layer's local (owner) units.
    std::string effects;
    if(const auto blur=blur_item?plan.native_blurs.find(*blur_item):plan.native_blurs.end();blur!=plan.native_blurs.end()) {
      effects="\"ef\":["+blur_effect_json(blur->second.blurriness)+"],";
      row.stored_keys+=blur->second.blurriness.keys;stored_keys+=blur->second.blurriness.keys;
      if(stored_keys>65536)throw std::runtime_error("Lottie exceeds the 65,536 stored-key budget");
    }
    std::string text=layer_header(4,row)+(parent?"\"parent\":"+std::to_string(*parent)+",":"")+effects+
        "\"ks\":"+outer+",\"shapes\":[{\"ty\":\"gr\",\"it\":["+
        layers+(layers.empty()?"":",")+inner+"]}]}";
    row.bytes.metadata+=text.size()-(row.bytes.total()-previous);
    return text;
  }
  std::vector<std::string> range(std::size_t begin,std::size_t end,std::size_t depth=0) {
    if(depth>128)throw std::runtime_error("Lottie isolation nesting exceeds 128 scopes");
    std::vector<std::string> layers;
    std::unordered_map<std::string,std::size_t> parents;
    for(auto i=begin;i<end;) {
      check(plan.stop);
      if(scope_cursor<scene.paint_scopes.size() && scene.paint_scopes[scope_cursor].begin==i) {
        const auto scope_index=scope_cursor;
        const auto& scope=scene.paint_scopes[scope_cursor++];
        if(scope.end<=i || scope.end>end)throw std::runtime_error("Non-laminar Lottie paint scope");
        if(const auto image=plan.image_scopes.find(scope_index);image!=plan.image_scopes.end()) {
          // One static raster replaces the scope, its nested scopes and items.
          while(scope_cursor<scene.paint_scopes.size() && scene.paint_scopes[scope_cursor].begin<scope.end)++scope_cursor;
          image_layer(plan.images[image->second],layers,parents);i=scope.end;continue;
        }
        auto children=range(i,scope.end,depth+1);i=scope.end;
        if(scope.opacity==1 && scope.blend_mode==BlendMode::pass_through && !scope.filter_layer) {
          for(auto& child:children)layers.push_back(std::move(child));continue;
        }
        const auto index=plan.row(scope.owner);
        auto& row=plan.result.rows[index];
        if(row.status!=LottieStatus::blocked && row.status!=LottieStatus::vector_conversion) {
          row.status=plan.sampled_motion.contains(scope.owner.text())?LottieStatus::vector_conversion:LottieStatus::native;
          if(!plan.motion.contains(scope.owner.text()) && !plan.native_scopes.contains(scope.owner.text()))
            row.reason="Isolated Lottie precomposition preserves group opacity and paint order.";
        }
        const auto contents=join(children,true), id="scope_"+std::to_string(assets.size());
        std::string asset="{\"id\":"+quote(id)+",\"layers\":["+contents+"]}";
        // Children were charged during emission; only the asset envelope belongs
        // to this scope. Commas belong to the shared top-level overhead ledger.
        std::size_t child_bytes{};for(const auto& child:children)child_bytes+=child.size();
        row.bytes.assets+=asset.size()-child_bytes;assets.push_back(std::move(asset));
        // Keyed object/group opacity (true alpha) and a qualified native blend mode.
        const auto keyed=plan.node_opacities.find(scope.owner.text());
        const auto* opacity=keyed==plan.node_opacities.end()?nullptr:&keyed->second;
        const auto tr=transform({},{1,1},0,scope.opacity,false,opacity?std::string_view(opacity->json):std::string_view{});
        if(opacity) {
          row.stored_keys+=opacity->keys;stored_keys+=opacity->keys;
          if(stored_keys>65536)throw std::runtime_error("Lottie exceeds the 65,536 stored-key budget");
        }
        const auto blend=plan.scope_blends.find(scope_index);
        auto text=layer_header(0,row)+(blend==plan.scope_blends.end()?std::string{}:"\"bm\":"+std::to_string(blend->second)+",")+
            "\"refId\":"+quote(id)+",\"w\":"+std::to_string(plan.result.width)+
            ",\"h\":"+std::to_string(plan.result.height)+",\"ks\":"+tr+'}';
        row.bytes.transforms+=tr.size();row.bytes.metadata+=text.size()-tr.size();layers.push_back(std::move(text));
      } else {
        if(scope_cursor<scene.paint_scopes.size() && scene.paint_scopes[scope_cursor].begin<i)
          throw std::runtime_error("Unordered Lottie paint scopes");
        const auto& draw=scene.items[i++];std::optional<std::size_t> parent;
        if(const auto image=plan.image_items.find(i-1);image!=plan.image_items.end()) {
          image_layer(plan.images[image->second],layers,parents);continue;
        }
        if(const auto* emitted=plan.instance_layers(draw)) {
          for(const auto t:*emitted)layers.push_back(instance(plan.instances[t]));
          continue;
        }
        if(!plan.frame_paths.contains(draw.owner.text()) && plan.moves(draw.owner))parent=chain(draw.owner,layers,parents);
        blur_item=i-1;layers.push_back(item(draw,{},parent));blur_item.reset();
      }
    }
    return layers;
  }
#include "lottie_instance_writer.inc"
#include "lottie_image_writer.inc"
  void run() {
    decide();
    auto layers=range(0,scene.items.size());
    describe_instances();
    if(scene.artboard_color.alpha) {
      auto path=std::make_shared<CanonicalPath>();
      const auto w=scene.artboard_width,h=scene.artboard_height;
      path->elements={{PathVerb::move,{{{0,0},{},{}}}},{PathVerb::line,{{{w,0},{},{}}}},
          {PathVerb::line,{{{w,h},{},{}}}},{PathVerb::line,{{{0,h},{},{}}}},{PathVerb::close,{}}};
      DrawItem background;background.owner=plan.result.artboard;background.path=path;background.color=scene.artboard_color;
      LottieRow row;row.id="background";row.parent=plan.result.artboard.text();row.source=plan.result.artboard;
      row.name="Artboard background";row.status=LottieStatus::native;row.reason="Solid artboard background.";
      const auto index=plan.result.rows.size();plan.result.rows.push_back(std::move(row));
      layers.insert(layers.begin(),item(background,index));
    }
    auto& result=plan.result;
    result.json="{\"v\":\"5.13.0\",\"fr\":"+number(result.fps)+",\"ip\":0,\"op\":"+duration()+
        ",\"w\":"+std::to_string(result.width)+",\"h\":"+std::to_string(result.height)+
        ",\"nm\":"+quote(result.name)+",\"ddd\":0,\"assets\":["+join(assets)+"],\"layers\":["+join(layers,true)+"]}";
    if(result.json.size()>max_json_bytes)throw std::runtime_error("Lottie exceeds the 64 MiB candidate budget");
    std::size_t attributed{};for(const auto& row:result.rows)attributed+=row.bytes.total();
    if(attributed>result.json.size())throw std::runtime_error("Lottie byte ledger exceeds serialized bytes");
    LottieRow overhead;overhead.id="overhead";overhead.name="Shared JSON overhead";overhead.status=LottieStatus::native;
    overhead.reason="Composition header and array separators, counted exactly once.";
    overhead.bytes.metadata=result.json.size()-attributed;result.rows.push_back(std::move(overhead));
  }
};
}
void serialize(Planner& plan,const EvaluatedScene& scene) {
  Writer{plan,scene}.run();
}
} // namespace vecto::application::lottie_detail
