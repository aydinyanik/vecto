// Orientation (particles-3d.md 7.1): oriented systems store each particle's unit
// quaternion in the simulation frame as xyz in state channels 11-13, with w >= 0 (q and
// -q are the same turn). Identity lies flat in the artboard plane, facing the front.
vec4 quatMultiply(vec4 a,vec4 b) {return vec4(a.w*b.xyz+b.w*a.xyz+cross(a.xyz,b.xyz),a.w*b.w-dot(a.xyz,b.xyz));}
vec3 quatRotate(vec4 q,vec3 v) {vec3 t=2*cross(q.xyz,v);return v+q.w*t+cross(q.xyz,t);}
vec4 axisAngle(vec3 axis,float angle) {return vec4(axis*sin(.5*angle),cos(.5*angle));}
vec4 quatFromStored(vec3 xyz) {return vec4(xyz,sqrt(max(0,1-dot(xyz,xyz))));}
vec3 quatToStored(vec4 q) {q*=inversesqrt(max(dot(q,q),1e-30));return q.w<0?-q.xyz:q.xyz;}
