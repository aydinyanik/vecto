  stream << "],\n  \"fluids\": [";
  for(std::size_t i=0;i<document.fluids_.size();++i) {
    const auto& fluid=document.fluids_[i];if(i)stream<<',';
    stream<<"{\"id\":\""<<fluid.id.text()<<"\",\"owner\":\""<<fluid.owner.text()<<'"';
    if(fluid.material!=FluidMaterial::liquid)stream<<",\"material\":\""<<fluid_material_name(fluid.material)<<'"';
    bool first=false;
    write_authored_record(stream,document,AuthoredRecord::fluid,fluid.owner,{},",",first);
    stream<<'}';
  }
