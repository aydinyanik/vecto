  // Writer members for sampled Cloner/Packing occurrences; included inside Writer.
  // Each occurrence is one layer: a precomposition reference to its class's shared
  // asset, or the same tracks around inline geometry when that is smaller.
  // Fixed decimals without trailing zeros; the converter validated the rounding.
  static std::string decimal(double value,int places) {
    if(!std::isfinite(value))throw std::runtime_error("Non-finite occurrence track value");
    char text[64];const auto result=std::to_chars(text,text+sizeof(text),value,std::chars_format::fixed,places);
    if(result.ec!=std::errc{})return number(value);
    std::string out(text,result.ptr);
    if(out.find('.')!=std::string::npos) {while(out.back()=='0')out.pop_back();if(out.back()=='.')out.pop_back();}
    return out=="-0"?"0":out;
  }
  static std::string rgb(const std::vector<double>& v) {
    return '['+decimal(v[0],4)+','+decimal(v[1],4)+','+decimal(v[2],4)+",1]";
  }
  std::string keyed(const InstanceKeys& keys,const std::function<std::string(const std::vector<double>&)>& value) const {
    if(keys.size()==1)return "{\"a\":0,\"k\":"+value(keys.front().second)+'}';
    std::string text="{\"a\":1,\"k\":[";
    for(std::size_t i=0;i<keys.size();++i) {
      check(plan.stop);if(i)text+=',';
      // Keyframe values are arrays in both players, including one-dimensional ones.
      auto v=value(keys[i].second);if(v.front()!='[')v='['+v+']';
      text+="{\"t\":"+number(plan.result.output_frame(keys[i].first))+",\"s\":"+v;
      // Control points (0,0)/(1,1) are exactly linear in both players.
      if(i+1<keys.size())text+=",\"o\":{\"x\":0,\"y\":0},\"i\":{\"x\":1,\"y\":1}";
      text+='}';
      if(text.size()>max_json_bytes)throw std::runtime_error("Occurrence tracks exceed the 64 MiB candidate budget.");
    }
    return text+"]}";
  }
  std::string_view visibility(const Uuid& owner) const {
    const auto found=plan.visibility_opacities.find(owner.text());
    return found==plan.visibility_opacities.end()?std::string_view{}:std::string_view(found->second.json);
  }
  // Artboard-local channels mapped to composition pixels; the map is affine per
  // channel, so linear keys remain exact.
  std::string instance_ks(const InstanceTrack& t,Point anchor) const {
    const double s=plan.result.scale;const auto o=plan.result.origin;const auto opacity=visibility(t.owner);
    const auto& d=t.decimals;
    return "{\"p\":{\"s\":true,\"x\":"+keyed(t.x,[&](const auto& v){return decimal((v[0]-o.x)*s,d[0]);})+
        ",\"y\":"+keyed(t.y,[&](const auto& v){return decimal((v[0]-o.y)*s,d[1]);})+"},\"a\":{\"a\":0,\"k\":["+number(anchor.x)+','+
        number(anchor.y)+"]},\"s\":"+keyed(t.scale,[&](const auto& v){return '['+decimal(v[0]*s*100,d[3])+','+decimal(v[1]*s*100,d[3])+",100]";})+
        ",\"r\":"+keyed(t.rotation,[&](const auto& v){return decimal(v[0],d[2]);})+",\"o\":"+
        (opacity.empty()?std::string("{\"a\":0,\"k\":100}"):std::string(opacity))+'}';
  }
  // Fill effect (type 21): the shared opaque paint's coverage takes this
  // occurrence's opaque-equivalent color; opacity parameter 1.
  std::string fill_effect(const InstanceTrack& t) const {
    if(t.color.empty())return {};
    return ",\"ef\":[{\"ty\":21,\"en\":1,\"ef\":[{\"ty\":10,\"v\":{\"a\":0,\"k\":0}},{\"ty\":7,\"v\":{\"a\":0,\"k\":0}},{\"ty\":2,\"v\":"+
        keyed(t.color,rgb)+"},{\"ty\":7,\"v\":{\"a\":0,\"k\":0}},{\"ty\":0,\"v\":{\"a\":0,\"k\":0}},{\"ty\":0,\"v\":{\"a\":0,\"k\":0}},"
        "{\"ty\":0,\"v\":{\"a\":0,\"k\":1}}]}]";
  }
  static std::size_t retained(const InstanceKeys& keys) {return keys.size()>1?keys.size():0;}
  struct Built {std::string text;std::size_t transforms{},styles{};};
  Built reference(const InstanceTrack& t,const InstanceClass& c,std::size_t index) const {
    const auto ks=instance_ks(t,{-c.local.x,-c.local.y}),effect=fill_effect(t);
    return {header(0,t.label,t.owner,index)+"\"refId\":"+quote(c.asset)+",\"w\":"+number(std::ceil(c.local.width))+
        ",\"h\":"+number(std::ceil(c.local.height))+",\"ks\":"+ks+effect+'}',ks.size(),effect.size()};
  }
  // Charges geometry/paint through group() to `row`.
  Built inline_layer(const InstanceTrack& t,const InstanceClass& c,std::size_t row,std::size_t index) {
    MotionProperty color;if(!t.color.empty())color={keyed(t.color,rgb),retained(t.color)};
    instance_color=t.color.empty()?nullptr:&color;
    std::vector<std::string> groups;
    try {for(const auto& entry:c.item.appearance_program)groups.push_back(group(*c.item.path,entry,row));}
    catch(...) {instance_color=nullptr;throw;}
    instance_color=nullptr;
    const auto ks=instance_ks(t,{}),inner=transform({},{1,1},0,1,true);
    return {header(4,t.label,t.owner,index)+"\"ks\":"+ks+",\"shapes\":[{\"ty\":\"gr\",\"it\":["+join(groups,true)+','+inner+"]}]}",
        ks.size()+inner.size(),0};
  }
  // One shape layer: the first copy's transform, the shared content (charged to the
  // source row) and a native Repeater (`rp`) that places every further copy.
  Built repeater(const InstanceTrack& t,const InstanceClass& c,const InstanceRepeater& r,std::size_t source,std::size_t index) {
    std::vector<std::string> groups;
    for(const auto& entry:c.item.appearance_program)groups.push_back(group(*c.item.path,entry,source));
    const auto value=[](double v){return "{\"a\":0,\"k\":"+number(v)+'}';};
    const auto pair=[](double x,double y){return "{\"a\":0,\"k\":["+number(x)+','+number(y)+"]}";};
    const auto rp="{\"ty\":\"rp\",\"c\":"+value(double(r.members.size()))+",\"o\":"+value(0)+",\"m\":1,\"tr\":{\"ty\":\"tr\",\"p\":"+
        pair(r.step.x,r.step.y)+",\"a\":"+pair(r.anchor.x,r.anchor.y)+",\"s\":"+pair(r.scale*100,r.scale*100)+",\"r\":"+value(r.rotation)+
        ",\"so\":"+value(100)+",\"eo\":"+value(100)+"}}";
    const auto ks=instance_ks(t,{}),inner=transform({},{1,1},0,1,true);
    return {header(4,t.label,t.owner,index)+"\"ks\":"+ks+",\"shapes\":[{\"ty\":\"gr\",\"it\":["+join(groups,true)+','+rp+','+inner+"]}]}",
        ks.size()+inner.size()+rp.size(),0};
  }
  // Repeater-covered occurrences (by plan.instances index); only the first emits.
  std::vector<char> repeated{};
  std::string repeated_layer(const InstanceTrack& t,const InstanceRepeater& r) {
    auto& cls=plan.instance_classes[t.share];
    const auto host=plan.row(t.owner),source=plan.row(cls.source);
    if(++next_layer>10000)throw std::runtime_error("Lottie exceeds the 10,000 layer candidate budget");
    const auto before=plan.result.rows[host].bytes.total(),before_source=plan.result.rows[source].bytes.total();
    auto built=repeater(t,cls,r,source,next_layer);
    auto& row=plan.result.rows[host];row.bytes.transforms+=built.transforms;
    const auto charged=row.bytes.total()-before+(source==host?0:plan.result.rows[source].bytes.total()-before_source);
    row.bytes.metadata+=built.text.size()-charged;
    if(row.status!=LottieStatus::blocked)row.status=LottieStatus::vector_conversion;
    const auto reason="Native Lottie Repeater: "+std::to_string(r.members.size())+" copies in one layer, "+std::to_string(r.bytes)+
        " bytes (per-occurrence layers at the same tolerance: shared "+std::to_string(r.shared_bytes)+" / unshared "+
        std::to_string(r.unshared_bytes)+" bytes); translate/rotate/uniform-scale progression within "+number(r.error)+" px.";
    if(row.reason.find(reason)==std::string::npos)row.reason+=(row.reason.empty()?"":" ")+reason;
    auto& origin=plan.result.rows[source];
    if(origin.status!=LottieStatus::blocked)origin.status=LottieStatus::vector_conversion;
    if(source!=host && origin.reason.find("Repeater source")==std::string::npos)
      origin.reason+=std::string(origin.reason.empty()?"":" ")+"Repeater source geometry and paint are counted once.";
    return std::move(built.text);
  }
  Built asset(const InstanceClass& c,std::size_t row) {
    std::vector<std::string> groups;
    for(const auto& entry:c.item.appearance_program)groups.push_back(group(*c.item.path,entry,row));
    const auto ks=transform({-c.local.x,-c.local.y}),inner=transform({},{1,1},0,1,true);
    const auto layer=header(4,plan.result.rows[row].name,c.source,1)+"\"ks\":"+ks+",\"shapes\":[{\"ty\":\"gr\",\"it\":["+
        join(groups,true)+','+inner+"]}]}";
    return {"{\"id\":"+quote(c.asset)+",\"layers\":["+layer+"]}",ks.size()+inner.size(),0};
  }
  // Measures without charging the ledger: rows and key budget are restored.
  template<class F> void dry(F&& measure) {
    auto rows=plan.result.rows;const auto keys=stored_keys;
    try {measure();} catch(...) {plan.result.rows=std::move(rows);stored_keys=keys;throw;}
    plan.result.rows=std::move(rows);stored_keys=keys;
  }
  // Same output and tolerance in both forms; the smaller raw form is emitted.
  // Layer indices are measured as 1 and corrected per emitted layer below.
  void decide() {
    // A native Repeater is used only when it is smaller than both per-occurrence forms.
    repeated.assign(plan.instances.size(),0);
    for(auto& [first,r]:plan.instance_repeaters) {
      const auto& t=plan.instances[first];auto& cls=plan.instance_classes[t.share];cls.asset="instance_"+std::to_string(t.share);
      const auto owner=plan.row(t.owner),source=plan.row(cls.source);
      dry([&] {
        r.bytes=repeater(t,cls,r,source,1).text.size();r.shared_bytes=asset(cls,source).text.size();r.unshared_bytes=0;
        for(const auto m:r.members) {
          r.shared_bytes+=reference(plan.instances[m],cls,1).text.size();r.unshared_bytes+=inline_layer(plan.instances[m],cls,owner,1).text.size();
        }
      });
      r.emitted=r.bytes<std::min(r.shared_bytes,r.unshared_bytes);
      for(std::size_t k=0;k<r.members.size();++k)
        if(r.emitted)repeated[r.members[k]]=1;else plan.instance_emission[r.keys[k]]={r.members[k]};
    }
    for(std::size_t c=0;c<plan.instance_classes.size();++c) {
      auto& cls=plan.instance_classes[c];cls.asset="instance_"+std::to_string(c);
      const auto owner=plan.row(cls.owner),source=plan.row(cls.source);
      std::size_t shared{},unshared{};
      const bool used=std::ranges::any_of(plan.instances,[&](const auto& t){return t.share==c && !repeated[std::size_t(&t-plan.instances.data())];});
      if(!used) {cls.shared=false;cls.shared_bytes=cls.unshared_bytes=0;continue;}
      dry([&] {
        shared+=asset(cls,source).text.size();
        for(const auto& t:plan.instances)if(t.share==c && !repeated[std::size_t(&t-plan.instances.data())]) {
          window=t.life;
          shared+=reference(t,cls,1).text.size();unshared+=inline_layer(t,cls,owner,1).text.size();
        }
        window.reset();
      });
      window.reset();
      cls.shared_bytes=shared;cls.unshared_bytes=unshared;cls.shared=shared<unshared;
    }
  }
  std::string instance(const InstanceTrack& t) {
    check(plan.stop);
    if(const auto self=std::size_t(&t-plan.instances.data());repeated[self])return repeated_layer(t,plan.instance_repeaters.at(self));
    auto& cls=plan.instance_classes[t.share];
    if(cls.shared && !cls.emitted) {
      const auto index=plan.row(cls.source);const auto previous=plan.result.rows[index].bytes.total();
      auto built=asset(cls,index);auto& row=plan.result.rows[index];
      row.bytes.transforms+=built.transforms;row.bytes.assets+=built.text.size()-(row.bytes.total()-previous);
      if(row.status!=LottieStatus::blocked)row.status=LottieStatus::vector_conversion;
      const auto reason="Shared precomposition asset: occurrence geometry and paint are counted once and referenced by "+
          std::to_string(cls.members)+" occurrences.";
      if(row.reason.find("Shared precomposition asset")==std::string::npos)row.reason+=(row.reason.empty()?"":" ")+reason;
      assets.push_back(std::move(built.text));cls.emitted=true;++plan.result.instance_assets;
    }
    const auto index=plan.row(t.owner);const auto previous=plan.result.rows[index].bytes.total();
    if(++next_layer>10000)throw std::runtime_error("Lottie exceeds the 10,000 layer candidate budget");
    // An occurrence life bounded by count/source/Step events sets the layer in/out points.
    window=t.life;Built built;
    try {built=cls.shared?reference(t,cls,next_layer):inline_layer(t,cls,index,next_layer);} catch(...) {window.reset();throw;}
    window.reset();
    auto& row=plan.result.rows[index];
    const auto keys=t.keys-(cls.shared?0:retained(t.color)); // group() already counted inline color keys
    row.stored_keys+=keys;stored_keys+=keys;
    if(stored_keys>65536)throw std::runtime_error("Lottie exceeds the 65,536 stored-key budget");
    row.bytes.transforms+=built.transforms;row.bytes.styles+=built.styles;
    row.bytes.metadata+=built.text.size()-(row.bytes.total()-previous);
    plan.result.instance_references+=cls.shared;
    const auto digits=std::to_string(next_layer).size()-1;cls.shared_bytes+=digits;cls.unshared_bytes+=digits;
    return std::move(built.text);
  }
  void describe_instances() {
    struct Summary {std::size_t occurrences{},references{},keys{};};
    std::map<std::string,Summary> owners;
    for(const auto& t:plan.instances) {
      if(repeated[std::size_t(&t-plan.instances.data())])continue;
      auto& s=owners[t.owner.text()];++s.occurrences;s.keys+=t.keys;s.references+=plan.instance_classes[t.share].shared;
    }
    std::size_t shared{},unshared{};
    for(const auto& c:plan.instance_classes) {shared+=c.shared_bytes;unshared+=c.unshared_bytes;}
    plan.result.instance_shared_bytes=shared;plan.result.instance_unshared_bytes=unshared;
    for(const auto& [owner,s]:owners) {
      auto& row=plan.result.rows[plan.row(Uuid{owner})];
      const auto reason="Sampled occurrences: "+std::to_string(s.occurrences)+" ("+std::to_string(s.references)+
          " reference shared precompositions charged once to their source; "+std::to_string(s.occurrences-s.references)+
          " inline where that is smaller). "+std::to_string(s.keys)+" linear per-occurrence keys (position/rotation/scale within "+
          number(plan.tolerances.geometry_pixels)+" px; opacity as linear-light opaque-equivalent color over the artboard). "
          "All instance output, same tolerance: unshared "+std::to_string(unshared)+" bytes, shared "+std::to_string(shared)+" bytes.";
      if(row.reason.find("Sampled occurrences:")==std::string::npos)row.reason+=(row.reason.empty()?"":" ")+reason;
    }
  }
