#!/usr/bin/env python3
"""Offline finite-Gaussian and uniform-disc particle profile tables (requires NumPy).

No build hook or runtime generation. The 3D Disc edge coordinates retain its
smoothstep AA; the 2D table serves the shared normalized Point/Glow profile.
Both divide by analytic source-area/(source-area+2*sigma^2*kernel_mass) so
interpolation retains the vanishing energy of a tiny source under broad blur.
"""
import argparse
import numpy as np
from pathlib import Path
mass=1-np.exp(-4.5)
def smooth(t):
 t=np.clip(t,0,1);return t*t*(3-2*t)
def disc(v,u,x,nr=16,na=64):
 # In edge-width units: q=radius/edge, u=AA-halfwidth/edge, sigma=(1-u)/3.
 # v=1 uses a radius 1e5 approximation to the planar-edge limit.

 q=v/np.maximum(1-v,1e-5);s=(1-u)/3;support=q+u;d=np.maximum(q+x,0)
 a=q-u;w=2*u;t=np.clip(-a/np.maximum(w,1e-30),0,1)
 area=np.maximum(a,0)**2+2*w*(a*(.5-(t-t**3+.5*t**4))+w*(.15-(.5*t*t-.75*t**4+.4*t**5)))
 norm=area/np.maximum(area+2*s*s*mass,1e-30)
 def base(r):return np.where(u[:,None]>.00000001,1-smooth((r-a[:,None])/np.maximum(w[:,None],1e-30)),(r<q[:,None]).astype(float))
 out=np.zeros(len(v));ang=np.cos(2*np.pi*(np.arange(na)+.5)/na)
 ratio=s/np.maximum(support,1e-30);mix=smooth((ratio-.35)/.3)
 for domain in (0,1):
  sel=(mix<1 if domain==0 else mix>0)&(s>1e-8)&(support>1e-8)
  ix=np.where(sel)[0]
  if not len(ix):continue
  accum=np.zeros(len(v));sampled=np.zeros(len(v))
  for ring in range(nr):
   r=(s*np.sqrt(-2*np.log(1-(ring+.5)/nr*mass))) if domain==0 else support*np.sqrt((ring+.5)/nr)
   rr=np.sqrt(np.maximum(d[:,None]**2+r[:,None]**2-2*d[:,None]*r[:,None]*ang,0))
   if domain==0:accum+=base(rr).mean(axis=1)/nr
   else:
    weight=base(r[:,None])[:,0];sampled+=weight/nr
    z=rr/np.maximum(s[:,None],1e-30)
    accum+=weight*np.mean(np.where(z<=3,np.exp(-.5*z*z),0),axis=1)*support**2/np.maximum(2*s*s*mass,1e-30)/nr
  if domain:accum*=area/np.maximum(sampled*support**2,1e-30)
  out+=accum*(1-mix if domain==0 else mix)
 out=np.where(s<=1e-8,base(d[:,None])[:,0],out)
 # Exact deep interior/outside; zero-area limit is normalized Gaussian.
 result=out/np.maximum(norm,1e-30)
 result=np.where(area<1e-16,np.exp(-4.5*np.maximum(x,0)**2),result)
 return result,norm

M=(mass/4.5-np.exp(-4.5))/mass
def glow(t,x,nr=16,na=64):
 # support=1-t, sigma=t, and x=distance/(support+3*sigma).

 s=t;sup=1-t;d=(1+2*t)*x;area=M*sup*sup;norm=area/np.maximum(area+2*s*s*mass,1e-30)
 def base(r):return np.maximum(0,(np.exp(-4.5*(r/np.maximum(sup[:,None],1e-30))**2)-np.exp(-4.5))/mass)
 ang=np.cos(2*np.pi*(np.arange(na)+.5)/na);ratio=s/np.maximum(sup,1e-30);mix=smooth((ratio-.35)/.3);out=np.zeros(len(t))
 for domain in (0,1):
  accum=np.zeros(len(t));sampled=np.zeros(len(t))
  for ring in range(nr):
   r=s*np.sqrt(-2*np.log(1-(ring+.5)/nr*mass)) if domain==0 else sup*np.sqrt((ring+.5)/nr)
   rr=np.sqrt(np.maximum(d[:,None]**2+r[:,None]**2-2*d[:,None]*r[:,None]*ang,0))
   if domain==0:accum+=base(rr).mean(axis=1)/nr
   else:
    weight=base(r[:,None])[:,0];sampled+=weight/nr;z=rr/np.maximum(s[:,None],1e-30)
    accum+=weight*np.mean(np.where(z<=3,np.exp(-.5*z*z),0),axis=1)*sup**2/np.maximum(2*s*s*mass,1e-30)/nr
  if domain:accum*=M/np.maximum(sampled,1e-30)
  out+=accum*(1-mix if domain==0 else mix)
 out=np.where(t==0,base(d[:,None])[:,0],out)
 return np.where(t==1,np.exp(-4.5*x*x),out/np.maximum(norm,1e-30)),norm

# Aperture bokeh (particles-3d.md 8.4): the same profiles convolved with a unit-mass uniform
# disc of radius a, the round lens. The circle of radius r around the source centre lies
# within a of the pixel at distance d over the arc 2r*acos((r^2+d^2-a^2)/(2rd)), so each
# value is one radial integral over r in [|d-a|, d+a] (the full circle inside a-d).
def uniform(base,d,a,n=2048):
 lo=np.maximum(d-a,0);hi=d+a;h=(hi-lo)/n;out=np.zeros(len(d))
 for k in range(n):
  r=lo+(k+.5)*h;den=2*r*d
  c=np.where(den>1e-300,(r*r+d*d-a*a)/np.maximum(den,1e-300),np.where(r<a,-1.,1.))
  out+=base(r)*2*r*np.arccos(np.clip(c,-1,1))*h
 return out/np.maximum(np.pi*a*a,1e-300)
def disc_aperture(v,u,x):
 # Edge units as disc(): q=radius/edge, u=AA-halfwidth/edge, kernel radius a=1-u.
 q=v/np.maximum(1-v,1e-5);a=1-u;d=np.maximum(q+x,0)
 aa=q-u;w=2*u;t=np.clip(-aa/np.maximum(w,1e-30),0,1)
 area=np.maximum(aa,0)**2+2*w*(aa*(.5-(t-t**3+.5*t**4))+w*(.15-(.5*t*t-.75*t**4+.4*t**5)))
 norm=area/np.maximum(area+a*a,1e-30)
 def base(r):return np.where(u>1e-8,1-smooth((r-aa)/np.maximum(w,1e-30)),(r<q).astype(float))
 result=np.where(a<=1e-8,base(d),uniform(base,d,np.maximum(a,1e-8))/np.maximum(norm,1e-30))
 return np.where(area<1e-16,(np.maximum(x,0)<1).astype(float),result)
def glow_aperture(t,x):
 # support=1-t, kernel radius a=t, and x=distance/(support+a).
 a=t;sup=1-t;d=x;area=M*sup*sup;norm=area/np.maximum(area+a*a,1e-30)
 def base(r):return np.maximum(0,(np.exp(-4.5*(r/np.maximum(sup,1e-30))**2)-np.exp(-4.5))/mass)*(r<sup)
 result=np.where(a<=1e-8,base(d),uniform(base,d,np.maximum(a,1e-8))/np.maximum(norm,1e-30))
 return np.where(sup<=1e-8,(x<1).astype(float),result)

def generate_aperture():
 axes=[np.linspace(0,1,33),np.linspace(0,1,33),np.linspace(-1,1,257)]
 vv,uu,xx=[a.ravel() for a in np.meshgrid(*axes,indexing="ij")]
 values=np.empty(len(vv))
 for start in range(0,len(vv),512):
  sl=slice(start,start+512);values[sl]=disc_aperture(vv[sl],uu[sl],xx[sl])
 tt,xx=[a.ravel() for a in np.meshgrid(np.linspace(0,1,65),np.linspace(0,1,257),indexing="ij")]
 smooth_values=np.empty(len(tt))
 for start in range(0,len(tt),512):
  sl=slice(start,start+512);smooth_values[sl]=glow_aperture(tt[sl],xx[sl])
 return values.reshape((33,33,257)),smooth_values.reshape((65,257))

def generate():
 axes=[np.linspace(0,1,33),np.linspace(0,1,33),np.linspace(-1,1,257)]
 vv,uu,xx=[a.ravel() for a in np.meshgrid(*axes,indexing="ij")]
 values=np.empty(len(vv))
 for start in range(0,len(vv),1024):
  sl=slice(start,start+1024);values[sl]=disc(vv[sl],uu[sl],xx[sl])[0]
 tt,xx=[a.ravel() for a in np.meshgrid(np.linspace(0,1,65),np.linspace(0,1,257),indexing="ij")]
 smooth_values=np.empty(len(tt))
 for start in range(0,len(tt),1024):
  sl=slice(start,start+1024);smooth_values[sl]=glow(tt[sl],xx[sl])[0]
 return values.reshape((33,33,257)),smooth_values.reshape((65,257))

def main():
 parser=argparse.ArgumentParser(description=__doc__);parser.add_argument("--check",action="store_true")
 args=parser.parse_args();disc_values,glow_values=generate();aperture_disc,aperture_glow=generate_aperture()
 # Each half stays independently addressable in GLSL with unpackHalf2x16.
 # Do not UNORM-clamp: the normalized profiles legitimately exceed one.
 # Order: Gaussian Disc, Gaussian Point/Glow, aperture Disc, aperture Point/Glow (tiles.comp).
 halves=np.concatenate([disc_values.ravel(),glow_values.ravel(),aperture_disc.ravel(),aperture_glow.ravel()]).astype("<f2").view("<u2")
 if len(halves)%2:halves=np.r_[halves,np.uint16(0)]
 words=halves[::2].astype(np.uint32)|(halves[1::2].astype(np.uint32)<<16)
 text=["// Generated by tools/generate_particles_3d_dof_lut.py. Do not edit.",
       '#include "particles_3d_dof_lut.hpp"',
       "namespace vecto::renderer::particles3d {", "namespace {", "constexpr std::uint32_t data[] = {"]
 text += ["  "+",".join(f"0x{int(w):08x}U" for w in words[i:i+8])+"," for i in range(0,len(words),8)]
 text += ["};", "}", "std::span<const std::uint32_t> dof_lut() noexcept { return data; }", "}", ""]
 output=Path(__file__).resolve().parent.parent/"src/renderer/linux/particles_3d_dof_lut.cpp"
 content="\n".join(text)
 if args.check:
  if not output.exists() or output.read_text()!=content:raise SystemExit("Error: particle DoF LUT is stale")
 else:output.write_text(content)
 print("Success: particle DoF LUT "+("matches" if args.check else "generated"))

if __name__=="__main__":main()
