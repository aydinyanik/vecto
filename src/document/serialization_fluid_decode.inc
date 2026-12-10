  {
    const auto* fluids=root.member("fluids");
    if(!expect_kind(fluids,Json::Kind::array,"fluids",error))return invalid(error);
    for(const auto& value:fluids->array) {
      FluidIntent fluid;
      if(!read_string(value,"id",fluid.id,error)||!read_string(value,"owner",fluid.owner,error))return invalid(error);
      if(value.member("material")) {
        std::string name;if(!read_string(value,"material",name,error))return invalid(error);
        const auto material=parse_fluid_material(name);if(!material)return invalid("Unknown fluid material");
        fluid.material=*material;
      }
      // The settings and source are fields of the fluid record.
      records.push_back({AuthoredRecord::fluid,fluid.owner,{},&value});
      decoded.fluids_.push_back(std::move(fluid));
    }
  }
