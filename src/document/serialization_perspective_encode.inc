      const auto& p = *group.perspective;
      stream << ",\"perspective\":{\"role\":" << static_cast<unsigned>(p.role)
             << ",\"face\":" << static_cast<unsigned>(p.face) << '}';
