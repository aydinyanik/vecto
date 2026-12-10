#version 450
layout(location=0) in vec3 color;
layout(location=1) in vec4 footprint;
layout(location=2) in float path_distance;
layout(location=3) flat in vec4 pulse;
layout(location=0) out vec4 output_color;
void main() {
  float width=max(0,footprint.y),filter_width=max(1,footprint.z);
  float support=(width+filter_width)*.5;
  float coverage=clamp((support-abs(footprint.x))/max(1e-5,min(width,filter_width)),0,1);
  float density=footprint.w/max(width,filter_width);
  float envelope=1;
  if(pulse.w>.5) {
    float edge=max(1e-5,fwidth(path_distance)*.5);
    float fade=min(max(0,pulse.z),pulse.y*.5);
    float head=pulse.x+pulse.y;
    envelope=pulse.y>0 ? smoothstep(pulse.x-edge,pulse.x+fade+edge,path_distance)*
        (1-smoothstep(head-fade-edge,head+edge,path_distance)) : 0;
  }
  output_color=vec4(min(vec3(60000),color*(density*coverage*envelope)),1);
}
