#version 450
#extension GL_GOOGLE_include_directive : require
#include "card.glsl"
layout(location=0) in vec2 uv;
layout(location=1) flat in vec4 emission;
layout(location=2) flat in vec4 profile;
layout(location=3) flat in float normal;
layout(location=4) flat in vec4 card;
layout(location=0) out vec4 color;
layout(location=1) out vec4 bodyCoverage;
void main() {
  float radius=length(uv);
  float coverage;
  if(profile.x>5.5)coverage=streakCoverage(uv*profile.y,card.xy,card.z,0); // Streak: profile.y is its support in pixels.
  else if(profile.x>2.5)coverage=cardCoverage(uv*profile.y,mat2(card),0); // Card: profile.y is its support in pixels.
  else if(profile.x>0.5 && profile.x<1.5) {
    // Diameter denotes the geometric disc edge; one raster-pixel AA transition.
    float edge=profile.w;
    coverage=1-smoothstep(profile.y-edge*.5,profile.y+edge*.5,radius);
  } else {
    // Size is the six-sigma support. Subtract the cutoff for a continuous edge;
    // Point convolves with sigma=0.5 raster pixels and preserves integrated energy.
    coverage=max(0,(exp(-4.5*radius*radius)-exp(-4.5))/(1-exp(-4.5)))*profile.z;
  }
  if(radius>1)discard;
  float alpha=clamp(emission.a*coverage,0,1);
  color=vec4(emission.rgb*coverage,normal*alpha);
  bodyCoverage=vec4(alpha,0,0,normal*alpha);
}
