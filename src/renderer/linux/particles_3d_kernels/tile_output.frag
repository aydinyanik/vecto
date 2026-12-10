#version 450
// Writes the composed tiled image (tiles.comp stages 11/12: packed F16 emission, then
// coverage) to the two colour targets. Half values round-trip exactly; a fragment pass
// writes the render targets far faster than a buffer-to-image copy. `base` selects the
// packed pair: 0, or the behind slab of a split plan after the front pair.
layout(set=0,binding=7,std430) readonly buffer Pixels {uint pixels[];};
layout(push_constant) uniform Output {uvec2 extent;uint base;} p;
layout(location=0) out vec4 emission;
layout(location=1) out vec4 coverage;
void main(){
  uvec2 pixel=uvec2(gl_FragCoord.xy);uint at=p.base+(pixel.y*p.extent.x+pixel.x)*2u,other=p.extent.x*p.extent.y*2u;
  emission=vec4(unpackHalf2x16(pixels[at]),unpackHalf2x16(pixels[at+1u]));
  coverage=vec4(unpackHalf2x16(pixels[other+at]),unpackHalf2x16(pixels[other+at+1u]));
}
