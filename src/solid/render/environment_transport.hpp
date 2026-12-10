#pragma once
// Included after transport's POD/vector helpers and TransportScene declaration.
namespace vecto::solid {
inline constexpr float environment_pi=3.14159265358979323846f;
SOLID_DEVICE inline glm::vec3 environment_rotate(glm::vec3 direction,float angle) {
  const auto c=glm::cos(angle),s=glm::sin(angle);
  return {c*direction.x+s*direction.z,direction.y,-s*direction.x+c*direction.z};
}
SOLID_DEVICE inline glm::vec2 environment_uv(const EnvironmentView& map,glm::vec3 direction) {
  const auto local=environment_rotate(direction,-map.rotation);
  const auto u=glm::atan(local.z,local.x)/(2*environment_pi)+.5f;
  return {u-glm::floor(u),glm::acos(glm::clamp(local.y,-1.f,1.f))/environment_pi};
}
SOLID_DEVICE inline glm::vec3 environment_texel(const EnvironmentView& map,int x,int y) {
  x=(x%int(map.width)+int(map.width))%int(map.width);
  y=glm::clamp(y,0,int(map.height)-1);
  return v(map.pixels[unsigned(y)*map.width+unsigned(x)]);
}
SOLID_DEVICE inline glm::vec3 environment_radiance(const TransportScene& scene,glm::vec3 direction,bool camera=false) {
  const auto sky=glm::mix(v(scene.environment_low),v(scene.environment_high),glm::clamp(direction.y*.5f+.5f,0.f,1.f));
  if (!scene.environment_count) return sky;
  glm::vec3 result(0);
  for (unsigned n=0;n<scene.environment_count;++n) {
    const auto& map=scene.environments[n];
    if (camera && !map.background_visible) continue;
    if (!map.pixels) {result+=map.gain*sky;continue;}
    const auto uv=environment_uv(map,direction)*glm::vec2(map.width,map.height)-.5f;
    const int x=int(glm::floor(uv.x)),y=int(glm::floor(uv.y));
    const auto f=uv-glm::floor(uv);
    result+=map.gain*glm::mix(glm::mix(environment_texel(map,x,y),environment_texel(map,x+1,y),f.x),
        glm::mix(environment_texel(map,x,y+1),environment_texel(map,x+1,y+1),f.x),f.y);
  }
  return result;
}
SOLID_DEVICE inline float environment_pdf(const TransportScene& scene,glm::vec3 direction) {
  float pdf=0;
  for (unsigned n=0;n<scene.environment_count;++n) {
    const auto& map=scene.environments[n];
    if (!map.pixels) {pdf+=1/(4*environment_pi);continue;}
    const auto uv=environment_uv(map,direction);
    const auto x=glm::min(unsigned(uv.x*map.width),map.width-1),y=glm::min(unsigned(uv.y*map.height),map.height-1);
    const auto index=y*map.width+x;
    pdf+=map.sampling[index].pdf;
  }
  // Environment and area emitters share one next-event selection. Include that
  // selection probability in both direct-light and escaped-BSDF MIS densities.
  return scene.environment_count ? pdf/float(scene.light_count+scene.environment_count) : 0;
}
SOLID_DEVICE inline glm::vec3 sample_environment(const EnvironmentView& map,const SobolSampleGroup& samples) {
  float u=samples.value(0),v0=samples.value(1),cosine=1-2*v0;
  if (map.pixels) {
    const auto count=map.width*map.height;
    const auto column=samples.integer(2,count);
    const auto entry=map.sampling[column];
    // A separate draw retains threshold precision even for multi-million-texel maps.
    const auto selected_texel=samples.value(3)<entry.threshold ? column : entry.alternate;
    const auto x=selected_texel%map.width,y=selected_texel/map.width;
    u=(float(x)+u)/float(map.width);
    cosine=glm::mix(glm::cos(float(y)*environment_pi/float(map.height)),
        glm::cos(float(y+1)*environment_pi/float(map.height)),v0);
  }
  const auto sine=glm::sqrt(glm::max(0.f,1-cosine*cosine)),phi=(u-.5f)*2*environment_pi;
  return environment_rotate({sine*glm::cos(phi),cosine,sine*glm::sin(phi)},map.rotation);
}
// Expected null-surface visibility; dielectric transmission is not a shadow shortcut.
template<class Intersector>
SOLID_DEVICE float environment_visibility(const TransportScene& scene,glm::vec3 origin,glm::vec3 direction,Intersector intersect) {
  float visibility=1;
  for (;;) {
    const auto hit=intersect(RayQuery{pod(origin),pod(direction),1e30f,scene.opaque_shadows,kVisibilityPhysical});
    if (hit.triangle==~0u) return visibility;
    if (scene.opaque_shadows) return 0;
    if (!(scene.instances[hit.instance].hidden_rays&kHiddenShadow)) visibility*=1-hit_coverage(scene,hit,direction);
    if (visibility<=0) return 0;
    origin+=direction*(hit.distance+1e-4f);
  }
}
}
