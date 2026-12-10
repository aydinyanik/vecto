#pragma once

namespace vecto::solid {
// Surface BSDF sampling and evaluation at one shared site.
//
// openpbr_sample selects one leaf lobe, then evaluates every other lobe at each layer
// (base aggregate, coat, fuzz) to form the mixture weight. That inlined the complete
// BSDF evaluation several times into one call: almost half of the instruction-fetch
// bound CUDA shading kernel. Here sampling selects and samples only the leaf lobe.
// The shared surface_value/surface_pdf (upstream's layer structure) evaluates every
// other lobe, then add_sampled_leaf adds the leaf's own value and pdf through the
// layers' linear combinations, as upstream does. Re-evaluating the sampled leaf
// instead is unstable for near-specular lobes at grazing views, and keeping its value
// live through the inlined evaluation spills registers. Emitters use the same site.
//
// Fuzz is not exposed: prepare_surface leaves fuzz_weight at 0, so the outer fuzz
// layer is an exact identity (base scale 1-0*r, sheen value 0, sheen probability 0).
// Starting at the coating lobe skips sheen LTC lookups in every eval, pdf and sample.
static_assert(OPENPBR_GET_SPECIALIZATION_CONSTANT(EnableSheenAndCoat),"The coating lobe is prepared only with sheen and coat");
inline constexpr int coat_lobe_index=OpenPBR_NumBaseLobes;
struct BsdfDirection {
  glm::vec3 direction{};
  OpenPBR_DiffuseSpecular value{}; // the sampled leaf lobe's value (weight for delta lobes)
  float pdf{};                     // the sampled leaf lobe's pdf
  OpenPBR_BsdfLobeType type{};
  int lobe{-1};                    // OpenPBR base lobe index, or coat_lobe_index
  float share{};                   // a base leaf's selection weight over the aggregate's total
  SOLID_DEVICE bool delta() const {return bool(type&OpenPBR_BsdfLobeTypeSpecular);}
};
template<class Lobe>
SOLID_INLINE bool sample_leaf(const Lobe& lobe,int index,glm::vec3 rand,glm::vec3 view,BsdfDirection& out) {
  OpenPBR_DiffuseSpecular weight;
  if (!openpbr_sample_lobe(lobe,rand,view,out.direction,weight,out.pdf,out.type)) return false;
  out.lobe=index;
  out.value=out.delta() ? weight : openpbr_scale_diffuse_specular(weight,out.pdf);
  return true;
}
SOLID_INLINE bool sample_direction(const OpenPBR_AggregateLobe& lobe,glm::vec3 rand,glm::vec3 view,BsdfDirection& out) {
  float x=rand.x,selected,total;
  const int index=openpbr_select_lobe(lobe,x,selected,total);
  const glm::vec3 r(x,rand.y,rand.z);
  bool valid=false;
  if (index==OpenPBR_SpecularLobeIndex) valid=sample_leaf(lobe.specular_lobe,index,r,view,out);
  else if (OPENPBR_GET_SPECIALIZATION_CONSTANT(EnableTranslucency) && index==OpenPBR_DielectricMMSLobeIndex)
    valid=sample_leaf(lobe.dielectric_mms_lobe,index,r,view,out);
  else if (OPENPBR_GET_SPECIALIZATION_CONSTANT(EnableMetallic) && index==OpenPBR_MetalMMSLobeIndex)
    valid=sample_leaf(lobe.metal_mms_lobe,index,r,view,out);
  else if (index==OpenPBR_DiffuseLobeIndex) valid=sample_leaf(lobe.diffuse_lobe,index,r,view,out);
  else if (index==OpenPBR_ThinWallSpecularTransLobeIndex) valid=sample_leaf(lobe.thin_wall_specular_trans_lobe,index,r,view,out);
  else if (index==OpenPBR_ThinWallDiffuseTransLobeIndex) valid=sample_leaf(lobe.thin_wall_diffuse_trans_lobe,index,r,view,out);
  out.share=selected/total;
  if (valid && out.delta()) out.value=openpbr_scale_diffuse_specular(out.value,total/selected);
  return valid;
}
// Every layer below calls the base aggregate once, so it is inlined once.
SOLID_INLINE bool sample_direction(const OpenPBR_CoatingLobe_AggregateLobe& lobe,glm::vec3 rand,glm::vec3 view,BsdfDirection& out) {
  float x=rand.x,inverse=1;
  if (!lobe.inside) {
    const float coat=openpbr_coat_reflection_probability(lobe,view);
    if (x<coat) {
      inverse=1.f/coat;
      x*=inverse;openpbr_clamp_remapped_random_number(x);
      if (!sample_leaf(lobe.coat_reflection_lobe,coat_lobe_index,glm::vec3(x,rand.y,rand.z),view,out)) return false;
      if (out.delta()) out.value=openpbr_scale_diffuse_specular(out.value,lobe.presence*inverse);
      return true;
    }
    inverse=1.f/(1.f-coat);
    x=(x-coat)*inverse;openpbr_clamp_remapped_random_number(x);
  }
  if (!sample_direction(lobe.base_lobe,glm::vec3(x,rand.y,rand.z),view,out)) return false;
  if (out.delta()) out.value=openpbr_scale_diffuse_specular(out.value,lobe.inside ?
      openpbr_coat_passage_color_multiplier(lobe,-glm::dot(out.direction,lobe.normal_ff)) :
      openpbr_base_layer_scale_complete(lobe,out.direction)*inverse);
  return true;
}
SOLID_INLINE const OpenPBR_CoatingLobe_AggregateLobe& surface_lobe(const OpenPBR_PreparedBsdf& bsdf) {
  return bsdf.fuzz_lobe.coating_lobe;
}
// False when no direction was sampled. A delta sample carries its final weight in
// value and needs no evaluation; others are completed by add_sampled_leaf.
SOLID_INLINE bool sample_surface(const OpenPBR_PreparedBsdf& bsdf,glm::vec3 rand,BsdfDirection& out) {
  return sample_direction(surface_lobe(bsdf),rand,bsdf.view_direction,out);
}
// A leaf whose value is linear in a zero albedo contributes exactly zero: thin-wall
// lobes outside thin walls (or without transmission/subsurface), the diffuse lobe of
// metals and the multiple-scattering lobe of an absent metal or dielectric layer.
// Skipping them keeps that code out of the instruction cache.
template<class Lobe> SOLID_INLINE bool leaf_active(const Lobe&) {return true;}
SOLID_INLINE bool leaf_active(const OpenPBR_EnergyConservingRoughDiffuseLobe& lobe) {
  return lobe.diffuse_albedo!=glm::vec3(0);
}
SOLID_INLINE bool leaf_active(const OpenPBR_MetalMicrofacetMultipleScatteringLobe& lobe) {return lobe.scale!=glm::vec3(0);}
SOLID_INLINE bool leaf_active(const OpenPBR_DielectricMicrofacetMultipleScatteringLobe& lobe) {
  return lobe.scale_refl!=glm::vec3(0) || lobe.scale_trans!=glm::vec3(0);
}
SOLID_INLINE bool leaf_active(const OpenPBR_ThinWallDiffuseTransmissionLobe& lobe) {return leaf_active(lobe.flipped_lobe);}
SOLID_INLINE bool leaf_active(const OpenPBR_ThinWallSpecularTransmissionLobe& lobe) {
  return lobe.flipped_lobe.refl_trans_coeff.color!=glm::vec3(0);
}
template<class Lobe>
SOLID_INLINE OpenPBR_DiffuseSpecular leaf_value(const Lobe& lobe,int index,glm::vec3 view,glm::vec3 light,int excluded) {
  return excluded==index || !leaf_active(lobe) ? openpbr_make_zero_diffuse_specular() : openpbr_calculate_lobe_value(lobe,view,light);
}
template<class Lobe>
SOLID_INLINE float leaf_pdf(const Lobe& lobe,int index,glm::vec3 view,glm::vec3 light,int excluded) {
  return excluded==index ? 0.0f : openpbr_calculate_lobe_pdf(lobe,view,light);
}
// A base leaf's pdf enters only through its selection weight, so a zero-weight leaf is
// not evaluated. The product keeps upstream's weight*pdf multiply-add order.
template<class Lobe>
SOLID_INLINE float weighted_pdf(const OpenPBR_AggregateLobe& aggregate,const Lobe& lobe,int index,glm::vec3 view,glm::vec3 light,int excluded) {
  const float weight=aggregate.lobe_weights[index];
  return weight*(excluded==index || !(weight>0.0f) ? 0.0f : openpbr_calculate_lobe_pdf(lobe,view,light));
}
// The comprehensive specular leaf's value and pdf in one pass: upstream's
// openpbr_calculate_lobe_value/pdf (no dispersion) with the half vector, its cosines,
// D and the transmission geometry term computed once. Expressions are upstream's.
static_assert(!OPENPBR_GET_SPECIALIZATION_CONSTANT(EnableDispersion),"The fused specular leaf assumes one IOR");
struct SpecularLeaf {
  OpenPBR_DiffuseSpecular value{};
  float pdf{};
};
SOLID_INLINE SpecularLeaf specular_leaf(const OpenPBR_ComprehensiveMicrofacetReflectionTransmissionLobe& lobe,
    glm::vec3 view,glm::vec3 light) {
  SpecularLeaf out;
  const float idotn=glm::dot(lobe.normal_ff,view);
  const float odotn=glm::dot(lobe.normal_ff,light);
  if (idotn*odotn>0.0f) { // reflection
    const glm::vec3 half=openpbr_fast_normalize(view+light);
    const float idoth=glm::dot(view,half);
    const float D=openpbr_eval_ggx(lobe.microfacet_distr,half,lobe.normal_ff);
    const float other_terms=1.0f/(4.0f*idotn);
    const glm::vec3 F=openpbr_reflection_coefficient(lobe.refl_trans_coeff,glm::abs(idoth));
    const glm::vec3 D_other_terms_F=D*other_terms*F;
    const float G=openpbr_eval_smith_g2(lobe.microfacet_distr,view,light,idotn,odotn);
    out.value=openpbr_make_diffuse_specular_from_specular(G*D_other_terms_F);
    const float odoth=glm::dot(light,half);
    if (idoth*odoth<0.0f) return out;
    const float pdf_other_terms=idoth/(4.0f*odoth*idotn);
    const float F_prob=openpbr_reflection_probability(lobe.refl_trans_coeff,lobe.path_throughput,glm::abs(idoth));
    const float F_prob_D_other_terms=F_prob*D*pdf_other_terms;
    out.pdf=openpbr_eval_smith_g1(lobe.microfacet_distr,view,idotn)*F_prob_D_other_terms;
  } else if (OPENPBR_GET_SPECIALIZATION_CONSTANT(EnableTranslucency) && idotn*odotn<0.0f) { // transmission
    const glm::vec3 half=-openpbr_fast_normalize(view+light*lobe.eta_t_over_eta_i.r);
    if (!openpbr_validate_half_vector_for_transmission(lobe,half)) return out;
    const float idoth=glm::dot(view,half);
    const float odoth=glm::dot(light,half);
    if (idoth*odoth>=0.0f) return out;
    const float D=openpbr_eval_ggx(lobe.microfacet_distr,half,lobe.normal_ff);
    const float other_terms=openpbr_square(lobe.eta_t_over_eta_i.r)*glm::abs(idoth)*glm::abs(odoth)/
        (openpbr_square(idoth+lobe.eta_t_over_eta_i.r*odoth)*idotn);
    const glm::vec3 F=openpbr_transmission_coefficient(lobe.refl_trans_coeff,glm::abs(idoth));
    const glm::vec3 D_other_terms_F=D*other_terms*F;
    const float G=openpbr_eval_smith_g2(lobe.microfacet_distr,view,light,idotn,odotn);
    out.value=openpbr_make_diffuse_specular_from_specular(G*D_other_terms_F);
    const float F_prob=openpbr_transmission_probability(lobe.refl_trans_coeff,lobe.path_throughput,glm::abs(idoth));
    const float F_prob_D_other_terms=F_prob*D*other_terms;
    out.pdf=openpbr_eval_smith_g1(lobe.microfacet_distr,view,idotn)*F_prob_D_other_terms;
  }
  return out;
}
// openpbr_calculate_lobe_value/pdf of the base aggregate and coat layer, written as
// upstream's in separate value and pdf passes (a fused pass over every lobe spills
// registers); only the specular leaf arrives evaluated.
SOLID_INLINE OpenPBR_DiffuseSpecular base_value(const OpenPBR_AggregateLobe& lobe,glm::vec3 view,glm::vec3 light,
    const OpenPBR_DiffuseSpecular& specular,int excluded) {
  auto result=openpbr_make_zero_diffuse_specular();
  result=openpbr_add_diffuse_specular(result,specular);
  if (OPENPBR_GET_SPECIALIZATION_CONSTANT(EnableTranslucency))
    result=openpbr_add_diffuse_specular(result,leaf_value(lobe.dielectric_mms_lobe,OpenPBR_DielectricMMSLobeIndex,view,light,excluded));
  if (OPENPBR_GET_SPECIALIZATION_CONSTANT(EnableMetallic))
    result=openpbr_add_diffuse_specular(result,leaf_value(lobe.metal_mms_lobe,OpenPBR_MetalMMSLobeIndex,view,light,excluded));
  result=openpbr_add_diffuse_specular(result,leaf_value(lobe.diffuse_lobe,OpenPBR_DiffuseLobeIndex,view,light,excluded));
  result=openpbr_add_diffuse_specular(result,
      leaf_value(lobe.thin_wall_specular_trans_lobe,OpenPBR_ThinWallSpecularTransLobeIndex,view,light,excluded));
  result=openpbr_add_diffuse_specular(result,
      leaf_value(lobe.thin_wall_diffuse_trans_lobe,OpenPBR_ThinWallDiffuseTransLobeIndex,view,light,excluded));
  return result;
}
SOLID_INLINE float base_weight(const OpenPBR_AggregateLobe& lobe) {
  float total=lobe.lobe_weights[OpenPBR_SpecularLobeIndex];
  if (OPENPBR_GET_SPECIALIZATION_CONSTANT(EnableTranslucency)) total+=lobe.lobe_weights[OpenPBR_DielectricMMSLobeIndex];
  if (OPENPBR_GET_SPECIALIZATION_CONSTANT(EnableMetallic)) total+=lobe.lobe_weights[OpenPBR_MetalMMSLobeIndex];
  return total+lobe.lobe_weights[OpenPBR_DiffuseLobeIndex]+lobe.lobe_weights[OpenPBR_ThinWallSpecularTransLobeIndex]+
      lobe.lobe_weights[OpenPBR_ThinWallDiffuseTransLobeIndex];
}
SOLID_INLINE float base_pdf(const OpenPBR_AggregateLobe& lobe,glm::vec3 view,glm::vec3 light,float specular,int excluded) {
  const float specular_weight=lobe.lobe_weights[OpenPBR_SpecularLobeIndex];
  float sum=specular_weight*(excluded==OpenPBR_SpecularLobeIndex || !(specular_weight>0.0f) ? 0.0f : specular);
  if (OPENPBR_GET_SPECIALIZATION_CONSTANT(EnableTranslucency))
    sum+=weighted_pdf(lobe,lobe.dielectric_mms_lobe,OpenPBR_DielectricMMSLobeIndex,view,light,excluded);
  if (OPENPBR_GET_SPECIALIZATION_CONSTANT(EnableMetallic))
    sum+=weighted_pdf(lobe,lobe.metal_mms_lobe,OpenPBR_MetalMMSLobeIndex,view,light,excluded);
  sum+=weighted_pdf(lobe,lobe.diffuse_lobe,OpenPBR_DiffuseLobeIndex,view,light,excluded);
  sum+=weighted_pdf(lobe,lobe.thin_wall_specular_trans_lobe,OpenPBR_ThinWallSpecularTransLobeIndex,view,light,excluded);
  sum+=weighted_pdf(lobe,lobe.thin_wall_diffuse_trans_lobe,OpenPBR_ThinWallDiffuseTransLobeIndex,view,light,excluded);
  const float total=base_weight(lobe);
  return total>0.0f ? sum/total : 0.0f;
}
// openpbr_eval/openpbr_pdf at light, without the excluded leaf (-1 for none). The base
// aggregate is evaluated once before the coat layer combines it.
SOLID_INLINE OpenPBR_DiffuseSpecular surface_value(const OpenPBR_PreparedBsdf& bsdf,glm::vec3 light,
    const OpenPBR_DiffuseSpecular& specular,int excluded) {
  const auto& lobe=surface_lobe(bsdf);
  const auto view=bsdf.view_direction;
  const auto base=base_value(lobe.base_lobe,view,light,specular,excluded);
  if (lobe.inside)
    return openpbr_scale_diffuse_specular(base,openpbr_coat_passage_color_multiplier(lobe,-glm::dot(light,lobe.normal_ff)));
  // The coat value enters scaled by its presence, so an absent coat is not evaluated.
  const auto coat=lobe.presence>0.0f ? leaf_value(lobe.coat_reflection_lobe,coat_lobe_index,view,light,excluded) :
      openpbr_make_zero_diffuse_specular();
  return openpbr_combine_coat_and_base_evals(lobe,coat,base,light);
}
SOLID_INLINE float surface_pdf(const OpenPBR_PreparedBsdf& bsdf,glm::vec3 light,float specular,int excluded) {
  const auto& lobe=surface_lobe(bsdf);
  const auto view=bsdf.view_direction;
  const auto base=base_pdf(lobe.base_lobe,view,light,specular,excluded);
  if (lobe.inside) return base;
  // Likewise the coat pdf enters weighted by its sampling probability.
  const float probability=openpbr_coat_reflection_probability(lobe,view);
  const float coat=probability>0.0f ? leaf_pdf(lobe.coat_reflection_lobe,coat_lobe_index,view,light,excluded) : 0.0f;
  return openpbr_combine_coat_and_base_pdfs(coat,base,probability);
}
struct SurfaceEval {
  OpenPBR_DiffuseSpecular value;
  float pdf;
};
SOLID_INLINE SurfaceEval surface_eval(const OpenPBR_PreparedBsdf& bsdf,glm::vec3 light,int excluded=-1) {
  const auto specular=excluded==OpenPBR_SpecularLobeIndex ? SpecularLeaf{} :
      specular_leaf(surface_lobe(bsdf).base_lobe.specular_lobe,bsdf.view_direction,light);
  const auto value=surface_value(bsdf,light,specular.value,excluded);
  return {value,surface_pdf(bsdf,light,specular.pdf,excluded)};
}
// Completes a non-delta sample: the other lobes' value and pdf at its direction plus
// the sampled leaf's own, through the same linear layer combinations.
SOLID_INLINE void add_sampled_leaf(const OpenPBR_PreparedBsdf& bsdf,const BsdfDirection& sampled,
    OpenPBR_DiffuseSpecular& value,float& pdf) {
  const auto& lobe=surface_lobe(bsdf);
  const auto light=sampled.direction;
  if (sampled.lobe==coat_lobe_index) { // coat sampling happens only outside
    value=openpbr_add_diffuse_specular(value,openpbr_scale_diffuse_specular(sampled.value,lobe.presence));
    pdf+=openpbr_coat_reflection_probability(lobe,bsdf.view_direction)*sampled.pdf;
    return;
  }
  const float share=sampled.share*sampled.pdf;
  if (lobe.inside) {
    value=openpbr_add_diffuse_specular(value,openpbr_scale_diffuse_specular(sampled.value,
        openpbr_coat_passage_color_multiplier(lobe,-glm::dot(light,lobe.normal_ff))));
    pdf+=share;
    return;
  }
  value=openpbr_add_diffuse_specular(value,openpbr_scale_diffuse_specular(sampled.value,openpbr_base_layer_scale_complete(lobe,light)));
  pdf+=(1.0f-openpbr_coat_reflection_probability(lobe,bsdf.view_direction))*share;
}
}
