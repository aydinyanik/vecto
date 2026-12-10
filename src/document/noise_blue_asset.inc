const std::array<std::uint8_t, kScalarBlueNoiseSide*kScalarBlueNoiseSide>& scalar_blue_noise_tile() {
  static const auto pixels = [] {
    constexpr int side=kScalarBlueNoiseSide,count=side*side,initial=count/10;
    std::array<double,count> kernel{},density{};
    std::array<bool,count> occupied{};
    std::array<int,count> ranks{};
    for(int y=0;y<side;++y)for(int x=0;x<side;++x) {
      const int dx=std::min(x,side-x),dy=std::min(y,side-y);
      kernel[y*side+x]=std::exp(-(dx*dx+dy*dy)/4.5);
    }
    const auto change=[&](int cell,bool add) {
      occupied[cell]=add;
      for(int i=0;i<count;++i)density[i]+=(add?1.0:-1.0)*kernel[
        ((i/side-cell/side+side)%side)*side+(i%side-cell%side+side)%side];
    };
    const auto extreme=[&](bool cluster) {
      int best=-1;
      for(int i=0;i<count;++i)if(occupied[i]==cluster&&
        (best<0||(cluster?density[i]>density[best]:density[i]<density[best])))best=i;
      return best;
    };
    // A shuffled seed avoids the long diagonal structure of a linear lattice
    // permutation surviving into the rank pattern.
    std::array<int,count> order{};
    for(int i=0;i<count;++i)order[i]=i;
    std::uint32_t random=0x243f6a88u;
    for(int i=count-1;i>0;--i) {
      random^=random<<13;random^=random>>17;random^=random<<5;
      std::swap(order[i],order[random%static_cast<unsigned>(i+1)]);
    }
    for(int i=0;i<initial;++i)change(order[i],true);
    for(int i=0;i<count*4;++i) {
      const int cluster=extreme(true);change(cluster,false);
      const int empty=extreme(false);change(empty,true);
      if(empty==cluster)break;
    }
    const auto seed=occupied;const auto seed_density=density;
    for(int rank=initial-1;rank>=0;--rank){const int cell=extreme(true);ranks[cell]=rank;change(cell,false);}
    occupied=seed;density=seed_density;
    for(int rank=initial;rank<count;++rank){const int cell=extreme(false);ranks[cell]=rank;change(cell,true);}
    std::array<std::uint8_t,count> result{};
    for(int i=0;i<count;++i)result[i]=static_cast<std::uint8_t>(ranks[i]*256/count);
    return result;
  }();
  return pixels;
}
