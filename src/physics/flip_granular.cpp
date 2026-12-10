#include "flip_granular.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace vecto::physics::flip {
namespace {
// One deviatoric stress unknown and the four staggered faces it loads. A face
// receives momentum -sign*h*stress; inverse is zero for walls and colliders.
struct Constraint {
  std::array<int,4> face{};
  std::array<double,4> sign{}, inverse{}, ghost{};
  double effective{}, yield{}, stress{};
  std::size_t slot{}; // index into GranularState::normal or ::shear
  bool shear{};
};
enum class Slot { dynamic, solid, air };
Slot classify(const Grid& grid,int id,double& inverse,double& ghost) {
  inverse=0;ghost=0;
  if(id<0)return Slot::solid; // outside the tank: a static wall
  const auto& f=grid.faces[id];
  if(f.open>1e-12) {
    if(f.mass<=0)return Slot::air;
    inverse=1/f.mass;return Slot::dynamic;
  }
  if(grid.boundaries&&!tank_wall(grid.settings,f))
    for(const auto& term:f.boundary) {
      const auto& body=grid.boundaries->bodies[term.body];
      ghost+=(dot(term.jacobian.linear,body.velocity.linear)+term.jacobian.angular*body.velocity.angular)/grid.settings.cell_size;
    }
  return Slot::solid;
}
double velocity(const Grid& grid,const Constraint& c,int k) {
  return c.inverse[k]>0?grid.faces[c.face[k]].velocity:c.ghost[k];
}
void load(Grid& grid,const Constraint& c,double delta) {
  const double h=grid.settings.cell_size;
  for(int k=0;k<4;++k)if(c.inverse[k]>0)grid.faces[c.face[k]].velocity-=c.sign[k]*h*delta*c.inverse[k];
}
bool prepare(const Grid& grid,Constraint& c) {
  double sum{};
  for(int k=0;k<4;++k)if(classify(grid,c.face[k],c.inverse[k],c.ghost[k])==Slot::air)return false;
  for(const double value:c.inverse)sum+=value;
  if(!(sum>0))return false;
  c.effective=2/sum;return true;
}
} // namespace
void granular_targets(Grid& grid,const std::vector<Particle>& particles,double dt) {
  const auto& s=grid.settings;const double h=s.cell_size;
  for(auto& cell:grid.cells){cell.fill=0;cell.target=0;}
  // Bilinear splats onto cell centres: nearest-cell counting at a few grains
  // per cell flips cells between loose and packed as grains cross edges.
  // Every occupied cell keeps a positive fill so it stays in the solve.
  std::vector<unsigned char> occupied(grid.cells.size());
  for(const auto& p:particles) {
    occupied[std::size_t(int(p.position.y/h)*s.columns+int(p.position.x/h))]=1;
    const double x=p.position.x/h-.5,y=p.position.y/h-.5;
    const int i=int(std::floor(x)),j=int(std::floor(y));const double u=x-i,v=y-j;
    const std::array<double,4> w{(1-u)*(1-v),u*(1-v),(1-u)*v,u*v};
    // Weight off the tank folds back onto the nearest inside cell.
    for(int k=0;k<4;++k) {
      const int ci=std::clamp(i+(k&1),0,s.columns-1),cj=std::clamp(j+(k>>1),0,s.rows-1);
      grid.cells[std::size_t(cj*s.columns+ci)].fill+=p.area*w[std::size_t(k)];
    }
  }
  for(std::size_t c=0;c<grid.cells.size();++c) {
    if(!occupied[c])grid.cells[c].fill=0;
    else grid.cells[c].fill=std::max(grid.cells[c].fill,1e-12);
  }
  for(auto& cell:grid.cells) {
    if(cell.fill<=0)continue;
    double open{};
    for(const auto id:cell.faces){const auto& f=grid.faces[id];open+=tank_wall(s,f)?h:f.open;}
    const double area=std::max(h*h*open/(4*h),h*h*.05);
    cell.fill/=area;
    // A dead band around the rest packing keeps FLIP sampling noise from
    // pumping packed sand; loose cells compress freely until packed. Over-packed
    // cells relax gently: a small cut cell beside a collider can report a large
    // fill, and must not eject grains faster than a tenth of a cell per step.
    if(cell.fill<.9)cell.target=-(.9-cell.fill)*area/dt;
    else if(cell.fill>1.15)cell.target=.5*std::min(cell.fill-1.15,.2)*area/dt;
  }
}
void granular_warm_active_set(Grid& grid,const GranularState& state) {
  if(state.separated.size()!=grid.cells.size())return;
  const bool grains=grid.settings.material==core::PhysicsFluidMaterial::granular;
  for(std::size_t i=0;i<grid.cells.size();++i) {
    const auto& cell=grid.cells[i];
    if(state.separated[i]&&cell.fill>0&&(grains||cell.target<0))grid.cells[i].active=false;
  }
}
void granular_keep_active_set(const Grid& grid,GranularState& state) {
  state.separated.resize(grid.cells.size());
  for(std::size_t i=0;i<grid.cells.size();++i)state.separated[i]=grid.cells[i].fill>0&&!grid.cells[i].active;
}
void granular_friction(Grid& grid,const std::vector<double>& pressure,GranularState& state,double dt,
                       std::vector<response::Motion>& impulses) {
  const auto& s=grid.settings;const double h=s.cell_size;
  const int columns=s.columns,rows=s.rows;
  if(state.columns!=columns||state.rows!=rows) {
    state.columns=columns;state.rows=rows;state.dt=0;
    state.normal.assign(std::size_t(columns)*rows,0);state.shear.assign(std::size_t(columns+1)*(rows+1),0);
  }
  const double scale=state.dt>0?dt/state.dt:0;state.dt=dt;
  const double cohesion=s.cohesion*s.density*length(s.gravity)*h*dt;
  // The pressure unknown is the negated physical pressure impulse.
  const auto load_of=[&](std::size_t cell){return grid.cells[cell].fill>0?std::max(0.,-pressure[cell]):0.;};
  std::array<std::vector<Constraint>,4> lists; // normal colors, shear colors
  for(int y=0;y<rows;++y)for(int x=0;x<columns;++x) {
    const auto index=std::size_t(y*columns+x);const auto& cell=grid.cells[index];
    if(cell.fill<=0)continue;
    Constraint c;c.slot=index;
    // left, right, bottom, top: e = (u_r - u_l - v_t + v_b) / 2h
    c.face=cell.faces;c.sign={-1,1,1,-1};
    c.yield=s.friction*load_of(index)+cohesion;
    if(c.yield>0&&prepare(grid,c))lists[std::size_t((x+y)&1)].push_back(c);
  }
  for(int j=0;j<=rows;++j)for(int i=0;i<=columns;++i) {
    double load{};int occupied{};
    for(int dy=-1;dy<=0;++dy)for(int dx=-1;dx<=0;++dx) {
      const int x=i+dx,y=j+dy;if(x<0||y<0||x>=columns||y>=rows)continue;
      const auto cell=std::size_t(y*columns+x);if(grid.cells[cell].fill<=0)continue;
      load+=load_of(cell);++occupied;
    }
    // A node on an open side loads air beyond the tank and carries no stress.
    if(!occupied||(i==0&&s.open[0])||(i==columns&&s.open[1])||(j==0&&s.open[2])||(j==rows&&s.open[3]))continue;
    Constraint c;c.slot=std::size_t(j*(columns+1)+i);c.shear=true;
    // below, above, left, right: e = (u_above - u_below + v_right - v_left) / 2h
    c.face={j>0?grid.x_face(i,j-1):-1,j<rows?grid.x_face(i,j):-1,i>0?grid.y_face(i-1,j):-1,i<columns?grid.y_face(i,j):-1};
    c.sign={-1,1,-1,1};
    c.yield=s.friction*load/occupied+cohesion;
    if(c.yield>0&&prepare(grid,c))lists[2+std::size_t((i+j)&1)].push_back(c);
  }
  for(auto& list:lists)for(auto& c:list) {
    const double previous=(c.shear?state.shear:state.normal)[c.slot]*scale;
    c.stress=std::clamp(previous,-c.yield,c.yield);load(grid,c,c.stress);
  }
  // Each color touches disjoint faces, so its constraints update in parallel
  // with results independent of the lane count.
  // Warm-started piles usually converge in a few sweeps: stop once no stress
  // moves by more than a thousandth of its yield (an order-independent test).
  constexpr int iterations=24;
  for(int pass=0;pass<iterations;++pass) {
    std::atomic_bool moving{};
    for(auto& list:lists)
      for_ranges(s,list.size(),[&](std::size_t begin,std::size_t end) {
        bool changed{};
        for(std::size_t n=begin;n<end;++n) {
          auto& c=list[n];double rate{};
          for(int k=0;k<4;++k)rate+=c.sign[k]*velocity(grid,c,k);
          const double next=std::clamp(c.stress+c.effective*rate/(2*h),-c.yield,c.yield);
          if(next!=c.stress){changed|=std::abs(next-c.stress)>1e-3*c.yield;load(grid,c,next-c.stress);c.stress=next;}
        }
        if(changed)moving=true;
      });
    if(!moving)break;
  }
  // Static friction: a cell whose stresses all stay inside the yield surface is
  // jammed and must not creep, but only while it rests on a support: jammed
  // cells connected to a wall or a static collider. Cohesion keeps a free clump
  // jammed, and that clump must still fall. Supported faces that move slower
  // than a cell per second stop; any load that reaches the yield surface, and
  // any faster support, releases them in the same substep.
  {
    std::vector<unsigned char> jammed(grid.cells.size());
    // Every stressed cell may jam. Gating cohesion or the lock by packing made
    // settled piles creep without end: packing noise switched cells on and off.
    for(const auto& c:lists[0])jammed[c.slot]=1;
    for(const auto& c:lists[1])jammed[c.slot]=1;
    for(const auto& list:lists)for(const auto& c:list)if(std::abs(c.stress)>=.9*c.yield) {
      if(!c.shear){jammed[c.slot]=0;continue;}
      const int i=int(c.slot)%(columns+1),j=int(c.slot)/(columns+1);
      for(int dy=-1;dy<=0;++dy)for(int dx=-1;dx<=0;++dx) {
        const int x=i+dx,y=j+dy;if(x>=0&&y>=0&&x<columns&&y<rows)jammed[std::size_t(y*columns+x)]=0;
      }
    }
    const double sleep=h; // one cell per second
    const auto still=[&](std::size_t body){
      const auto& b=grid.boundaries->bodies[body];
      return b.inverse_mass<=0&&b.inverse_inertia<=0&&length(b.velocity.linear)<sleep&&std::abs(b.velocity.angular)<1e-6;
    };
    std::vector<unsigned char> supported(grid.cells.size());std::vector<std::size_t> front;
    for(std::size_t c=0;c<grid.cells.size();++c)if(jammed[c]) {
      const auto& cell=grid.cells[c];bool support{};
      for(const auto id:cell.faces) {
        const auto& f=grid.faces[id];
        if(tank_wall(s,f)){support=true;break;}
        if(f.open<=1e-12&&grid.boundaries&&!f.boundary.empty()&&
            std::ranges::all_of(f.boundary,[&](const auto& term){return still(term.body);})){support=true;break;}
      }
      if(!support&&grid.boundaries&&!cell.boundary.empty())
        support=std::ranges::all_of(cell.boundary,[&](const auto& term){return still(term.body);});
      if(support){supported[c]=1;front.push_back(c);}
    }
    for(std::size_t at=0;at<front.size();++at)for(const auto id:grid.cells[front[at]].faces) {
      const auto& f=grid.faces[id];if(f.open<=1e-12)continue;
      const int other=f.negative==int(front[at])?f.positive:f.negative;
      if(other>=0&&jammed[std::size_t(other)]&&!supported[std::size_t(other)]){supported[std::size_t(other)]=1;front.push_back(std::size_t(other));}
    }
    const auto held=[&](const Face& f,int cell){return cell<0?tank_wall(s,f):supported[std::size_t(cell)]!=0;};
    for(auto& f:grid.faces)if(f.mass>0&&std::abs(f.velocity)<sleep&&held(f,f.negative)&&held(f,f.positive)&&
        (f.negative>=0||f.positive>=0))f.velocity=0;
  }
  std::fill(state.normal.begin(),state.normal.end(),0.);std::fill(state.shear.begin(),state.shear.end(),0.);
  for(const auto& list:lists)for(const auto& c:list) {
    (c.shear?state.shear:state.normal)[c.slot]=c.stress;
    if(!grid.boundaries)continue;
    for(int k=0;k<4;++k) {
      if(c.inverse[k]>0||c.face[k]<0)continue;
      const auto& f=grid.faces[c.face[k]];
      // The solid takes the face momentum -sign*h*stress the grains exert on
      // it, through the Jacobian (flux per unit velocity, scaled by h) that
      // defines its face velocity.
      const double impulse=-c.sign[k]*c.stress;
      for(const auto& term:f.boundary) {
        const auto& body=grid.boundaries->bodies[term.body];
        if(body.inverse_mass<=0&&body.inverse_inertia<=0)continue;
        auto& total=impulses[term.body];
        total.linear=add(total.linear,mul(term.jacobian.linear,impulse));total.angular+=term.jacobian.angular*impulse;
      }
    }
  }
}
void granular_separate(const Settings& s,std::vector<Particle>& particles,const std::function<Point(Point,Point)>& constrain) {
  const auto count=particles.size();if(count<2)return;
  double reach{};for(const auto& p:particles)reach=std::max(reach,std::sqrt(p.area));
  reach=std::min(reach,2*s.cell_size);
  const int columns=std::max(1,int(std::ceil(s.columns*s.cell_size/reach))),rows=std::max(1,int(std::ceil(s.rows*s.cell_size/reach)));
  const auto bin_of=[&](Point p) {
    return std::clamp(int(p.y/reach),0,rows-1)*columns+std::clamp(int(p.x/reach),0,columns-1);
  };
  std::vector<std::uint32_t> start(std::size_t(columns)*rows+1),order(count),bins(count);
  std::vector<Point> push(count);
  // Pressure packs a cell to one grain per lattice site, which randomly placed
  // grains cannot reach at a full site apart; a slightly closer rest spacing
  // (near random close packing) keeps separation from fighting the pressure.
  constexpr double separation=.9;
  // A quarter of each pair's overlap per Jacobi pass: enough to spread grains
  // within a few substeps, gentle enough not to jitter settled ones.
  constexpr int passes=2;constexpr double relax=.25;
  for(int pass=0;pass<passes;++pass) {
    std::ranges::fill(start,0u);
    for(std::size_t i=0;i<count;++i){bins[i]=std::uint32_t(bin_of(particles[i].position));++start[bins[i]+1];}
    for(std::size_t b=1;b<start.size();++b)start[b]+=start[b-1];
    {auto cursor=start;for(std::size_t i=0;i<count;++i)order[cursor[bins[i]]++]=std::uint32_t(i);}
    for_ranges(s,count,[&](std::size_t begin,std::size_t end) {
      for(std::size_t i=begin;i<end;++i) {
        const auto& p=particles[i];const double ri=std::sqrt(p.area);
        const int bx=int(bins[i])%columns,by=int(bins[i])/columns;Point total{};
        for(int y=std::max(0,by-1);y<=std::min(rows-1,by+1);++y)for(int x=std::max(0,bx-1);x<=std::min(columns-1,bx+1);++x) {
          const auto b=std::size_t(y*columns+x);
          for(auto k=start[b];k<start[b+1];++k) {
            const auto j=order[k];if(j==i)continue;
            const auto& q=particles[j];const double rest=separation*.5*(ri+std::sqrt(q.area));
            Point d=sub(p.position,q.position);double distance=length(d);
            if(distance>=rest)continue;
            if(distance<rest*1e-9) {
              // Coincident grains part along a direction fixed by their IDs.
              const auto low_id = std::min(p.id, q.id);
              const auto high_id = std::max(p.id, q.id);
              const double angle =
                  double((low_id * 0x9E3779B97F4A7C15ULL) ^ high_id) * 1e-3;
              d={std::cos(angle),std::sin(angle)};if(i>j)d=mul(d,-1);distance=0;
            } else d=mul(d,1/distance);
            total=add(total,mul(d,relax*(rest-distance)*q.area/(p.area+q.area)));
          }
        }
        push[i]=total;
      }
    });
    // Evenly spaced grains need no pass at all; tiny pushes are not worth a sweep.
    std::atomic_bool significant{};
    for_ranges(s,count,[&](std::size_t begin,std::size_t end) {
      bool any{};
      for(std::size_t i=begin;i<end&&!any;++i)any=dot(push[i],push[i])>1e-8*particles[i].area;
      if(any)significant=true;
    });
    if(!significant)break;
    for_ranges(s,count,[&](std::size_t begin,std::size_t end) {
      for(std::size_t i=begin;i<end;++i)if(push[i].x!=0||push[i].y!=0)
        particles[i].position=constrain(particles[i].position,add(particles[i].position,push[i]));
    });
  }
}
std::vector<double> node_spin(const Grid& grid) {
  const auto& s=grid.settings;const double h=s.cell_size;
  std::vector<double> spin(std::size_t(s.columns+1)*(s.rows+1));
  const auto moving=[&](int id){return id>=0&&grid.faces[id].mass>0&&grid.faces[id].open>1e-12;};
  for(int j=1;j<s.rows;++j)for(int i=1;i<s.columns;++i) {
    const int below=grid.x_face(i,j-1),above=grid.x_face(i,j),left=grid.y_face(i-1,j),right=grid.y_face(i,j);
    if(!moving(below)||!moving(above)||!moving(left)||!moving(right))continue;
    const auto& f=grid.faces;
    spin[std::size_t(j*(s.columns+1)+i)]=.5*((f[right].velocity-f[left].velocity)-(f[above].velocity-f[below].velocity))/h;
  }
  return spin;
}
double sample_spin(const Grid& grid,const std::vector<double>& spin,Point p) {
  const auto& s=grid.settings;
  const double x=std::clamp(p.x/s.cell_size,0.,double(s.columns)),y=std::clamp(p.y/s.cell_size,0.,double(s.rows));
  const int i=std::min(int(x),s.columns-1),j=std::min(int(y),s.rows-1);const double u=x-i,v=y-j;
  const auto at=[&](int a,int b){return spin[std::size_t(b*(s.columns+1)+a)];};
  return (1-u)*(1-v)*at(i,j)+u*(1-v)*at(i+1,j)+(1-u)*v*at(i,j+1)+u*v*at(i+1,j+1);
}
} // namespace vecto::physics::flip
