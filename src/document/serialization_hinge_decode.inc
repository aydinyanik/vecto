        PhysicsConstraintIntent value; double version{};
        if (!read_common(node,value) || !read_children(node,value.children) || !read_number(node,"version",version,error) ||
            version<1 || version>4294967295.0 || std::floor(version)!=version)
          return invalid("Invalid hinge version or object");
        value.version=static_cast<std::uint32_t>(version);
        // Unknown versions validate only while disabled; the record pass keeps them disabled.
        if(value.version!=1&&value.version!=2&&value.version!=3&&value.version!=4) value.enabled=false;
        for(const auto& [key,ref]:std::array{std::pair{"cloner",&value.cloner},std::pair{"outgoing_role",&value.outgoing_role},std::pair{"incoming_role",&value.incoming_role}})
          if(const auto* id=node.member(key)) {
            if(id->kind==Json::Kind::string)*ref=Uuid{id->string};
            else if(id->kind!=Json::Kind::null)return invalid("Invalid clone hinge reference");
          }
        for(const auto& [key,flag]:std::array{std::pair{"pin_first",&value.pin_first},std::pair{"pin_last",&value.pin_last}})
          if(const auto* b=node.member(key)) {if(b->kind!=Json::Kind::boolean)return invalid("Invalid clone pin");*flag=b->boolean;}
        if(value.version==2||value.version==3||value.version==4) {
          auto& s=value.settings;std::string kind;
          if(!read_string(node,"constraint_kind",kind,error))return invalid("Missing constraint kind");
          bool found=false;
          for(auto k:{ConstraintKind::hinge,ConstraintKind::distance,ConstraintKind::spring,ConstraintKind::tether,ConstraintKind::slider,ConstraintKind::weld,ConstraintKind::suspension,ConstraintKind::target_spring})
            if(kind==constraint_name(k)){s.kind=k;found=true;}
          if(!found)return invalid("Unknown constraint kind");
          for(const auto& [key,v]:std::array{
              std::pair{"rest_length",&s.rest_length},std::pair{"maximum_length",&s.maximum_length},
              std::pair{"axis_x",&s.axis.x},std::pair{"axis_y",&s.axis.y},
              std::pair{"lower_translation",&s.lower_translation},std::pair{"upper_translation",&s.upper_translation},
              std::pair{"frequency",&s.frequency},std::pair{"damping",&s.damping},
              std::pair{"angular_frequency",&s.angular_frequency},std::pair{"angular_damping",&s.angular_damping}})
            if(!read_number(node,key,*v,error))return invalid("Invalid constraint settings");
          const auto* compliant=node.member("compliant");
          if(!expect_kind(compliant,Json::Kind::boolean,"compliant",error))return invalid(error);
          s.compliant=compliant->boolean;
        }
        if(value.version==3||value.version==4) {
          std::string mode;if(!read_string(node,"motor_mode",mode,error))return invalid("Missing motor mode");
          if(mode!="off"&&mode!="speed"&&mode!="target")return invalid("Invalid motor mode");
          value.motor.mode=mode=="off"?MotorMode::off:mode=="speed"?MotorMode::speed:MotorMode::target;
        }
        // Motor numbers, Target Spring and breakage settings are fields of the record.
        if(value.version==4) {
          if(!read_field_assignments(node.member("field_assignments"),value.fields,value.id))return invalid("Invalid constraint Fields");
        }
        for(const auto& [name,e]:std::array{
            std::pair{"a",&value.a},std::pair{"b",&value.b}}) {
          const auto* encoded=node.member(name);
          if(!expect_kind(encoded,Json::Kind::object,"hinge endpoint",error)) return invalid(error);
          for(const auto& [key,ref]:std::array{
              std::pair{"owner",&e->owner},std::pair{"tag",&e->tag}}) {
            const auto* id=encoded->member(key);
            if(!id) return invalid("Missing hinge reference");
            if(id->kind==Json::Kind::string) *ref=Uuid{id->string};
            else if(id->kind!=Json::Kind::null) return invalid("Invalid hinge reference");
          }
          std::string reduction;
          if(const auto* location=encoded->member("location")) {
            if(location->kind==Json::Kind::string)e->location=Uuid{location->string};
            else if(location->kind!=Json::Kind::null)return invalid("Invalid attachment null");
          }
          if(!read_string(*encoded,"reduction",reduction,error) ||
              (reduction!="single" && reduction!="centroid") ||
              !read_number(*encoded,"x",e->offset.x,error) || !read_number(*encoded,"y",e->offset.y,error))
            return invalid("Invalid hinge attachment");
          e->reduction=reduction=="single"?AttachmentReduction::single:AttachmentReduction::centroid;
          e->use_object_pivot=false;
          if(const auto* pivot=encoded->member("use_object_pivot")) {
            if(pivot->kind!=Json::Kind::boolean)return invalid("Invalid object pivot flag");
            e->use_object_pivot=pivot->boolean;
          }
          if(const auto* external=encoded->member("external")) {
            if(external->kind!=Json::Kind::boolean)return invalid("Invalid external endpoint flag");
            e->external=external->boolean;
          }
        }
        for(const auto& [key,flag]:std::array{
            std::pair{"limits_enabled",&value.limits_enabled},std::pair{"collide_connected",&value.collide_connected}}) {
          const auto* encoded=node.member(key);
          if(!expect_kind(encoded,Json::Kind::boolean,key,error)) return invalid(error);
          *flag=encoded->boolean;
        }
        if(!read_number(node,"lower_angle",value.lower_angle,error) ||
            !read_number(node,"upper_angle",value.upper_angle,error))
          return invalid("Invalid hinge limits");
        decoded.append(decoded.physics_constraints_, std::move(value));
