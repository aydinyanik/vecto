    if (group.alembic) {
      stream << ",\"alembic\":{\"locator\":\"" << escaped(group.alembic->locator)
             << "\",\"fingerprint\":\"" << escaped(group.alembic->fingerprint)
             << "\",\"relative_path\":" << (group.alembic->relative_path ? "true" : "false") << '}';
    }
    if (group.alembic_proxy) {
      const auto& proxy = *group.alembic_proxy;
      stream << ",\"alembic_proxy\":{\"reference\":\"" << escaped(proxy.reference.text())
             << "\",\"path\":\"" << escaped(proxy.path) << "\",\"schema\":\""
             << (proxy.schema == AlembicSchema::camera ? "ICamera" : "IXform")
             << "\",\"held_visible\":" << (proxy.held_visible ? "true" : "false") << ",\"held_matrix\":[";
      for (std::size_t i = 0; i < proxy.held_matrix.size(); ++i) stream << (i ? "," : "") << decimal(proxy.held_matrix[i]);
      stream << "]}";
    }
