// Included in skia_effect_draw.cpp outside its anonymous namespace so renderer
// checks exercise the production shader. Parameters reuse the spatial FX maps.
sk_sp<SkShader> kaleidoscope_shader(const core::EvaluatedEffect& effect,
    core::Rect bounds, core::Rect source_bounds, double scale,
    core::EvaluationQuality quality, const sk_sp<SkImage>& input) {
  static const auto runtime = effect_field_runtime(R"(
    uniform shader image;
    uniform shader axisAngle; uniform shader centerX; uniform shader centerY;
    uniform shader sourceX; uniform shader sourceY; uniform shader sourceRotation;
    uniform shader sourceZoom; uniform shader patternSize;
    uniform float2 origin; uniform float2 frame;
    uniform int pattern; uniform int mirroring; uniform int edge;
    uniform float axes; uniform int antialias;
    const float PI = 3.14159265359;
    float2 rotatePoint(float2 p, float a) {
      return float2(cos(a)*p.x-sin(a)*p.y, sin(a)*p.x+cos(a)*p.y);
    }
    float fold(float v, float width) {
      return mirroring == 0 ? width-abs(mod(v,2*width)-width) : mod(v,width);
    }
    float2 radial(float2 p, float count) {
      float r=length(p);
      float a=fold(r>0 ? atan(p.y,p.x) : 0, PI/count);
      return r*float2(cos(a),sin(a));
    }
    float2 tile(float2 p, float size) {
      return float2(fold(p.x+size*.5,size),fold(p.y+size*.5,size))-size*.5;
    }
    // Nearest cell in a flat-topped hexagonal lattice (cube-coordinate rounding).
    float2 hexCell(float2 p, float radius) {
      float2 uv=float2(2*p.x/3, -p.x/3+p.y/1.73205080757)/radius;
      float3 cube=float3(uv.x,uv.y,-uv.x-uv.y);
      float3 rounded=floor(cube+.5), error=abs(rounded-cube);
      if(error.x>error.y && error.x>error.z) rounded.x=-rounded.y-rounded.z;
      else if(error.y>error.z) rounded.y=-rounded.x-rounded.z;
      return p-radius*float2(1.5*rounded.x,1.73205080757*(rounded.y+rounded.x*.5));
    }
    float2 mapPattern(float2 p, float size) {
      if(pattern==1) return tile(p,size);
      if(pattern==2) return rotatePoint(tile(rotatePoint(p,-PI/4),size),PI/4);
      if(pattern==3) return radial(hexCell(p,size),3);
      if(pattern==4) return radial(hexCell(p,size*.5),6);
      if(pattern==5) {
        float2 cell=floor(p/size+.5);
        float2 q=p-cell*size;
        q=rotatePoint(q, (mod(cell.x,2)+2*mod(cell.y,2))*PI/2);
        if(mirroring==0) q.x=abs(q.x);
        return q;
      }
      float r=length(p), a=r>0 ? atan(p.y,p.x) : 0;
      if(pattern==6) a+=.65*sin(PI*r/size);
      if(pattern==8) a-=2*PI*r/size;
      a=fold(a,PI/axes);
      if(pattern==7) r/=.45+.55*abs(1-2*a/(PI/axes));
      if(pattern==9) r=fold(r,size);
      return r*float2(cos(a),sin(a));
    }
    half4 sampleAt(float2 p, float2 center, float angle, float rotation,
        float2 offset, float zoom, float size) {
      float2 q=mapPattern(rotatePoint(p-center,-angle),size);
      q=center+offset+rotatePoint(q,angle-rotation)/zoom-origin;
      if(edge==3 && (q.x<0 || q.y<0 || q.x>=frame.x || q.y>=frame.y)) return half4(0);
      if(edge==0) q=frame-abs(mod(q,2*frame)-frame);
      else if(edge==1) q=mod(q,frame);
      q=clamp(q,float2(.5),max(float2(.5),frame-.5));
      return image.eval(origin+q);
    }
    half4 main(float2 p) {
      // Sample fields in undistorted output coordinates, never at warped q.
      float2 center=origin+frame*.5+float2(centerX.eval(p).r,centerY.eval(p).r);
      float2 offset=float2(sourceX.eval(p).r,sourceY.eval(p).r);
      float angle=axisAngle.eval(p).r, rotation=sourceRotation.eval(p).r;
      float zoom=max(.001,sourceZoom.eval(p).r), size=max(.001,patternSize.eval(p).r);
      if(antialias==0) return sampleAt(p,center,angle,rotation,offset,zoom,size);
      return (sampleAt(p+float2(-.25,-.25),center,angle,rotation,offset,zoom,size)+
              sampleAt(p+float2(.25,-.25),center,angle,rotation,offset,zoom,size)+
              sampleAt(p+float2(-.25,.25),center,angle,rotation,offset,zoom,size)+
              sampleAt(p+float2(.25,.25),center,angle,rotation,offset,zoom,size))*.25;
    }
  )");
  if (!runtime || !input || source_bounds.width <= 0 || source_bounds.height <= 0) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  const auto& value = effect.kaleidoscope;
  const auto bind = [&](const char* child, const char* property, double base, double multiplier) {
    auto shader = effect_parameter(effect, property, base, bounds, scale, multiplier);
    if (!shader) return false;
    builder.child(child) = std::move(shader); return true;
  };
  constexpr double radians = 0.017453292519943295;
  if (!bind("axisAngle", "kaleidoscope.angle", value.angle, radians) ||
      !bind("centerX", "kaleidoscope.center_x", value.center_x, scale) ||
      !bind("centerY", "kaleidoscope.center_y", value.center_y, scale) ||
      !bind("sourceX", "kaleidoscope.source_x", value.source_x, scale) ||
      !bind("sourceY", "kaleidoscope.source_y", value.source_y, scale) ||
      !bind("sourceRotation", "kaleidoscope.source_rotation", value.source_rotation, radians) ||
      !bind("sourceZoom", "kaleidoscope.source_scale", value.source_scale, 1) ||
      !bind("patternSize", "kaleidoscope.pattern_size", value.pattern_size, scale)) return nullptr;
  builder.child("image") = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  builder.uniform("origin") = SkV2{float((source_bounds.x-bounds.x)*scale),float((source_bounds.y-bounds.y)*scale)};
  builder.uniform("frame") = SkV2{float(source_bounds.width*scale),float(source_bounds.height*scale)};
  builder.uniform("pattern") = int(value.pattern);
  builder.uniform("mirroring") = int(value.mirroring);
  builder.uniform("edge") = int(value.edge);
  builder.uniform("axes") = float(value.axes);
  builder.uniform("antialias") = quality == core::EvaluationQuality::interactive ? 0 : 1;
  return builder.makeShader();
}
