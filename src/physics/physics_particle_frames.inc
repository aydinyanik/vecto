std::size_t particle_snapshot_bytes(const ParticleFrame& frame,const ParticleParallel& parallel=particle_serial) {
  // The shared counter already includes unique birth templates. Only the
  // enclosing frame's two IDs remain here.
  return particle_frame_bytes(frame,parallel)+frame.owner.text().capacity()+frame.artboard.text().capacity()+2;
}
std::vector<ParticleFrame> interpolate_particles(const Tick& a,const Tick& b,double alpha,double rate,
    const ParticleParallel& parallel=particle_serial) {
  const bool blending=a.number!=b.number&&alpha>0;
  const auto order=[](const ParticleIdentity& x,const ParticleIdentity& y) { return x<y; };
  std::vector<ParticleFrame> result;
  result.reserve(a.particles.size());
  for(const auto& source:a.particles) {
    // Copy the population in parallel ranges, blending each member as it lands.
    auto& frame=result.emplace_back();
    frame.owner=source.owner;frame.artboard=source.artboard;frame.origin=source.origin;
    frame.units_per_meter=source.units_per_meter;frame.time=source.time;frame.dimension=source.dimension;
    frame.retained_bytes=source.retained_bytes;
    // A tick-aligned sample publishes the retained tick population itself.
    if(!blending){frame.particles=source.particles;continue;}
    auto& blended=frame.particles.edit();blended.resize(source.particles.size());
    frame.time=(double(a.number)+alpha)/rate;
    const auto end=std::ranges::find(b.particle_ends,frame.owner,&ParticleFrame::owner);
    if(end==b.particle_ends.end())throw std::runtime_error("Incomplete particle tick endpoints");
    const auto blend=[&](double x,double y){return x+alpha*(y-x);};
    const auto blend_point=[&](SpatialPoint x,SpatialPoint y) {
      return SpatialPoint{blend(x.x,y.x),blend(x.y,y.y),blend(x.z,y.z)};
    };
    const auto& ends=end->particles;
    // Both lists are identity-ordered; each range finds its first endpoint.
    parallel(blended.size(),[&](std::size_t begin,std::size_t finish) {
      auto next=static_cast<std::size_t>(std::ranges::lower_bound(ends,source.particles[begin].id,order,&Particle::id)-ends.begin());
      for(auto index=begin;index<finish;++index) {
        auto& p=blended[index];p=source.particles[index];
        while(next<ends.size()&&order(ends[next].id,p.id))++next;
        if(next==ends.size()||ends[next].id!=p.id)
          throw std::runtime_error("Particle disappeared inside a fixed simulation step");
        const auto& q=ends[next];
        p.position=blend_point(p.position,q.position);p.velocity=blend_point(p.velocity,q.velocity);
        p.rotation=blend(p.rotation,q.rotation);p.angular_velocity=blend(p.angular_velocity,q.angular_velocity);
        // Size/opacity are sampled at the boundary. Interpolating a size while its
        // collider remains unchanged would make the displayed physics inconsistent.
      }
    });
    std::erase_if(blended,[&](const Particle& p){return frame.time<p.birth_time||frame.time>=p.birth_time+p.lifetime;});
    frame.retained_bytes=particle_snapshot_bytes(frame,parallel);
  }
  return result;
}
