#include "skia_lens_optics.hpp"
#include "vecto/core/camera_lens.hpp"

namespace vecto::renderer::detail {
const char* lens_optics_sksl() noexcept {
  // Value and Jacobian of the effect-normalised mapping (lens_distortion_mapping.cpp's optical()).
  return R"(
    struct LensOptics { float3 k; float2 p; float influence; float outputScale; float fovTan; float fishNorm; int model; int projection; };
    struct Optical { float2 q; float4 j; };
    Optical lensOptical(float2 p, LensOptics s) {
      float r2=dot(p,p), g=1, h=0;
      if (s.model==1) {
        if (r2<.00000001) {
          g=s.fovTan/s.fishNorm;
          h=-(s.projection==1 ? .75 : .6666666667)*s.fovTan*s.fovTan*s.fovTan/s.fishNorm;
        } else {
          float r=sqrt(r2), theta=atan(r*s.fovTan);
          g=(s.projection==1 ? 2*sin(theta*.5) : theta)/(s.fishNorm*r);
          h=((s.projection==1 ? cos(theta*.5) : 1)*s.fovTan/(s.fishNorm*(1+r2*s.fovTan*s.fovTan))-g)/r2;
        }
      }
      float2 v=p*g; float v2=dot(v,v);
      float radial=1+v2*(s.k.x+v2*(s.k.y+v2*s.k.z));
      float d=2*(s.k.x+v2*(2*s.k.y+3*v2*s.k.z));
      float a=radial+d*v.x*v.x+2*s.p.x*v.y+6*s.p.y*v.x;
      float b=d*v.x*v.y+2*s.p.x*v.x+2*s.p.y*v.y;
      float c=radial+d*v.y*v.y+6*s.p.x*v.y+2*s.p.y*v.x;
      float fx=g+h*p.x*p.x, fy=g+h*p.y*p.y, fxy=h*p.x*p.y;
      float weight=s.outputScale*s.influence, identity=1-s.influence;
      Optical result;
      result.q=identity*p+weight*(v*radial+float2(2*s.p.x*v.x*v.y+s.p.y*(v2+2*v.x*v.x),
          s.p.x*(v2+2*v.y*v.y)+2*s.p.y*v.x*v.y));
      result.j=float4(identity+weight*(a*fx+b*fxy),weight*(a*fxy+b*fy),
          weight*(b*fx+c*fxy),identity+weight*(b*fxy+c*fy));
      return result;
    }
    bool lensRegular(Optical s) {
      return abs(s.q.x)<1.e20 && abs(s.q.y)<1.e20 && s.j.x>0 && s.j.w>0 && s.j.x*s.j.w-s.j.y*s.j.z>1.e-10;
    }
    float2 lensMul(float4 j,float2 p) { return float2(dot(j.xy,p),dot(j.zw,p)); }
    float4 lensInverseJac(float4 j) { return float4(j.w,-j.y,-j.z,j.x)/(j.x*j.w-j.y*j.z); }
    // The point x with lensOptical(x).q = target (damped Newton from the axis on the regular branch).
    bool lensSolve(float2 target,LensOptics s,out float2 q,out float4 jac) {
      float2 x=float2(0); float tolerance=.000002*(1+length(target));
      for (int iteration=0;iteration<32;++iteration) {
        Optical v=lensOptical(x,s); if (!lensRegular(v)) return false;
        float2 error=v.q-target; float residual=length(error);
        if (residual<tolerance) { q=x; jac=lensInverseJac(v.j); return true; }
        float2 step=lensMul(lensInverseJac(v.j),error);
        step*=min(1.,max(1.,length(x)*.5)/max(length(step),1.e-20));
        bool accepted=false;
        for (int backtrack=0;backtrack<12;++backtrack) {
          float2 candidate=x-step; Optical next=lensOptical(candidate,s);
          if (lensRegular(next) && length(next.q-target)<residual) { x=candidate; accepted=true; break; }
          step*=.5;
        }
        if (!accepted) return false;
      }
      return false;
    }
  )";
}

CameraLensOptics camera_lens_optics(core::LensModelKind model, const core::LensTerms& terms) noexcept {
  core::TrackingLens lens;
  lens.known = true; lens.focal = 1; lens.model = model; lens.set_terms(terms);
  CameraLensOptics result;
  const auto effect = core::camera_lens_effect(lens);
  if (!effect) return result;
  const auto& s = effect->settings;
  result.k[0] = float(s.k1); result.k[1] = float(s.k2); result.k[2] = float(s.k3);
  result.p[0] = float(s.p1); result.p[1] = float(s.p2);
  result.output_scale = float(s.output_scale);
  result.fov_tan = 1;
  result.fish_norm = float(core::camera_lens_effect_norm(model));
  result.model = s.model == core::LensModel::fisheye ? 1 : 0;
  result.projection = s.projection == core::LensProjection::equisolid ? 1 : 0;
  return result;
}
} // namespace vecto::renderer::detail
