// Disjoint tiles carry conservative curve lists. Union coverage is computed once
// per pixel before painting, so translucent overlaps do not require draw batches.
struct TemporalCurveVertex {SkPoint position;std::array<float,2> range;};
sk_sp<SkMeshSpecification> temporal_curve_specification() {
  static const auto result=[] {
    using A=SkMeshSpecification::Attribute;using V=SkMeshSpecification::Varying;
    const A attributes[]={{A::Type::kFloat2,offsetof(TemporalCurveVertex,position),SkString("xy")},
                          {A::Type::kFloat2,offsetof(TemporalCurveVertex,range),SkString("range")}};
    const V varyings[]={{V::Type::kFloat2,SkString("range")}};
    const auto fragment=std::string(temporal_time_source())+temporal_pose_source()+temporal_curve_source()+R"(
      float2 main(const in Varyings v,out half4 color) {
        color=half4(temporalCoverage(v.position,floor(v.range+0.5)));return v.position;
      })";
    auto compiled=SkMeshSpecification::Make(attributes,sizeof(TemporalCurveVertex),varyings,
        SkString(R"(Varyings main(const in Attributes a) {
          Varyings v;v.position=a.xy;v.range=a.range;return v;
        })"),SkString(fragment.c_str()),SkColorSpace::MakeSRGB(),kPremul_SkAlphaType);
    if (!compiled.specification) std::fprintf(stderr,"Temporal curve shader: %s\n",compiled.error.c_str());
    return compiled.specification;
  }();
  return result;
}

struct TemporalCurveTiles {
  std::vector<TemporalCurveVertex> vertices;
  sk_sp<SkShader> list;
  float width{};
};
TemporalCurveTiles temporal_curve_tiles(const core::EvaluatedTemporalGeometry& geometry,
    core::Rect bounds,double scale,int width,int height,bool fill) {
  TemporalCurveTiles result;std::vector<float> indices;
  const int axis=std::min(64,int(std::sqrt(1048576./double(geometry.segment_bounds.size()))));
  const int tile=std::max(32,(std::max(width,height)+axis-1)/axis);
  for (int y=0;y<height;y+=tile) for (int x=0;x<width;x+=tile) {
    const float left=float(x),top=float(y),right=float(std::min(x+tile,width)),bottom=float(std::min(y+tile,height));
    const auto first=indices.size();
    for (std::size_t i=0;i<geometry.segment_bounds.size();++i) {
      const auto& b=geometry.segment_bounds[i];
      if ((b.y+b.height-bounds.y)*scale+2<top || (b.y-bounds.y)*scale-2>bottom ||
          (b.x+b.width-bounds.x)*scale+2<left || (!fill && (b.x-bounds.x)*scale-2>right)) continue;
      // Fill lists also contain the rightward ray, not only nearby boundaries.
      if (indices.size()>=1048576) return {};
      indices.push_back(float(i)/2048);
    }
    if (indices.size()==first) continue;
    const std::array range{float(first),float(indices.size()-first)};
    for (const auto p:std::array<SkPoint,6>{{{left,top},{right,top},{right,bottom},{left,top},{right,bottom},{left,bottom}}})
      result.vertices.push_back({p,range});
  }
  if (indices.empty()) return result;
  const auto w=std::min<std::size_t>(4096,indices.size()),h=(indices.size()+w-1)/w;
  indices.resize(w*h);result.width=float(w);result.list=temporal_data_shader(indices,int(w),int(h));
  return result;
}

bool draw_temporal_curve(SkSurface& destination,const core::EvaluatedEffect& effect,
    core::Rect bounds,double scale,core::EvaluationQuality quality,SceneDrawMetrics& metrics) {
  const auto& geometry=*effect.temporal_geometry;
  const auto count=geometry.segment_bounds.size(),frames=geometry.frames.size();
  if (!geometry.input || !count || !frames || frames!=effect.temporal_motion.size() || frames*count*4>131072) return false;
  const auto specification=temporal_curve_specification();if (!specification) return false;
  const auto offset=temporal_parameter(effect,"temporal_shift.offset",effect.temporal_shift.offset,bounds,scale);
  const auto poses=temporal_pose_data(effect);if (!offset.grid || !poses.grid) return false;
  core::Point minimum=geometry.frames.front()->front().front(),maximum=minimum;
  for (const auto& frame:geometry.frames) {
    if (!frame || frame->size()!=count) return false;
    for (const auto& curve:*frame) for (const auto p:curve) {
      minimum.x=std::min(minimum.x,p.x);minimum.y=std::min(minimum.y,p.y);
      maximum.x=std::max(maximum.x,p.x);maximum.y=std::max(maximum.y,p.y);
    }
  }
  const core::Point extent{maximum.x-minimum.x,maximum.y-minimum.y};
  const auto values=frames*count*8;
  const auto width=std::min<std::size_t>(4096,values),height=(values+width-1)/width;
  std::vector<float> data(width*height);std::size_t at{};
  for (const auto& frame:geometry.frames) for (const auto& curve:*frame) for (const auto p:curve) {
    data[at++]=extent.x>0?float((p.x-minimum.x)/extent.x):0;
    data[at++]=extent.y>0?float((p.y-minimum.y)/extent.y):0;
  }
  const auto curves=temporal_data_shader(data,int(width),int(height));if (!curves) return false;
  std::array<std::optional<TemporalCurveTiles>,2> tiles;
  struct Draw {SkMesh mesh;core::BlendMode blend;};std::vector<Draw> draws;
  auto material_item=*geometry.input;material_item.path.reset();
  const auto prepare=[&](const core::EvaluatedAppearanceEntry& entry) {
    const bool fill=entry.kind==core::AppearanceEntryKind::fill;
    auto& bin=tiles[fill?1:0];
    if (!bin) bin=temporal_curve_tiles(geometry,bounds,scale,destination.width(),destination.height(),fill);
    if (!bin->list) return false;
    int space=0;
    if (fill && entry.material.type!=core::FillMaterialType::solid) {
      if (entry.material.type==core::FillMaterialType::noise)
        space=entry.material.noise.mapping==core::ScalarNoiseMapping::canvas?2:
            entry.material.noise.mapping==core::ScalarNoiseMapping::object_bounds?1:0;
      else space=entry.material.mapping_space==core::MappingSpace::world?2:1;
    }
    // Non-procedural material tiles also cover the full sampled paint domain.
    // No geometry-dependent material is admitted to this reusable program.
    material_item.local_bounds=space==2?bounds:space==1?entry.mapping_bounds:
        core::Rect{minimum.x,minimum.y,extent.x,extent.y};
    SkPaint material;
    {
      SkAutoCanvasRestore restore(destination.getCanvas(),true);
      destination.getCanvas()->scale(float(scale),float(scale));
      apply_material_paint(entry,material_item,*destination.getCanvas(),material,quality,metrics);
    }
    auto shader=material.refShader();if (!shader) return false;
    auto uniforms=SkData::MakeZeroInitialized(specification->uniformSize());if (!uniforms) return false;
    const auto set=[&](const char* name,const auto& value) {
      const auto* uniform=specification->findUniform(name);
      if (!uniform || uniform->offset+sizeof(value)>uniforms->size()) throw std::runtime_error("Temporal curve uniform mismatch");
      std::memcpy(static_cast<std::byte*>(uniforms->writable_data())+uniform->offset,&value,sizeof(value));
    };
    temporal_time_uniforms(set,effect,offset,effect.temporal_motion.front().frame,effect.temporal_motion.back().frame);
    temporal_pose_uniforms(set,effect,poses,bounds,scale);
    set("curveCount",float(count));set("dataWidth",float(width));set("radius",fill?-1.F:float(entry.stroke_width*.5));
    set("curveMinimum",std::array{float(minimum.x),float(minimum.y)});
    set("curveExtent",std::array{float(extent.x),float(extent.y)});
    set("minimumBounds",poses.minimum_bounds);set("extentBounds",poses.extent_bounds);
    set("listWidth",bin->width);set("evenOdd",geometry.input->path->fill_rule==core::FillRule::even_odd?1:0);
    set("paintSpace",space);set("opacity",float(entry.opacity));
    const auto& b=entry.mapping_bounds;set("paintBounds",std::array{float(b.x),float(b.y),float(b.width),float(b.height)});
    std::array<SkMesh::ChildPtr,5> children;
    children[specification->findChild("offsetGrid")->index]=offset.grid;
    children[specification->findChild("motionData")->index]=poses.grid;
    children[specification->findChild("curveData")->index]=curves;
    children[specification->findChild("curveList")->index]=bin->list;
    children[specification->findChild("materialPaint")->index]=std::move(shader);
    const auto buffer=SkMeshes::MakeVertexBuffer(bin->vertices.data(),bin->vertices.size()*sizeof(TemporalCurveVertex));
    auto mesh=SkMesh::Make(specification,SkMesh::Mode::kTriangles,buffer,bin->vertices.size(),0,uniforms,children,
        SkRect::MakeWH(float(destination.width()),float(destination.height())));
    if (!mesh.mesh.isValid()) return false;
    draws.push_back({std::move(mesh.mesh),entry.blend_mode});return true;
  };
  for (const auto& entry:geometry.input->appearance_program) if (!entry.tag && !prepare(entry)) return false;
  for (const auto& style:geometry.input->style_program) for (const auto& entry:style.entries) if (!prepare(entry)) return false;
  for (const auto& draw:draws) {
    SkPaint paint;apply_blend_mode(paint,draw.blend);
    destination.getCanvas()->drawMesh(draw.mesh,SkBlender::Mode(SkBlendMode::kDst),paint);++metrics.draw_calls;
  }
  return true;
}
