#version 450
// One triangle covering the viewport for the tiled renderer's output pass (tile_output.frag).
void main(){gl_Position=vec4(vec2((gl_VertexIndex<<1)&2,gl_VertexIndex&2)*2-1,0,1);}
