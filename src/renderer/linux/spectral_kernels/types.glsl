struct Curve { vec2 p0,p1,p2,p3; uvec4 topology; };
struct Node { vec2 lo,hi; int curve,pad0,pad1,pad2; };
struct Light { vec4 origin,direction,color,pulse; };
struct Segment { vec2 a,b; vec4 color; uvec4 route; };
struct Parameters {
  uvec4 extent,samples;
  vec4 optics,coverage,to_pixel_x,to_pixel_y;
  uvec4 tiles;
};
layout(std430,binding=0) readonly buffer Configuration { Parameters p; };
layout(std430,binding=1) readonly buffer Curves { Curve curves[]; };
layout(std430,binding=2) buffer Nodes { Node nodes[]; };
layout(std430,binding=3) buffer Segments { Segment segments[]; };
layout(std430,binding=4) readonly buffer Lights { Light lights[]; };
layout(std430,binding=5) readonly buffer Wavelengths { vec4 wavelengths[]; };
layout(std430,binding=6) buffer Tiles { vec2 tiles[]; };
layout(binding=7) uniform sampler2D input_image;
layout(std430,binding=8) buffer Connections { uint connections[]; };
layout(push_constant) uniform Dispatch { uint phase,offset,count,reserved; } dispatch;
vec2 pixel(vec2 point) {
  return vec2(dot(p.to_pixel_x.xy,point)+p.to_pixel_x.z,dot(p.to_pixel_y.xy,point)+p.to_pixel_y.z);
}
bool continuous_surface(uint a,uint b) {
  if(a==b) return true;
  if(a==0 || b==0 || p.coverage.y>0) return false;
  --a;--b;
  if(curves[a].topology.x!=curves[b].topology.x) return false;
  uint before=a,after=a;
  for(uint i=0;i<16;++i) {
    if(before!=0xffffffffU) before=curves[before].topology.y;
    if(after!=0xffffffffU) after=curves[after].topology.z;
    if(before==b || after==b) return true;
    if(before==0xffffffffU && after==0xffffffffU) break;
  }
  return false;
}
bool same_history(Segment a,Segment b) {
  return a.color.a>0 && b.color.a>0 && a.route.x==b.route.x && a.route.z==b.route.z;
}
