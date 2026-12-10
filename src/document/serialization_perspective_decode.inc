          // The mode, plane settings and numbers are fields of the group record.
          value.perspective.emplace();
          auto& intent = *value.perspective;
          double role{}, face{};
          if (!read_number(*p, "role", role, error) || role < 0 || role > 2 || std::floor(role) != role ||
              !read_number(*p, "face", face, error) || face < 0 || face > 5 || std::floor(face) != face)
            return invalid("Invalid perspective intent");
          intent.role = static_cast<PerspectiveRole>(static_cast<unsigned>(role));
          intent.face = static_cast<PerspectiveFace>(static_cast<unsigned>(face));
